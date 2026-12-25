#include "assets/VideoIndex.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "assets/ImageSource.h"
#include "assets/VideoFrameUtil.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace it {

namespace {
constexpr int kBadAfterFailures = 2;  // a video that failed this often is skipped from then on

int64_t unixNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool skipDirName(const std::string& n) {
    // Hidden (".git"), Windows system folders ("$RECYCLE.BIN", "System Volume Information").
    return n.empty() || n[0] == '.' || n[0] == '$' || n == "System Volume Information";
}
}  // namespace

struct VideoIndex::Shared {
    std::string savePath;
    mutable std::mutex mu;
    std::string root;
    std::vector<Entry> entries;
    std::unordered_map<std::string, size_t> byPath;
    int64_t scannedAt = 0;
    bool haveList = false;
    bool partial = false;  // the list is what the first (still running) scan found so far
    bool dirty = false;
    std::string error;
    std::shared_ptr<ScanState> scan;  // the running scan, if any
    std::atomic<uint64_t> generation{0};
    double lastSave = -1e9;
    std::mutex saveMu;  // the scan thread and the main thread can both save

    void publish(std::string forRoot, std::vector<Entry> list, int64_t when) {  // mu held
        root = std::move(forRoot);
        entries = std::move(list);
        byPath.clear();
        for (size_t i = 0; i < entries.size(); ++i) byPath[entries[i].path] = i;
        scannedAt = when;
        haveList = true;
        partial = false;
        ++generation;
    }

    bool usable(const Entry& e, double minLen) const {
        if (e.failures >= kBadAfterFailures) return false;
        return e.duration < 0.0 || e.duration >= minLen;
    }

    std::string serialize() const {  // mu held
        json files = json::array();
        for (const Entry& e : entries) files.push_back(json::array({e.path, e.size, e.mtime, e.duration, e.failures}));
        json doc = {{"version", 1}, {"root", root}, {"scannedAt", scannedAt}, {"files", std::move(files)}};
        return doc.dump();
    }

    void save(const std::string& text) {
        std::lock_guard<std::mutex> lk(saveMu);
        if (!writeFileAtomic(savePath, text.data(), text.size()))
            std::fprintf(stderr, "[video] could not write %s\n", savePath.c_str());
    }
};

VideoIndex::VideoIndex(std::string savePath) : s_(std::make_shared<Shared>()) { s_->savePath = std::move(savePath); }

VideoIndex::~VideoIndex() {
    std::lock_guard<std::mutex> lk(s_->mu);
    if (s_->scan) s_->scan->cancel = true;
}

uint64_t VideoIndex::generation() const { return s_->generation.load(); }

std::string VideoIndex::root() const {
    std::lock_guard<std::mutex> lk(s_->mu);
    return s_->root;
}

