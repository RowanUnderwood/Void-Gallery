#pragma once
// List of the videos under a root folder, for the video-folder image source.
//
// The folder is walked recursively on a background thread (big network shares can take minutes),
// with progress for the loading screen. The result is saved to disk so the next start (e.g. the
// screensaver kicking in) can use the saved list immediately while a background rescan refreshes
// it. Per-file facts learned while grabbing frames (length, unreadable) are kept in the same file,
// so short or broken videos are skipped on later runs without being opened again.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace it {

class VideoIndex {
public:
    explicit VideoIndex(std::string savePath);
    ~VideoIndex();  // cancels a running scan (without waiting for it)
    VideoIndex(const VideoIndex&) = delete;
    VideoIndex& operator=(const VideoIndex&) = delete;

    // Switches to `root`: publishes the saved list for it (if any) and starts a background scan.
    // Calling it again with the same root does nothing unless `forceRescan`.
    void setRoot(const std::string& root, bool forceRescan = false);
    void rescan() { setRoot(root(), true); }

    struct Progress {
        bool scanning = false;
        bool haveList = false;     // a list (saved or scanned) is available
        bool partial = false;      // ... but only what the first, still running scan has found so far
        size_t folders = 0;        // folders visited by the running scan
        size_t found = 0;          // videos found by the running scan
        std::string current;       // folder being scanned
        size_t videos = 0;         // videos in the published list
        size_t unusable = 0;       // of those: unreadable or too short
        int64_t scannedAt = 0;     // unix time of the published list
        std::string error;         // root missing / unreadable
    };
    Progress progress(double minLengthSec) const;

    std::string root() const;
    // Increases whenever a new list is published (saved list loaded, or a scan finished).
    uint64_t generation() const;

    // Videos that are not known to be unreadable or shorter than `minLengthSec`.
    std::vector<std::string> usable(double minLengthSec) const;
    // A random usable video (empty if there are none), for replacing one that turned out unusable.
    std::string randomUsable(double minLengthSec, std::mt19937& rng) const;
    // Known facts about a file: duration < 0 = unknown.
    bool isUsable(const std::string& path, double minLengthSec) const;

    // From loader threads after a grab: the video's length, or that it could not be read.
    void report(const std::string& path, double durationSec, bool failed);

    // Main thread: writes the list if something changed (at most every `minIntervalSec`).
    void saveIfDirty(double nowSec, double minIntervalSec = 30.0);

    // Synchronous walk (used by the scan thread and by tests). Returns false if cancelled.
    struct Entry {
        std::string path;
        uint64_t size = 0;
        int64_t mtime = 0;
        double duration = -1.0;
        int failures = 0;
    };
    struct ScanState {
        std::atomic<bool> cancel{false};
        std::atomic<size_t> folders{0};
        std::atomic<size_t> found{0};
        std::mutex mu;
        std::string current;
    };
    // Folders are listed by `threads` workers at once (network shares are latency-bound). If
    // `partial` is set it receives what has been found so far now and then (first scans show
    // images before the whole tree has been walked).
    static bool walk(const std::string& root, ScanState& st, std::vector<Entry>& out, std::string* err = nullptr,
                     int threads = 8, const std::function<void(std::vector<Entry>)>& partial = {});

private:
    struct Shared;  // also owned by the scan thread, which may outlive a cancel
    std::shared_ptr<Shared> s_;
};

}  // namespace it
