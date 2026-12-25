#include "assets/LivingFrames.h"

#if defined(IT_VIDEO)
#include <algorithm>
#include <cmath>
#include <random>

#include "assets/VideoFrameGrabber.h"
#include "assets/VideoIndex.h"
#include "render/Gl.h"
#endif

namespace it {

#if defined(IT_VIDEO)

void LivingFrames::LiveClip::clearGl() {
    if (!texs.empty()) {
        glDeleteTextures(static_cast<GLsizei>(texs.size()), texs.data());
        texs.clear();
    }
    pendingUpload.clear();
}

LivingFrames::LivingFrames() { worker_ = std::thread(&LivingFrames::workerLoop, this); }

LivingFrames::~LivingFrames() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    release();
}

void LivingFrames::release() {
    for (auto& c : clips_) c.clearGl();
    clips_.clear();
}

void LivingFrames::configure(bool enabled, int targetSlots, std::shared_ptr<VideoIndex> index,
                             const VideoGrabOptions& opts, int anisotropy) {
    bool flushClips = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        const std::string curRoot = index ? index->root() : std::string();
        const bool sourceChanged = (index_ != index) || (curRoot != lastRoot_);
        enabled_ = enabled && index != nullptr && targetSlots > 0;
        targetSlots_ = enabled_ ? std::clamp(targetSlots, 1, 6) : 0;
        index_ = std::move(index);
        lastRoot_ = curRoot;
        opts_ = opts;
        aniso_ = anisotropy;
        if (!enabled_ || sourceChanged) {
            readyClips_.clear();
            flushClips = sourceChanged;
        }
    }
    if (!enabled || flushClips) {
        release();
    } else if (static_cast<int>(clips_.size()) > targetSlots) {
        for (size_t i = targetSlots; i < clips_.size(); ++i) clips_[i].clearGl();
        clips_.resize(static_cast<size_t>(targetSlots));
    }
    cv_.notify_one();
}

void LivingFrames::workerLoop() {
    std::mt19937 rng(std::random_device{}());
    for (;;) {
        std::shared_ptr<VideoIndex> idx;
        VideoGrabOptions opts;
        int want = 0;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] {
                return stop_ || (enabled_ && index_ && static_cast<int>(readyClips_.size()) < std::max(2, targetSlots_));
            });
            if (stop_) return;
            idx = index_;
            opts = opts_;
            want = targetSlots_;
        }
        if (!idx || want <= 0) continue;
        const std::string path = idx->randomUsable(opts.minLengthSec, rng);
        if (path.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        std::vector<DecodedImage> frames;
        double startTime = 0.0;
        std::string err;
        // Compact 512 px max-edge, 24 frames at 12 fps (~2 s smooth loop, ~18 MB VRAM per clip).
        if (grabVideoClip(path, opts, rng, 512, 24, 12.0f, frames, startTime, err) && frames.size() >= 6) {
            std::lock_guard<std::mutex> lk(mu_);
            if (enabled_ && static_cast<int>(readyClips_.size()) < std::max(2, targetSlots_) + 1) {
                readyClips_.push_back(PendingClip{std::move(frames), path});
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
}

void LivingFrames::update(float dt) {
    if (!enabled_ || targetSlots_ <= 0) return;

    // Upload at most 2 frames per tick across all clips so frame time stays flat.
    int uploaded = 0;
    for (auto& c : clips_) {
        c.time += dt;
        c.age += dt;
        while (!c.pendingUpload.empty() && uploaded < 2) {
            DecodedImage img = std::move(c.pendingUpload.back());
            c.pendingUpload.pop_back();
            const GLuint id = gl::createTexture(img, gl::TextureOptions{true, true, false, aniso_});
            if (id) c.texs.push_back(id);
            ++uploaded;
        }
    }

    // Pull a newly decoded clip either into an empty slot or to refresh the oldest clip (> 35 s).
    PendingClip next;
    bool haveNext = false;
    int replaceIdx = -1;
    if (static_cast<int>(clips_.size()) < targetSlots_) {
        replaceIdx = static_cast<int>(clips_.size());
    } else {
        float oldest = 35.0f;
        for (int i = 0; i < static_cast<int>(clips_.size()); ++i) {
            if (clips_[i].age > oldest && clips_[i].pendingUpload.empty()) {
                oldest = clips_[i].age;
                replaceIdx = i;
            }
        }
    }
    if (replaceIdx >= 0) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!readyClips_.empty()) {
            next = std::move(readyClips_.front());
            readyClips_.pop_front();
            haveNext = true;
            cv_.notify_one();
        }
    }
    if (haveNext) {
        LiveClip clip;
        clip.label = std::move(next.label);
        if (!next.frames.empty() && next.frames.front().height > 0)
            clip.ratio = static_cast<float>(next.frames.front().width) / next.frames.front().height;
        // Reverse so pop_back() uploads frames in chronological order.
        std::reverse(next.frames.begin(), next.frames.end());
        clip.pendingUpload = std::move(next.frames);
        if (replaceIdx == static_cast<int>(clips_.size())) {
            clips_.push_back(std::move(clip));
        } else {
            clips_[replaceIdx].clearGl();
            clips_[replaceIdx] = std::move(clip);
        }
    }
}

GLuint LivingFrames::textureForSlot(size_t slot, float* outRatio) const {
    if (!enabled_ || slot >= clips_.size()) return 0;
    const LiveClip& c = clips_[slot];
    if (c.texs.size() < 4) return 0;
    if (outRatio) *outRatio = c.ratio;
    // Smooth ping-pong playback (0 -> N-1 -> 0) avoids jarring jump cuts on short clips!
    const int n = static_cast<int>(c.texs.size());
    const int cycle = std::max(1, (n - 1) * 2);
    const int f = static_cast<int>(c.time * c.fps) % cycle;
    const int idx = f < n ? f : (cycle - f);
    return c.texs[static_cast<size_t>(std::clamp(idx, 0, n - 1))];
}

int LivingFrames::activeClipCount() const {
    int n = 0;
    for (const auto& c : clips_)
        if (c.texs.size() >= 4) ++n;
    return n;
}

#else

LivingFrames::LivingFrames() = default;
LivingFrames::~LivingFrames() = default;
void LivingFrames::configure(bool, int, std::shared_ptr<VideoIndex>, const VideoGrabOptions&, int) {}
void LivingFrames::update(float) {}
void LivingFrames::release() {}
GLuint LivingFrames::textureForSlot(size_t, float*) const { return 0; }
int LivingFrames::activeClipCount() const { return 0; }

#endif

}  // namespace it
