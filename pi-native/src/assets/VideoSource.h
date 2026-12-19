#pragma once
// Image source that grabs a random still from a video every time it is asked for a key (the key
// is the video's path). Windows build only (needs ffmpeg, IT_VIDEO).
//
// Two things keep it fast enough for the hungry modes:
// - Several frames are grabbed per opened file (opening is the slow part on a network share); the
//   extra ones wait in a small queue and are handed out for later requests, in random order so
//   frames of one video don't end up side by side.
// - Warm-start pool: about one grabbed frame a second is also saved as a small WebP in a pool on
//   local disk. The next run (each screensaver start is a fresh process) shows those first, so it
//   has hundreds of different pictures within seconds instead of waiting on the disks.

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "assets/Decoder.h"
#include "assets/ImageSource.h"
#include "assets/VideoFrameUtil.h"
#include "assets/VideoIndex.h"

namespace it {

class VideoSource : public ImageSource {
public:
    static constexpr int kFramesPerOpen = 3;
    static constexpr size_t kMaxSpares = 24;
    static constexpr int kPoolSize = 300;
    static constexpr const char* kPoolPrefix = "pool:";  // key prefix for warm-start pool files

    explicit VideoSource(std::shared_ptr<VideoIndex> index);
    ~VideoSource() override;

    const std::shared_ptr<VideoIndex>& index() const { return index_; }
    void setOptions(const VideoGrabOptions& o);
    VideoGrabOptions options() const;

    // Warm-start pool folder for the current video folder (created if missing). Returns the keys of
    // the frames saved there by earlier runs. Drops spare frames of a previous folder.
    std::vector<std::string> setPool(const std::string& dir);

    bool fetch(const std::string& path, std::vector<uint8_t>& out, std::string* err, bool revalidate) override;
    bool decodesDirectly() const override { return true; }
    bool decodeDirect(const std::string& key, int maxEdge, DecodedImage& out, std::string& err) override;
    bool keysAreStable() const override { return false; }
    std::string describe() const override;

    struct Stats {
        size_t grabs = 0;      // frames delivered from videos
        size_t opens = 0;      // video files opened for them
        size_t poolLoads = 0;  // frames delivered from the warm-start pool
        size_t failures = 0;   // videos that could not be read
        double p50Ms = 0.0;    // time per opened file (open + seeks + decodes + convert)
        double p95Ms = 0.0;
    };
    Stats stats() const;

private:
    bool grabLive(int maxEdge, const std::string& key, DecodedImage& out, std::string& err);
    bool loadPooled(const std::string& file, int maxEdge, DecodedImage& out);
    void maybeSaveToPool(const DecodedImage& img);

    std::shared_ptr<VideoIndex> index_;
    mutable std::mutex mu_;
    VideoGrabOptions opts_;
    std::vector<DecodedImage> spares_;  // extra frames from multi-frame grabs
    std::vector<double> recentMs_;      // ring of the last open times
    size_t recentPos_ = 0;
    size_t grabs_ = 0, opens_ = 0, poolLoads_ = 0, failures_ = 0;
    std::string poolDir_;
    int poolCount_ = 0;  // slots filled so far (0..kPoolSize)
    std::chrono::steady_clock::time_point lastPoolSave_{};

    // Dedicated background writer for warm-start pool WebP encoding so decode workers never block.
    struct PoolJob {
        std::string dir;
        int slot;
        DecodedImage img;
    };
    void poolWriterLoop();
    std::mutex poolMu_;
    std::condition_variable poolCv_;
    std::deque<PoolJob> poolQueue_;
    bool poolStop_ = false;
    std::thread poolThread_;
};

}  // namespace it