namespace {
// Lists one folder: video files into `files`, subfolders into `subdirs`.
void listFolder(const fs::path& dir, const std::atomic<bool>& cancel, std::vector<VideoIndex::Entry>& files,
                std::vector<fs::path>& subdirs) {
    std::error_code ec;
    // One unreadable folder (permissions, a dropped network share) must not end the scan.
    fs::directory_iterator itr(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    for (; itr != fs::directory_iterator(); itr.increment(ec)) {
        if (ec || cancel) break;
        const fs::directory_entry& e = *itr;
        std::error_code e2;
        if (e.is_symlink(e2)) continue;  // avoids loops through links / junctions
        const std::string name = fromPath(e.path().filename());
        if (e.is_directory(e2)) {
            if (!skipDirName(name)) subdirs.push_back(e.path());
        } else if (name.rfind("._", 0) != 0 && isVideoFile(name) && e.is_regular_file(e2)) {
            VideoIndex::Entry en;
            en.path = fromPath(e.path());
            en.size = e.file_size(e2);
            const auto t = e.last_write_time(e2);
            if (!e2) en.mtime = std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count();
            files.push_back(std::move(en));
        }
    }
}

void sortEntries(std::vector<VideoIndex::Entry>& v) {
    std::sort(v.begin(), v.end(), [](const VideoIndex::Entry& a, const VideoIndex::Entry& b) { return a.path < b.path; });
}
}  // namespace

bool VideoIndex::walk(const std::string& root, ScanState& st, std::vector<Entry>& out, std::string* err,
                      int threads, const std::function<void(std::vector<Entry>)>& partial) {
    std::error_code ec;
    const fs::path r = toPath(root);
    if (root.empty()) {
        if (err) *err = "Video path not set";
        return true;
    }
    if (fs::is_regular_file(r, ec)) {
        const std::string name = fromPath(r.filename());
        if (!isVideoFile(name)) {
            if (err) *err = "Not a supported video file: " + root;
            return true;
        }
        Entry en;
        en.path = fromPath(r);
        en.size = fs::file_size(r, ec);
        ec.clear();
        const auto t = fs::last_write_time(r, ec);
        if (!ec) en.mtime = std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count();
        st.found = 1;
        out.push_back(std::move(en));
        return true;
    }
    if (!fs::is_directory(r, ec)) {
        if (err) *err = "Video path not found: " + root;
        return true;
    }
    // Work queue of folders shared by the workers; the walk is done when the queue is empty and
    // no worker is still listing a folder (which could add more).
    std::mutex mu;
    std::condition_variable cv;
    std::vector<fs::path> queue{r};
    int busy = 0;
    const auto start = std::chrono::steady_clock::now();
    double nextPartial = 1.0;  // seconds; doubles each time (1, 2, 4 ... capped at 30)
    auto worker = [&] {
        for (;;) {
            fs::path dir;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] { return st.cancel || !queue.empty() || busy == 0; });
                if (st.cancel || queue.empty()) {
                    cv.notify_all();
                    return;
                }
                dir = std::move(queue.back());
                queue.pop_back();
                ++busy;
            }
            ++st.folders;
            {
                std::lock_guard<std::mutex> lk(st.mu);
                st.current = fromPath(dir);
            }
            std::vector<Entry> files;
            std::vector<fs::path> subdirs;
            listFolder(dir, st.cancel, files, subdirs);
            std::vector<Entry> snapshot;
            {
                std::lock_guard<std::mutex> lk(mu);
                st.found += files.size();
                for (auto& f : files) out.push_back(std::move(f));
                for (auto& d : subdirs) queue.push_back(std::move(d));
                --busy;
                const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (partial && t >= nextPartial && !out.empty()) {
                    nextPartial = std::min(t * 2.0, t + 30.0);
                    snapshot = out;
                }
            }
            cv.notify_all();
            if (!snapshot.empty()) {
                sortEntries(snapshot);
                partial(std::move(snapshot));
            }
        }
    };
    std::vector<std::thread> pool;
    for (int i = 1; i < std::max(1, threads); ++i) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    if (st.cancel) return false;
    sortEntries(out);
    return true;
}

namespace {
bool loadSavedList(const std::string& savePath, const std::string& root, std::vector<VideoIndex::Entry>& list,
                   int64_t& scannedAt) {
    std::vector<uint8_t> bytes;
    if (!readFile(savePath, bytes)) return false;
    try {
        const json doc = json::parse(bytes.begin(), bytes.end());
        if (doc.value("version", 0) != 1 || doc.value("root", std::string()) != root) return false;
        for (const json& f : doc.at("files")) {
            VideoIndex::Entry e;
            e.path = f.at(0).get<std::string>();
            e.size = f.at(1).get<uint64_t>();
            e.mtime = f.at(2).get<int64_t>();
            e.duration = f.at(3).get<double>();
            e.failures = f.at(4).get<int>();
            list.push_back(std::move(e));
        }
        scannedAt = doc.value("scannedAt", int64_t{0});
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[video] saved list unreadable, rescanning: %s\n", e.what());
        list.clear();
        return false;
    }
}
}  // namespace

