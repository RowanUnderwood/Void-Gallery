#pragma once
// Pulls one still frame from a random point in a video file (ffmpeg; Windows build only).

#include <atomic>
#include <random>
#include <string>
#include <vector>

#include "assets/Decoder.h"
#include "assets/VideoFrameUtil.h"

namespace it {

struct VideoMeta {
    double duration = -1.0;  // seconds; < 0 = unknown
    double time = -1.0;      // where the returned frame is from
    int tries = 0;           // frames decoded (black-frame retries)
    bool tooShort = false;   // rejected for being shorter than minLengthSec (not an error)
};

// Opens `path` (UTF-8), picks a random time inside videoTimeWindow(), seeks to the keyframe at or
// before it and decodes one frame. With rejectBlack, a dark/flat frame is retried at another time
// (a few tries, then the last one is kept). The result is RGBA8 bottom-row-first like
// decodeImage(), corrected for non-square pixels and rotation, letterbox bars cropped if asked,
// and scaled so the longest edge is at most `maxEdge`.
// Returns false with `err` set if the file can't be opened/decoded or is shorter than
// minLengthSec (then meta.duration is still filled in when known).
bool grabRandomFrame(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                     DecodedImage& out, VideoMeta& meta, std::string& err);

// Same, but up to `count` frames from one open (opening is the slow part on a network share). The
// time window is split into `count` equal parts, one frame from each, so they come from different
// scenes. `times[i]` is where out[i] is from. True if at least one frame was grabbed.
bool grabRandomFrames(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                      int count, std::vector<DecodedImage>& out, std::vector<double>& times, VideoMeta& meta,
                      std::string& err);

// Grabs a short sequential burst (~2 s, up to `maxFrames` frames at ~targetFps) from a random point
// in `path`, for "Living Frames" animated video stills.
bool grabVideoClip(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                   int maxFrames, float targetFps, std::vector<DecodedImage>& out, double& startTime,
                   std::string& err);

}  // namespace it
