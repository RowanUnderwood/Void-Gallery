#include "assets/Decoder.h"

#include <webp/decode.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>

namespace it {

namespace {

void fitWithin(int w, int h, int maxEdge, int& tw, int& th) {
    tw = w;
    th = h;
    if (maxEdge <= 0 || std::max(w, h) <= maxEdge) return;
    const double s = static_cast<double>(maxEdge) / std::max(w, h);
    tw = std::max(1, static_cast<int>(std::lround(w * s)));
    th = std::max(1, static_cast<int>(std::lround(h * s)));
}

bool scanAlpha(const std::vector<uint8_t>& rgba) {
    for (size_t i = 3; i < rgba.size(); i += 4)
        if (rgba[i] < 250) return true;
    return false;
}

// Tight bounds of the visible pixels (rows are already bottom-first, so v is GL-style).
void opaqueBounds(DecodedImage& img) {
    if (!img.hasAlpha) return;
    int x0 = img.width, y0 = img.height, x1 = -1, y1 = -1;
    for (int y = 0; y < img.height; ++y) {
        const uint8_t* row = img.rgba.data() + static_cast<size_t>(y) * img.width * 4;
        for (int x = 0; x < img.width; ++x) {
            if (row[x * 4 + 3] < 32) continue;
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
    }
    if (x1 < 0) return;  // fully transparent: keep the whole rectangle
    img.opaqueU0 = static_cast<float>(x0) / img.width;
    img.opaqueU1 = static_cast<float>(x1 + 1) / img.width;
    img.opaqueV0 = static_cast<float>(y0) / img.height;
    img.opaqueV1 = static_cast<float>(y1 + 1) / img.height;
}

// GL samples row 0 as the bottom of a texture, while decoders emit the top row first. three.js
// flips every texture on upload (Texture.flipY = true); doing the same here keeps all UV math
// (tunnel tiles, normal maps) identical to index.html.
void flipRows(std::vector<uint8_t>& rgba, int w, int h) {
    const size_t stride = static_cast<size_t>(w) * 4;
    std::vector<uint8_t> tmp(stride);
    for (int y = 0; y < h / 2; ++y) {
        uint8_t* a = rgba.data() + y * stride;
        uint8_t* b = rgba.data() + (h - 1 - y) * stride;
        std::memcpy(tmp.data(), a, stride);
        std::memcpy(a, b, stride);
        std::memcpy(b, tmp.data(), stride);
    }
}

bool isWebp(const uint8_t* d, size_t n) {
    return n >= 12 && std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "WEBP", 4) == 0;
}

const float* srgbToLinLut() {
    static float lut[256];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 256; ++i) {
            const float x = i / 255.0f;
            lut[i] = x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }
        init = true;
    }
    return lut;
}

uint8_t linToSrgb8(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::clamp(std::lround(s * 255.0f), 0l, 255l));
}

// Bleeds RGB from adjacent opaque pixels into fully transparent neighbours (2 passes) so bilinear
// filtering and mipmapping of cutout images never produce dark/white fringes.
void bleedTransparentEdges(DecodedImage& img) {
    if (!img.hasAlpha || img.width < 2 || img.height < 2) return;
    const int w = img.width, h = img.height;
    std::vector<uint8_t> tmp(img.rgba.size());
    for (int pass = 0; pass < 2; ++pass) {
        std::memcpy(tmp.data(), img.rgba.data(), img.rgba.size());
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t* dst = &img.rgba[(static_cast<size_t>(y) * w + x) * 4];
                if (dst[3] >= 8) continue;
                int r = 0, g = 0, b = 0, cnt = 0;
                const int y0 = std::max(0, y - 1), y1 = std::min(h - 1, y + 1);
                const int x0 = std::max(0, x - 1), x1 = std::min(w - 1, x + 1);
                for (int ny = y0; ny <= y1; ++ny) {
                    const uint8_t* row = tmp.data() + static_cast<size_t>(ny) * w * 4;
                    for (int nx = x0; nx <= x1; ++nx) {
                        const uint8_t* p = row + nx * 4;
                        if (p[3] >= 16 || (pass > 0 && (p[0] | p[1] | p[2]) != 0)) {
                            r += p[0];
                            g += p[1];
                            b += p[2];
                            ++cnt;
                        }
                    }
                }
                if (cnt > 0) {
                    dst[0] = static_cast<uint8_t>(r / cnt);
                    dst[1] = static_cast<uint8_t>(g / cnt);
                    dst[2] = static_cast<uint8_t>(b / cnt);
                }
            }
        }
    }
}

}  // namespace

