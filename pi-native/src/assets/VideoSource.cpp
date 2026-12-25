#include "assets/VideoSource.h"

#include <webp/encode.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>

#include "assets/VideoFrameGrabber.h"

namespace it {

namespace {
constexpr size_t kRecent = 200;
constexpr int kAttempts = 3;  // a failing video is replaced by another random one this many times
constexpr auto kPoolSaveInterval = std::chrono::seconds(1);

std::mt19937& threadRng() {
    thread_local std::mt19937 rng{std::random_device{}()};
    return rng;
}

std::string fileName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }

std::string timecode(double s) {
    const int t = std::max(0, static_cast<int>(s));
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    return buf;
}

std::string slotName(int slot) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%03d", slot);
    return buf;
}
}  // namespace

VideoSource::VideoSource(std::shared_ptr<VideoIndex> index) : index_(std::move(index)) {
    poolThread_ = std::thread(&VideoSource::poolWriterLoop, this);
}

VideoSource::~VideoSource() {
    {
        std::lock_guard<std::mutex> lk(poolMu_);
        poolStop_ = true;
    }
    poolCv_.notify_all();
    if (poolThread_.joinable()) poolThread_.join();
}

void VideoSource::setOptions(const VideoGrabOptions& o) {
    std::lock_guard<std::mutex> lk(mu_);
    opts_ = o;
}

VideoGrabOptions VideoSource::options() const {
    std::lock_guard<std::mutex> lk(mu_);
    return opts_;
}

std::vector<std::string> VideoSource::setPool(const std::string& dir) {
    namespace fs = std::filesystem;
    std::vector<std::string> keys;
    std::error_code ec;
    fs::create_directories(toPath(dir), ec);
    for (const auto& e : fs::directory_iterator(toPath(dir), ec))
        if (e.path().extension() == ".webp") keys.push_back(kPoolPrefix + fromPath(e.path()));
    std::lock_guard<std::mutex> lk(mu_);
    if (dir != poolDir_) spares_.clear();  // frames of the previous folder
    poolDir_ = dir;
    poolCount_ = std::min<int>(kPoolSize, static_cast<int>(keys.size()));
    return keys;
}

bool VideoSource::fetch(const std::string& path, std::vector<uint8_t>&, std::string* err, bool) {
    if (err) *err = path + ": the video source has no files to fetch";
    return false;
}

bool VideoSource::loadPooled(const std::string& file, int maxEdge, DecodedImage& out) {
    std::vector<uint8_t> bytes;
    if (!readFile(file, bytes) || !decodeImage(bytes.data(), bytes.size(), maxEdge, out)) return false;
    std::vector<uint8_t> label;
    const std::string labelFile = file.substr(0, file.size() - 5) + ".txt";
    out.label = readFile(labelFile, label) ? std::string(label.begin(), label.end()) + " (saved)" : "saved frame";
    std::lock_guard<std::mutex> lk(mu_);
    ++poolLoads_;
    return true;
}

// About once a second a delivered frame is also written to the pool: to a free slot while the pool
// fills up, then over a random one, so the pool keeps changing.
void VideoSource::maybeSaveToPool(const DecodedImage& img) {
    std::string dir;
    int slot = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        const auto now = std::chrono::steady_clock::now();
        if (poolDir_.empty() || now - lastPoolSave_ < kPoolSaveInterval) return;
        lastPoolSave_ = now;
        dir = poolDir_;
        slot = poolCount_ < kPoolSize ? poolCount_++
                                      : std::uniform_int_distribution<int>(0, kPoolSize - 1)(threadRng());
    }
    std::lock_guard<std::mutex> lk(poolMu_);
    if (poolQueue_.size() >= 4) return;  // writer busy: drop rather than stall decode workers
    poolQueue_.push_back(PoolJob{std::move(dir), slot, img});
    poolCv_.notify_one();
}