void VideoIndex::setRoot(const std::string& root, bool forceRescan) {
    std::shared_ptr<ScanState> st;
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (root == s_->root && !forceRescan && (s_->haveList || s_->scan)) return;
        if (s_->scan) s_->scan->cancel = true;
        if (root != s_->root || !s_->haveList) {
            s_->entries.clear();
            s_->byPath.clear();
            s_->haveList = false;
            s_->partial = false;
            s_->root = root;
            s_->scannedAt = 0;
            ++s_->generation;
            std::vector<Entry> saved;
            int64_t when = 0;
            if (!root.empty() && loadSavedList(s_->savePath, root, saved, when)) {
                s_->publish(root, std::move(saved), when);
                std::printf("[video] %zu videos from the saved list for %s\n", s_->entries.size(), root.c_str());
            }
        }
        s_->error.clear();
        if (root.empty()) {
            s_->scan.reset();
            return;
        }
        st = std::make_shared<ScanState>();
        s_->scan = st;
    }
    // Detached: a scan stuck on a slow network share must never block the UI or exit. It owns
    // what it touches (shared state + its own ScanState) and publishes only if still current.
    std::thread([s = s_, st, root] {
        std::vector<Entry> found;
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        // No saved list: hand out what has been found so far, so images appear within seconds
        // instead of after a full walk of a big library.
        std::function<void(std::vector<Entry>)> onPartial;
        {
            std::lock_guard<std::mutex> lk(s->mu);
            if (!s->haveList)
                onPartial = [s, st, root](std::vector<Entry> list) {
                    std::lock_guard<std::mutex> lk2(s->mu);
                    if (s->scan != st || st->cancel) return;
                    s->publish(root, std::move(list), 0);
                    s->partial = true;
                };
        }
        const bool done = walk(root, *st, found, &err, 8, onPartial);
        std::string text;
        {
            std::lock_guard<std::mutex> lk(s->mu);
            if (!done || s->scan != st) return;  // cancelled or superseded
            s->scan.reset();
            if (!err.empty()) {
                s->error = err;
                return;
            }
            // Keep what earlier runs learned about files that have not changed.
            for (Entry& e : found) {
                auto it = s->byPath.find(e.path);
                if (it == s->byPath.end()) continue;
                const Entry& old = s->entries[it->second];
                if (old.size == e.size && old.mtime == e.mtime) {
                    e.duration = old.duration;
                    e.failures = old.failures;
                }
            }
            s->publish(root, std::move(found), unixNow());
            text = s->serialize();
            s->dirty = false;
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("[video] scanned %s: %zu videos in %zu folders, %.1f s\n", root.c_str(), st->found.load(),
                    st->folders.load(), secs);
        s->save(text);
    }).detach();
}

VideoIndex::Progress VideoIndex::progress(double minLengthSec) const {
    Progress p;
    std::shared_ptr<ScanState> st;
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        st = s_->scan;
        p.haveList = s_->haveList;
        p.partial = s_->partial;
        p.videos = s_->entries.size();
        for (const Entry& e : s_->entries) p.unusable += !s_->usable(e, minLengthSec);
        p.scannedAt = s_->scannedAt;
        p.error = s_->error;
    }
    if (st) {
        p.scanning = true;
        p.folders = st->folders;
        p.found = st->found;
        std::lock_guard<std::mutex> lk(st->mu);
        p.current = st->current;
    }
    return p;
}

std::vector<std::string> VideoIndex::usable(double minLengthSec) const {
    std::vector<std::string> out;
    std::lock_guard<std::mutex> lk(s_->mu);
    out.reserve(s_->entries.size());
    for (const Entry& e : s_->entries)
        if (s_->usable(e, minLengthSec)) out.push_back(e.path);
    return out;
}

std::string VideoIndex::randomUsable(double minLengthSec, std::mt19937& rng) const {
    std::lock_guard<std::mutex> lk(s_->mu);
    if (s_->entries.empty()) return {};
    std::uniform_int_distribution<size_t> pick(0, s_->entries.size() - 1);
    for (int i = 0; i < 64; ++i) {
        const Entry& e = s_->entries[pick(rng)];
        if (s_->usable(e, minLengthSec)) return e.path;
    }
    for (const Entry& e : s_->entries)  // mostly unusable: take the first good one
        if (s_->usable(e, minLengthSec)) return e.path;
    return {};
}

bool VideoIndex::isUsable(const std::string& path, double minLengthSec) const {
    std::lock_guard<std::mutex> lk(s_->mu);
    auto it = s_->byPath.find(path);
    return it == s_->byPath.end() || s_->usable(s_->entries[it->second], minLengthSec);
}

void VideoIndex::report(const std::string& path, double durationSec, bool failed) {
    std::lock_guard<std::mutex> lk(s_->mu);
    auto it = s_->byPath.find(path);
    if (it == s_->byPath.end()) return;
    Entry& e = s_->entries[it->second];
    if (failed) {
        ++e.failures;
        if (e.failures == kBadAfterFailures) std::fprintf(stderr, "[video] skipping unreadable %s\n", path.c_str());
    } else {
        e.failures = 0;
    }
    if (durationSec > 0.0) e.duration = durationSec;
    s_->dirty = true;
}

void VideoIndex::saveIfDirty(double nowSec, double minIntervalSec) {
    std::string text;
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (!s_->dirty || !s_->haveList || s_->partial || nowSec - s_->lastSave < minIntervalSec) return;
        s_->dirty = false;
        s_->lastSave = nowSec;
        text = s_->serialize();
    }
    s_->save(text);
}

}  // namespace it