void computeAccentColor(DecodedImage& img) {
    img.avgColor[0] = img.avgColor[1] = img.avgColor[2] = 0.5f;
    if (img.width <= 0 || img.height <= 0 || img.rgba.size() < static_cast<size_t>(img.width) * img.height * 4) return;
    const float* lut = srgbToLinLut();
    constexpr int kGrid = 24;
    double sr = 0.0, sg = 0.0, sb = 0.0, sw = 0.0;
    for (int gy = 0; gy < kGrid; ++gy) {
        const int y = (gy * 2 + 1) * img.height / (kGrid * 2);
        const uint8_t* row = img.rgba.data() + static_cast<size_t>(y) * img.width * 4;
        for (int gx = 0; gx < kGrid; ++gx) {
            const int x = (gx * 2 + 1) * img.width / (kGrid * 2);
            const uint8_t* p = row + x * 4;
            if (p[3] < 32) continue;
            const float r = lut[p[0]], g = lut[p[1]], b = lut[p[2]];
            const float hi = std::max({r, g, b}), lo = std::min({r, g, b});
            if (hi < 0.015f) continue;  // ignore near-black background pixels
            // Bias gently toward colourful pixels so scenes yield rich accents rather than flat grey.
            const float sat = (hi - lo) / std::max(hi, 1e-4f);
            const float w = (0.15f + sat * sat * 2.5f) * (p[3] / 255.0f);
            sr += r * w;
            sg += g * w;
            sb += b * w;
            sw += w;
        }
    }
    if (sw > 1e-5) {
        img.avgColor[0] = static_cast<float>(sr / sw);
        img.avgColor[1] = static_cast<float>(sg / sw);
        img.avgColor[2] = static_cast<float>(sb / sw);
    }
}

void downscaleRgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    const float* lut = srgbToLinLut();
    const double sx = static_cast<double>(sw) / dw;
    const double sy = static_cast<double>(sh) / dh;
    for (int y = 0; y < dh; ++y) {
        const int y0 = static_cast<int>(y * sy);
        const int y1 = std::max(y0 + 1, std::min(sh, static_cast<int>(std::ceil((y + 1) * sy))));
        for (int x = 0; x < dw; ++x) {
            const int x0 = static_cast<int>(x * sx);
            const int x1 = std::max(x0 + 1, std::min(sw, static_cast<int>(std::ceil((x + 1) * sx))));
            float acc[3] = {0.0f, 0.0f, 0.0f};
            uint32_t accA = 0;
            for (int yy = y0; yy < y1; ++yy) {
                const uint8_t* row = src + (static_cast<size_t>(yy) * sw + x0) * 4;
                for (int xx = x0; xx < x1; ++xx, row += 4) {
                    acc[0] += lut[row[0]];
                    acc[1] += lut[row[1]];
                    acc[2] += lut[row[2]];
                    accA += row[3];
                }
            }
            const uint32_t n = static_cast<uint32_t>((y1 - y0) * (x1 - x0));
            const float inv = 1.0f / static_cast<float>(n);
            uint8_t* o = dst + (static_cast<size_t>(y) * dw + x) * 4;
            o[0] = linToSrgb8(acc[0] * inv);
            o[1] = linToSrgb8(acc[1] * inv);
            o[2] = linToSrgb8(acc[2] * inv);
            o[3] = static_cast<uint8_t>((accA + n / 2) / n);
        }
    }
}

bool decodeImage(const uint8_t* data, size_t size, int maxEdge, DecodedImage& out, std::string* err) {
    out = DecodedImage{};
    if (!data || size == 0) {
        if (err) *err = "empty file";
        return false;
    }

    if (isWebp(data, size)) {
        WebPDecoderConfig cfg;
        if (!WebPInitDecoderConfig(&cfg)) {
            if (err) *err = "libwebp version mismatch";
            return false;
        }
        if (WebPGetFeatures(data, size, &cfg.input) != VP8_STATUS_OK) {
            if (err) *err = "bad webp header";
            return false;
        }
        int tw, th;
        fitWithin(cfg.input.width, cfg.input.height, maxEdge, tw, th);
        if (tw != cfg.input.width || th != cfg.input.height) {
            cfg.options.use_scaling = 1;
            cfg.options.scaled_width = tw;
            cfg.options.scaled_height = th;
        }
        out.width = tw;
        out.height = th;
        out.rgba.resize(static_cast<size_t>(tw) * th * 4);
        cfg.options.flip = 1;  // bottom row first, as GL expects (see flipRows)
        cfg.output.colorspace = MODE_RGBA;
        cfg.output.is_external_memory = 1;
        cfg.output.u.RGBA.rgba = out.rgba.data();
        cfg.output.u.RGBA.stride = tw * 4;
        cfg.output.u.RGBA.size = out.rgba.size();
        const VP8StatusCode st = WebPDecode(data, size, &cfg);
        WebPFreeDecBuffer(&cfg.output);
        if (st != VP8_STATUS_OK) {
            if (err) *err = "webp decode failed (" + std::to_string(st) + ")";
            out = DecodedImage{};
            return false;
        }
        out.hasAlpha = cfg.input.has_alpha && scanAlpha(out.rgba);
        opaqueBounds(out);
        bleedTransparentEdges(out);
        computeAccentColor(out);
        return true;
    }

    int w = 0, h = 0, n = 0;
    stbi_uc* px = stbi_load_from_memory(data, static_cast<int>(size), &w, &h, &n, 4);
    if (!px) {
        if (err) *err = std::string("decode failed: ") + stbi_failure_reason();
        return false;
    }
    int tw, th;
    fitWithin(w, h, maxEdge, tw, th);
    out.width = tw;
    out.height = th;
    out.rgba.resize(static_cast<size_t>(tw) * th * 4);
    if (tw == w && th == h) std::memcpy(out.rgba.data(), px, out.rgba.size());
    else downscaleRgba(px, w, h, out.rgba.data(), tw, th);
    stbi_image_free(px);
    flipRows(out.rgba, tw, th);
    out.hasAlpha = (n == 2 || n == 4) && scanAlpha(out.rgba);
    opaqueBounds(out);
    bleedTransparentEdges(out);
    computeAccentColor(out);
    return true;
}

}  // namespace it
