#pragma once
// "Living Frames" (desktop + IT_VIDEO): grabs short ~2 s looping video clips on a background
// thread and supplies animated GL textures for a handful of hero paintings/cards so occasional
// pictures gently come alive without hitching the render thread.

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "assets/Decoder.h"
#include "assets/VideoFrameUtil.h"
#include "render/GlApi.h"

namespace it {

class VideoIndex;

class LivingFrames {
public:
    LivingFrames();
    ~LivingFrames();

    void configure(bool enabled, int targetSlots, std::shared_ptr<VideoIndex> index, const VideoGrabOptions& opts,
                   int anisotropy);
    // Main thread, once per frame: uploads at most 1 queued clip frame and advances animation clocks.
    void update(float dt);
    void release();

    // Returns an animated GL texture for a hero slot (0..targetSlots-1), or 0 if not ready yet.
    // Optionally writes the clip's aspect ratio.
    GLuint textureForSlot(size_t slot, float* outRatio = nullptr) const;
    int activeClipCount() const;

private:
#if defined(IT_VIDEO)
    struct PendingClip {
        std::vector<DecodedImage> frames;
        std::string label;
    };
    struct LiveClip {
        std::vector<GLuint> texs;
        std::vector<DecodedImage> pendingUpload;
        float fps = 12.0f;
        float time = 0.0f;
        float age = 0.0f;
        float ratio = 16.0f / 9.0f;
        std::string label;
        void clearGl();
    };
    void workerLoop();

    std::shared_ptr<VideoIndex> index_;
    std::string lastRoot_;
    VideoGrabOptions opts_;
    int targetSlots_ = 0;
    int aniso_ = 4;
    bool enabled_ = false;
    std::vector<LiveClip> clips_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<PendingClip> readyClips_;
    bool stop_ = false;
    std::thread worker_;
#endif
};

}  // namespace it
