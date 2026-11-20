#include "assets/VideoFrameUtil.h"

#include <algorithm>
#include <cmath>

namespace it {

namespace {
inline int luma(const uint8_t* p) { return (p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8; }  // Rec.709

// A row/column is "bar" if almost none of its pixels are brighter than near-black.
constexpr int kBarLuma = 32;
constexpr double kBarBrightFraction = 0.02;
}  // namespace

void videoTimeWindow(double dur, const VideoGrabOptions& o, double& start, double& end) {
    start = 0.0;
    end = std::max(0.0, dur);
    if (dur <= 0.0) return;
    if (o.skipEnds) {
        double s = 0.0, e = 0.0;  // seconds to skip at each end
        if (o.customSkip) {
            s = std::max(0.0, o.skipStartMin) * 60.0;
            e = std::max(0.0, o.skipEndMin) * 60.0;
        } else if (dur > 40.0 * 60.0) {
            s = 4.0 * 60.0;
            e = 8.0 * 60.0;
        } else if (dur > 15.0 * 60.0) {
            s = 2.0 * 60.0;
            e = 4.0 * 60.0;
        }
        start = s;
        end = dur - e;
        if (end - start < dur * 0.1) {  // too short for this much skipping: keep the middle
            start = dur * 0.1;
            end = dur * 0.9;
        }
    }
    // Seeking to the very last second can land past the final keyframe and decode nothing.
    if (dur > 4.0) end = std::min(end, dur - 1.0);
}

bool isMostlyBlack(const uint8_t* rgba, int w, int h) {
    if (w <= 0 || h <= 0) return true;
    constexpr int kGrid = 64;
    double sum = 0.0, sum2 = 0.0;
    int n = 0;
    for (int gy = 0; gy < kGrid; ++gy) {
        const int y = (gy * 2 + 1) * h / (kGrid * 2);
        for (int gx = 0; gx < kGrid; ++gx) {
            const int x = (gx * 2 + 1) * w / (kGrid * 2);
            const double l = luma(rgba + (static_cast<size_t>(y) * w + x) * 4);
            sum += l;
            sum2 += l * l;
            ++n;
        }
    }
    const double mean = sum / n;
    const double sd = std::sqrt(std::max(0.0, sum2 / n - mean * mean));
    return mean < 18.0 || sd < 6.0;
}

bool findLetterbox(const uint8_t* rgba, int w, int h, int& x0, int& y0, int& x1, int& y1) {
    x0 = 0;
    y0 = 0;
    x1 = w;
    y1 = h;
    if (w < 16 || h < 16) return false;
    auto rowIsBar = [&](int y) {
        int bright = 0;
        const uint8_t* row = rgba + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) bright += luma(row + x * 4) > kBarLuma;
        return bright <= w * kBarBrightFraction;
    };
    auto colIsBar = [&](int x, int ya, int yb) {
        int bright = 0;
        for (int y = ya; y < yb; ++y) bright += luma(rgba + (static_cast<size_t>(y) * w + x) * 4) > kBarLuma;
        return bright <= (yb - ya) * kBarBrightFraction;
    };
    // Real bars are the same size on both sides; a dark background on one side of the shot is not
    // a bar. So only the part both sides have in common is cropped.
    int top = 0, bottom = h;
    while (top < h && rowIsBar(top)) ++top;
    while (bottom > top && rowIsBar(bottom - 1)) --bottom;
    const int vBar = std::min(top, h - bottom);
    top = vBar;
    bottom = h - vBar;
    // Accept 2%..40% of the height as bars; more is a dark scene, not a letterbox.
    const int vBars = top + (h - bottom);
    if (vBars < h * 0.02 || vBars > h * 0.40) {
        top = 0;
        bottom = h;
    }
    int left = 0, right = w;
    while (left < w && colIsBar(left, top, bottom)) ++left;
    while (right > left && colIsBar(right - 1, top, bottom)) --right;
    const int hBar = std::min(left, w - right);
    left = hBar;
    right = w - hBar;
    const int hBars = left + (w - right);
    if (hBars < w * 0.02 || hBars > w * 0.40) {
        left = 0;
        right = w;
    }
    x0 = left;
    y0 = top;
    x1 = right;
    y1 = bottom;
    return x0 > 0 || y0 > 0 || x1 < w || y1 < h;
}

bool isVideoFile(const std::string& path) {
    const auto dot = path.find_last_of('.');
    const auto slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    std::string ext = path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const char* const kExts[] = {"mp4", "m4v", "mkv", "avi", "mov", "wmv", "flv", "webm",
                                        "mpg", "mpeg", "ts", "m2ts", "mts", "ogv", "vob"};
    for (const char* e : kExts)
        if (ext == e) return true;
    return false;
}

}  // namespace it
