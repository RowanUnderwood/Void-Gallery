#include "assets/VideoFrameUtil.h"

#include <algorithm>
#include <cmath>

namespace it {

namespace {
inline int luma(const uint8_t* p) { return (p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8; }  // Rec.709

constexpr int kBarLuma = 32;
constexpr double kBarBrightFraction = 0.02;

// Precomputed 12-bit LUTs (4096 entries) for fast PQ (ST 2084) and HLG (ARIB STD-B67) EOTF.
const float* pqLut() {
    static float lut[4096];
    static bool init = false;
    if (!init) {
        constexpr double m1 = 2610.0 / 16384.0;
        constexpr double m2 = 2523.0 / 4096.0 * 128.0;
        constexpr double c1 = 3424.0 / 4096.0;
        constexpr double c2 = 2413.0 / 4096.0 * 32.0;
        constexpr double c3 = 2392.0 / 4096.0 * 32.0;
        for (int i = 0; i < 4096; ++i) {
            const double v = i / 4095.0;
            const double vp = std::pow(v, 1.0 / m2);
            const double num = std::max(vp - c1, 0.0);
            const double den = std::max(c2 - c3 * vp, 1e-6);
            // Output in SDR-relative units where 203 nits = 1.0 (10000 / 203 ~= 49.26).
            lut[i] = static_cast<float>(std::pow(num / den, 1.0 / m1) * (10000.0 / 203.0));
        }
        init = true;
    }
    return lut;
}

const float* hlgLut() {
    static float lut[4096];
    static bool init = false;
    if (!init) {
        constexpr double a = 0.17883277;
        constexpr double b = 0.28466892;
        constexpr double c = 0.55991073;
        for (int i = 0; i < 4096; ++i) {
            const double e = i / 4095.0;
            const double lin = e <= 0.5 ? (e * e) / 3.0 : (std::exp((e - c) / a) + b) / 12.0;
            // Scale HLG peak (1000 nits) into SDR-relative units (~1000 / 203 ~= 4.9).
            lut[i] = static_cast<float>(lin * 4.5);
        }
        init = true;
    }
    return lut;
}

inline uint8_t linToSrgb8(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::clamp(static_cast<int>(s * 255.0f + 0.5f), 0, 255));
}

inline float hable(float x) {
    constexpr float A = 0.15f, B = 0.50f, C = 0.10f, D = 0.20f, E = 0.02f, F = 0.30f;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}
}  // namespace

void videoTimeWindow(double dur, const VideoGrabOptions& o, double& start, double& end) {
    start = 0.0;
    end = std::max(0.0, dur);
    if (dur <= 0.0) return;
    if (o.skipEnds) {
        double s = 0.0, e = 0.0;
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
        if (end - start < dur * 0.1) {
            start = dur * 0.1;
            end = dur * 0.9;
        }
    }
    if (dur > 4.0) end = std::min(end, dur - 1.0);
}

bool isMostlyBlackRect(const uint8_t* rgba, int stridePixels, int x0, int y0, int x1, int y1) {
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return true;
    constexpr int kGrid = 64;
    double sum = 0.0, sum2 = 0.0;
    int n = 0;
    for (int gy = 0; gy < kGrid; ++gy) {
        const int y = y0 + (gy * 2 + 1) * h / (kGrid * 2);
        const uint8_t* row = rgba + static_cast<size_t>(y) * stridePixels * 4;
        for (int gx = 0; gx < kGrid; ++gx) {
            const int x = x0 + (gx * 2 + 1) * w / (kGrid * 2);
            const double l = luma(row + x * 4);
            sum += l;
            sum2 += l * l;
            ++n;
        }
    }
    const double mean = sum / n;
    const double sd = std::sqrt(std::max(0.0, sum2 / n - mean * mean));
    return mean < 18.0 || sd < 6.0;
}

bool isMostlyBlack(const uint8_t* rgba, int w, int h) { return isMostlyBlackRect(rgba, w, 0, 0, w, h); }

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
    int top = 0, bottom = h;
    while (top < h && rowIsBar(top)) ++top;
    while (bottom > top && rowIsBar(bottom - 1)) --bottom;
    const int vBar = std::min(top, h - bottom);
    top = vBar;
    bottom = h - vBar;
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

void toneMapHdrRgba16ToSrgb8(const uint16_t* src, int w, int h, HdrTransfer transfer, bool bt2020, uint8_t* dst) {
    const float* lut = transfer == HdrTransfer::HLG ? hlgLut() : pqLut();
    const float whiteInv = 1.0f / hable(6.0f);  // ~1200 nit highlight shoulder
    const size_t total = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < total; ++i) {
        const uint16_t* s = src + i * 4;
        float r = lut[s[0] >> 4];
        float g = lut[s[1] >> 4];
        float b = lut[s[2] >> 4];
        if (bt2020) {
            // ITU-R BT.2020 -> BT.709 linear gamut matrix with luminance-preserving soft gamut clamp.
            const float y2020 = 0.2627f * r + 0.6780f * g + 0.0593f * b;
            float r709 = 1.6605f * r - 0.5876f * g - 0.0728f * b;
            float g709 = -0.1246f * r + 1.1329f * g - 0.0083f * b;
            float b709 = -0.0182f * r - 0.1006f * g + 1.1187f * b;
            const float minC = std::min({r709, g709, b709});
            if (minC < 0.0f && y2020 > 1e-6f) {
                const float t = y2020 / (y2020 - minC);
                r709 = y2020 + (r709 - y2020) * t;
                g709 = y2020 + (g709 - y2020) * t;
                b709 = y2020 + (b709 - y2020) * t;
            }
            r = std::max(0.0f, r709);
            g = std::max(0.0f, g709);
            b = std::max(0.0f, b709);
        }
        // Luminance-preserving Hable tone map calibrated so 100-203 nit SDR/diffuse white matches normal SDR stills.
        const float y = std::max(0.2126f * r + 0.7152f * g + 0.0722f * b, 1e-6f);
        const float ym = hable(y * 2.2f) * whiteInv;
        const float scale = ym / y;
        // Gentle roll-off desaturation on very bright highlights.
        const float desat = std::clamp((y - 1.2f) * 0.12f, 0.0f, 0.45f);
        r = r * scale + (ym - r * scale) * desat;
        g = g * scale + (ym - g * scale) * desat;
        b = b * scale + (ym - b * scale) * desat;
        uint8_t* d = dst + i * 4;
        d[0] = linToSrgb8(r);
        d[1] = linToSrgb8(g);
        d[2] = linToSrgb8(b);
        d[3] = 255;
    }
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
