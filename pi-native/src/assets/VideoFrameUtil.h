#pragma once
// Pure helpers for the video-folder image source (no ffmpeg dependency, so they build and are
// unit-tested on every platform): time windows, black-frame / letterbox detection, HDR PQ/HLG
// tone mapping, and extension checks.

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
    bool hdrToneMap = true;        // tone-map PQ / HLG BT.2020 frames to SDR BT.709
    bool keyframeOnly = true;      // fast random still grab using keyframes
    bool hwAccel = true;           // probe NVDEC / D3D11VA / VA-API when available
};

void videoTimeWindow(double durationSec, const VideoGrabOptions& o, double& start, double& end);

// True if the frame (or crop sub-rectangle [x0,x1) x [y0,y1)) is (almost) black or flat.
bool isMostlyBlack(const uint8_t* rgba, int w, int h);
bool isMostlyBlackRect(const uint8_t* rgba, int stridePixels, int x0, int y0, int x1, int y1);

// Finds black bars (letterbox / pillarbox) around the picture (top-row-first pixel coordinates).
bool findLetterbox(const uint8_t* rgba, int w, int h, int& x0, int& y0, int& x1, int& y1);

// Tone-maps a 16-bit RGBA (little-endian 0..65535) HDR frame (PQ or HLG, optionally BT.2020)
// into 8-bit sRGB RGBA.
enum class HdrTransfer { None, PQ, HLG };
void toneMapHdrRgba16ToSrgb8(const uint16_t* srcRgba16, int w, int h, HdrTransfer transfer, bool bt2020,
                             uint8_t* dstRgba8);

// ".mkv", ".MP4" ... -> true for the container types the video source accepts.
bool isVideoFile(const std::string& path);

}  // namespace it