void VideoSource::poolWriterLoop() {
    for (;;) {
        PoolJob job;
        {
            std::unique_lock<std::mutex> lk(poolMu_);
            poolCv_.wait(lk, [&] { return poolStop_ || !poolQueue_.empty(); });
            if (poolStop_ && poolQueue_.empty()) return;
            job = std::move(poolQueue_.front());
            poolQueue_.pop_front();
        }
        const int w = job.img.width, h = job.img.height;
        if (w <= 0 || h <= 0) continue;
        std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
        for (int y = 0; y < h; ++y) {
            const uint8_t* src = &job.img.rgba[static_cast<size_t>(h - 1 - y) * w * 4];
            uint8_t* dst = &rgb[static_cast<size_t>(y) * w * 3];
            for (int x = 0; x < w; ++x)
                dst[x * 3] = src[x * 4], dst[x * 3 + 1] = src[x * 4 + 1], dst[x * 3 + 2] = src[x * 4 + 2];
        }
        uint8_t* webp = nullptr;
        const size_t size = WebPEncodeRGB(rgb.data(), w, h, w * 3, 80.0f, &webp);
        if (size > 0) {
            const std::string base = job.dir + "/" + slotName(job.slot);
            writeFileAtomic(base + ".txt", job.img.label.data(), job.img.label.size());
            writeFileAtomic(base + ".webp", webp, size);
        }
        WebPFree(webp);
    }
}

bool VideoSource::grabLive(int maxEdge, const std::string& key, DecodedImage& out, std::string& err) {
    // A spare from an earlier multi-frame grab: no disk access at all. Random pick, so frames of one
    // video are spread out instead of following each other.
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!spares_.empty()) {
            const size_t i = std::uniform_int_distribution<size_t>(0, spares_.size() - 1)(threadRng());
            out = std::move(spares_[i]);
            spares_[i] = std::move(spares_.back());
            spares_.pop_back();
            ++grabs_;
            return true;
        }
    }
    const VideoGrabOptions o = options();
    std::mt19937& rng = threadRng();
    std::string path = key;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        // Known to be unreadable / too short (learned since the list was handed out): use another.
        if (!index_->isUsable(path, o.minLengthSec)) path = index_->randomUsable(o.minLengthSec, rng);
        if (path.empty()) {
            err = "no usable videos";
            return false;
        }
        size_t spareRoom;
        {
            std::lock_guard<std::mutex> lk(mu_);
            spareRoom = kMaxSpares - std::min(kMaxSpares, spares_.size());
        }
        const int count = spareRoom > 0 ? kFramesPerOpen : 1;
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<DecodedImage> frames;
        std::vector<double> times;
        VideoMeta meta;
        std::string e;
        const bool ok = grabRandomFrames(path, o, rng, maxEdge, count, frames, times, meta, e);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        index_->report(path, meta.duration, !ok && !meta.tooShort);
        if (ok) {
            for (size_t i = 0; i < frames.size(); ++i) frames[i].label = fileName(path) + " @ " + timecode(times[i]);
            out = std::move(frames[0]);
            std::lock_guard<std::mutex> lk(mu_);
            if (recentMs_.size() < kRecent) recentMs_.push_back(ms);
            else recentMs_[recentPos_++ % kRecent] = ms;
            ++opens_;
            ++grabs_;
            for (size_t i = 1; i < frames.size() && spares_.size() < kMaxSpares; ++i) spares_.push_back(std::move(frames[i]));
            return true;
        }
        if (!meta.tooShort) {
            std::fprintf(stderr, "[video] %s: %s\n", path.c_str(), e.c_str());
            std::lock_guard<std::mutex> lk(mu_);
            ++failures_;
        }
        err = fileName(path) + ": " + e;
        path = index_->randomUsable(o.minLengthSec, rng);
    }
    return false;
}

bool VideoSource::decodeDirect(const std::string& key, int maxEdge, DecodedImage& out, std::string& err) {
    const std::string prefix = kPoolPrefix;
    if (key.rfind(prefix, 0) == 0) {
        if (loadPooled(key.substr(prefix.size()), maxEdge, out)) return true;
        // Gone or unreadable: deliver a live frame instead (from a random video).
        std::mt19937& rng = threadRng();
        const std::string path = index_->randomUsable(options().minLengthSec, rng);
        return grabLive(maxEdge, path, out, err);
    }
    if (!grabLive(maxEdge, key, out, err)) return false;
    maybeSaveToPool(out);
    return true;
}

std::string VideoSource::describe() const {
    const std::string r = index_->root();
    std::error_code ec;
    if (!r.empty() && std::filesystem::is_regular_file(toPath(r), ec)) return "video file " + fileName(r);
    return "video folder " + r;
}

VideoSource::Stats VideoSource::stats() const {
    Stats s;
    std::vector<double> v;
    {
        std::lock_guard<std::mutex> lk(mu_);
        s.grabs = grabs_;
        s.opens = opens_;
        s.poolLoads = poolLoads_;
        s.failures = failures_;
        v = recentMs_;
    }
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    s.p50Ms = v[v.size() / 2];
    s.p95Ms = v[std::min(v.size() - 1, v.size() * 95 / 100)];
    return s;
}

}  // namespace it
