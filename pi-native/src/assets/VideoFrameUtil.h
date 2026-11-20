#pragma once
// Pure helpers for the video-folder image source (no ffmpeg dependency, so they build and are
// unit-tested on every platform): which part of a video to pick frames from, and checks/crops
// applied to a grabbed frame.

#include <cstdint>
#include <string>

namespace it {

struct VideoGrabOptions {
    bool skipEnds = true;          // avoid intros and credits
    bool customSkip = false;       // false: automatic tiers by length; true: the minutes below
    double skipStartMin = 2.0;
    double skipEndMin = 4.0;
    double minLengthSec = 60.0;    // shorter videos are skipped (0 = keep all)
    bool rejectBlack = true;       // retry frames that are (almost) black or flat
    bool cropLetterbox = true;     // cut off black bars
};

// Time window [start, end] in seconds that frames are picked from.
// Automatic tiers (from the original screenshot script): <= 15 min: whole video; <= 40 min: skip
// the first 2 and last 4 min; longer: skip the first 4 and last 8 min. If skipping would leave
// less than 10% of the video, the middle 80% is used instead.
void videoTimeWindow(double durationSec, const VideoGrabOptions& o, double& start, double& end);

// True if the frame is (almost) black or a flat colour: a fade, a scene cut or a title card.
// `rgba` is tightly packed RGBA8, any row order.
bool isMostlyBlack(const uint8_t* rgba, int w, int h);

// Finds black bars (letterbox / pillarbox) around the picture. Returns false (and the full
// rectangle) if there are none, or if the "bars" would cover so much that it is more likely a
// dark scene. Crop is in pixel rows/columns, top-row-first coordinates.
bool findLetterbox(const uint8_t* rgba, int w, int h, int& x0, int& y0, int& x1, int& y1);

// ".mkv", ".MP4" ... -> true for the container types the video source accepts.
bool isVideoFile(const std::string& path);

}  // namespace it
