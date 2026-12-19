#include "assets/VideoFrameGrabber.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
}

namespace it {

namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kTimeout = std::chrono::seconds(15);
constexpr int kMaxPackets = 3000;

struct Deadline {
    Clock::time_point until;
};
int interruptCb(void* p) { return Clock::now() > static_cast<Deadline*>(p)->until ? 1 : 0; }

std::string avErr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, buf, sizeof(buf));
    return buf;
}

struct Ctx {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    AVBufferRef* hwDev = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
    AVFrame* swFrame = nullptr;
    SwsContext* sws = nullptr;
    Deadline deadline;
    ~Ctx() {
        sws_freeContext(sws);
        av_frame_free(&swFrame);
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&dec);
        av_buffer_unref(&hwDev);
        avformat_close_input(&fmt);
    }
};

// Probes an available hardware decoder device (NVDEC / D3D11VA / VA-API) if compiled into FFmpeg.
void tryAttachHwAccel(Ctx& c, const AVCodec* codec) {
    static const AVHWDeviceType kTypes[] = {
#if defined(_WIN32)
        AV_HWDEVICE_TYPE_D3D11VA,
        AV_HWDEVICE_TYPE_CUDA,
#else
        AV_HWDEVICE_TYPE_CUDA,
        AV_HWDEVICE_TYPE_VAAPI,
#endif
    };
    for (AVHWDeviceType t : kTypes) {
        bool supported = false;
        for (int i = 0;; ++i) {
            const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
            if (!cfg) break;
            if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && cfg->device_type == t) {
                supported = true;
                break;
            }
        }
        if (!supported) continue;
        if (av_hwdevice_ctx_create(&c.hwDev, t, nullptr, nullptr, 0) == 0) {
            c.dec->hw_device_ctx = av_buffer_ref(c.hwDev);
            return;
        }
    }
}

const AVFrame* ensureCpuFrame(Ctx& c, std::string& err) {
    if (!c.hwDev || !c.frame->hw_frames_ctx) return c.frame;
    if (!c.swFrame) c.swFrame = av_frame_alloc();
    if (!c.swFrame) {
        err = "out of memory";
        return nullptr;
    }
    av_frame_unref(c.swFrame);
    if (av_hwframe_transfer_data(c.swFrame, c.frame, 0) < 0) {
        err = "hwframe transfer failed";
        return nullptr;
    }
    av_frame_copy_props(c.swFrame, c.frame);
    return c.swFrame;
}

bool decodeOne(Ctx& c, int si, std::string& err) {
    av_frame_unref(c.frame);
    for (int n = 0; n < kMaxPackets; ++n) {
        int r = av_read_frame(c.fmt, c.pkt);
        if (r < 0) {
            avcodec_send_packet(c.dec, nullptr);
            r = avcodec_receive_frame(c.dec, c.frame);
            if (r >= 0) return true;
            err = "no frame decoded (" + avErr(r) + ")";
            return false;
        }
        if (c.pkt->stream_index != si) {
            av_packet_unref(c.pkt);
            continue;
        }
        r = avcodec_send_packet(c.dec, c.pkt);
        av_packet_unref(c.pkt);
        if (r < 0 && r != AVERROR(EAGAIN)) {
            if (r == AVERROR_INVALIDDATA) continue;
            err = "decode error (" + avErr(r) + ")";
            return false;
        }
        r = avcodec_receive_frame(c.dec, c.frame);
        if (r == 0) {
            if (c.frame->flags & AV_FRAME_FLAG_CORRUPT) {
                av_frame_unref(c.frame);
                continue;
            }
            return true;
        }
        if (r != AVERROR(EAGAIN)) {
            err = "decode error (" + avErr(r) + ")";
            return false;
        }
    }
    err = "no frame within " + std::to_string(kMaxPackets) + " packets";
    return false;
}

void seekTo(Ctx& c, int si, double t, double duration, std::mt19937& rng) {
    AVStream* st = c.fmt->streams[si];
    int r = -1;
    if (duration > 0.0) {
        int64_t ts = av_rescale_q(static_cast<int64_t>(t * AV_TIME_BASE), AV_TIME_BASE_Q, st->time_base);
        if (st->start_time != AV_NOPTS_VALUE) ts += st->start_time;
        r = av_seek_frame(c.fmt, si, ts, AVSEEK_FLAG_BACKWARD);
        if (r < 0) r = avformat_seek_file(c.fmt, si, INT64_MIN, ts, ts, 0);
    }
    if (r < 0 && c.fmt->pb) {
        const int64_t size = avio_size(c.fmt->pb);
        if (size > 0) {
            const double f =
                duration > 0.0 ? t / duration : std::uniform_real_distribution<double>(0.1, 0.9)(rng);
            av_seek_frame(c.fmt, -1, static_cast<int64_t>(size * f), AVSEEK_FLAG_BYTE);
        }
    }
    avcodec_flush_buffers(c.dec);
}

int swsColorspace(const AVFrame* f) {
    switch (f->colorspace) {
        case AVCOL_SPC_BT709: return SWS_CS_ITU709;
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M: return SWS_CS_ITU601;
        case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
        case AVCOL_SPC_FCC: return SWS_CS_FCC;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
        default: return f->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    }
}

HdrTransfer detectHdrTransfer(const AVFrame* f, const AVStream* st) {
    const AVColorTransferCharacteristic trc =
        f->color_trc != AVCOL_TRC_UNSPECIFIED ? f->color_trc : st->codecpar->color_trc;
    if (trc == AVCOL_TRC_SMPTE2084) return HdrTransfer::PQ;
    if (trc == AVCOL_TRC_ARIB_STD_B67) return HdrTransfer::HLG;
    return HdrTransfer::None;
}

bool isBt2020(const AVFrame* f, const AVStream* st) {
    const AVColorPrimaries pri =
        f->color_primaries != AVCOL_PRI_UNSPECIFIED ? f->color_primaries : st->codecpar->color_primaries;
    const AVColorSpace spc = f->colorspace != AVCOL_SPC_UNSPECIFIED ? f->colorspace : st->codecpar->color_space;
    return pri == AVCOL_PRI_BT2020 || spc == AVCOL_SPC_BT2020_NCL || spc == AVCOL_SPC_BT2020_CL;
}

void rotateRgba(std::vector<uint8_t>& px, int& w, int& h, int cw) {
    if (cw == 0) return;
    std::vector<uint8_t> out(px.size());
    const int nw = (cw == 180) ? w : h, nh = (cw == 180) ? h : w;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int dx, dy;
            if (cw == 90) dx = h - 1 - y, dy = x;
            else if (cw == 180) dx = w - 1 - x, dy = h - 1 - y;
            else dx = y, dy = w - 1 - x;
            std::memcpy(&out[(static_cast<size_t>(dy) * nw + dx) * 4], &px[(static_cast<size_t>(y) * w + x) * 4], 4);
        }
    px.swap(out);
    w = nw;
    h = nh;
}

int displayRotation(const AVStream* st) {
    const AVPacketSideData* sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                         st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (!sd || sd->size < 9 * 4) return 0;
    const double ccw = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
    if (std::isnan(ccw)) return 0;
    int cw = static_cast<int>(std::lround(-ccw / 90.0)) * 90;
    return ((cw % 360) + 360) % 360;
}

bool frameToRgba(Ctx& c, const AVStream* st, int maxEdge, int rotation, bool hdrToneMap, std::vector<uint8_t>& px,
                 int& w, int& h, std::string& err) {
    const AVFrame* f = ensureCpuFrame(c, err);
    if (!f) return false;
    AVRational sar = f->sample_aspect_ratio.num > 0 ? f->sample_aspect_ratio : st->sample_aspect_ratio;
    double dw = f->width, dh = f->height;
    if (sar.num > 0 && sar.den > 0) dw = dw * sar.num / sar.den;
    if (maxEdge > 0 && std::max(dw, dh) > maxEdge) {
        const double s = maxEdge / std::max(dw, dh);
        dw *= s;
        dh *= s;
    }
    w = std::max(2, static_cast<int>(std::lround(dw)));
    h = std::max(2, static_cast<int>(std::lround(dh)));
    const HdrTransfer trc = hdrToneMap ? detectHdrTransfer(f, st) : HdrTransfer::None;
    const int srcRange = f->color_range == AVCOL_RANGE_JPEG ? 1 : 0;

    if (trc != HdrTransfer::None) {
        // Preserve 10/12-bit precision via RGBA64LE, then apply PQ/HLG + BT.2020 -> BT.709 tone mapping.
        c.sws = sws_getCachedContext(c.sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h,
                                     AV_PIX_FMT_RGBA64LE, SWS_AREA, nullptr, nullptr, nullptr);
        if (!c.sws) {
            err = "unsupported HDR pixel format";
            return false;
        }
        sws_setColorspaceDetails(c.sws, sws_getCoefficients(swsColorspace(f)), srcRange,
                                 sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
        std::vector<uint16_t> rgba16(static_cast<size_t>(w) * h * 4, 0);
        uint8_t* dst[4] = {reinterpret_cast<uint8_t*>(rgba16.data()), nullptr, nullptr, nullptr};
        int dstStride[4] = {w * 8, 0, 0, 0};
        sws_scale(c.sws, f->data, f->linesize, 0, f->height, dst, dstStride);
        px.resize(static_cast<size_t>(w) * h * 4);
        toneMapHdrRgba16ToSrgb8(rgba16.data(), w, h, trc, isBt2020(f, st), px.data());
    } else {
        c.sws = sws_getCachedContext(c.sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h,
                                     AV_PIX_FMT_RGBA, SWS_AREA, nullptr, nullptr, nullptr);
        if (!c.sws) {
            err = "unsupported pixel format";
            return false;
        }
        sws_setColorspaceDetails(c.sws, sws_getCoefficients(swsColorspace(f)), srcRange,
                                 sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
        px.assign(static_cast<size_t>(w) * h * 4, 0);
        uint8_t* dst[4] = {px.data(), nullptr, nullptr, nullptr};
        int dstStride[4] = {w * 4, 0, 0, 0};
        sws_scale(c.sws, f->data, f->linesize, 0, f->height, dst, dstStride);
        for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    }
    rotateRgba(px, w, h, rotation);
    return true;
}

bool openVideo(Ctx& c, const std::string& path, const VideoGrabOptions& opts, int& si, VideoMeta& meta,
               std::string& err) {
    static const bool quiet = (av_log_set_level(AV_LOG_FATAL), true);
    (void)quiet;
    c.deadline.until = Clock::now() + kTimeout;
    c.fmt = avformat_alloc_context();
    if (!c.fmt) {
        err = "out of memory";
        return false;
    }
    c.fmt->interrupt_callback = {interruptCb, &c.deadline};
    c.fmt->probesize = 2 * 1024 * 1024;
    c.fmt->max_analyze_duration = AV_TIME_BASE;
    int r = avformat_open_input(&c.fmt, path.c_str(), nullptr, nullptr);
    if (r < 0) {
        err = "cannot open (" + avErr(r) + ")";
        return false;
    }
    const AVCodec* codec = nullptr;
    si = av_find_best_stream(c.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (si < 0 || c.fmt->streams[si]->codecpar->width <= 0 || !codec) {
        if ((r = avformat_find_stream_info(c.fmt, nullptr)) < 0) {
            err = "no stream info (" + avErr(r) + ")";
            return false;
        }
        si = av_find_best_stream(c.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    }
    if (si < 0 || !codec) {
        err = si == AVERROR_DECODER_NOT_FOUND ? "video codec not supported" : "no video stream";
        return false;
    }
    AVStream* st = c.fmt->streams[si];
    if (st->disposition & AV_DISPOSITION_ATTACHED_PIC) {
        err = "only cover art, no video";
        return false;
    }
    for (unsigned i = 0; i < c.fmt->nb_streams; ++i)
        if (static_cast<int>(i) != si) c.fmt->streams[i]->discard = AVDISCARD_ALL;

    if (c.fmt->duration != AV_NOPTS_VALUE && c.fmt->duration > 0) meta.duration = c.fmt->duration / double(AV_TIME_BASE);
    else if (st->duration != AV_NOPTS_VALUE && st->duration > 0) meta.duration = st->duration * av_q2d(st->time_base);
    if (meta.duration > 0.0 && meta.duration < opts.minLengthSec) {
        meta.tooShort = true;
        err = "shorter than " + std::to_string(static_cast<int>(opts.minLengthSec)) + " s";
        return false;
    }

    c.dec = avcodec_alloc_context3(codec);
    if (!c.dec || avcodec_parameters_to_context(c.dec, st->codecpar) < 0) {
        err = "decoder setup failed";
        return false;
    }
    c.dec->thread_count = 1;
    c.dec->pkt_timebase = st->time_base;
    if (opts.hwAccel) tryAttachHwAccel(c, codec);
    if ((r = avcodec_open2(c.dec, codec, nullptr)) < 0) {
        // If hwaccel open failed, retry pure CPU decode.
        if (c.hwDev) {
            av_buffer_unref(&c.dec->hw_device_ctx);
            av_buffer_unref(&c.hwDev);
            r = avcodec_open2(c.dec, codec, nullptr);
        }
        if (r < 0) {
            err = "cannot open decoder (" + avErr(r) + ")";
            return false;
        }
    }
    c.pkt = av_packet_alloc();
    c.frame = av_frame_alloc();
    if (!c.pkt || !c.frame) {
        err = "out of memory";
        return false;
    }
    return true;
}

DecodedImage cropAndFlip(const std::vector<uint8_t>& px, int w, int cx0, int cy0, int cx1, int cy1) {
    DecodedImage img;
    img.width = cx1 - cx0;
    img.height = cy1 - cy0;
    img.rgba.resize(static_cast<size_t>(img.width) * img.height * 4);
    const size_t rowBytes = static_cast<size_t>(img.width) * 4;
    for (int y = 0; y < img.height; ++y)
        std::memcpy(&img.rgba[static_cast<size_t>(img.height - 1 - y) * rowBytes],
                    &px[(static_cast<size_t>(cy0 + y) * w + cx0) * 4], rowBytes);
    computeAccentColor(img);
    return img;
}

}  // namespace

bool grabRandomFrames(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                      int count, std::vector<DecodedImage>& out, std::vector<double>& times, VideoMeta& meta,
                      std::string& err) {
    meta = VideoMeta{};
    out.clear();
    times.clear();
    Ctx c;
    int si = -1;
    if (!openVideo(c, path, opts, si, meta, err)) return false;
    AVStream* st = c.fmt->streams[si];
    if (opts.keyframeOnly) c.dec->skip_frame = AVDISCARD_NONKEY;

    double w0 = 0.0, w1 = 0.0;
    videoTimeWindow(meta.duration, opts, w0, w1);
    const int rotation = displayRotation(st);
    const int maxTries = opts.rejectBlack ? 4 : 1;
    count = std::max(1, count);
    for (int k = 0; k < count; ++k) {
        const double t0 = w0 + (w1 - w0) * k / count, t1 = w0 + (w1 - w0) * (k + 1) / count;
        std::vector<uint8_t> px;
        int w = 0, h = 0, cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
        double time = -1.0;
        bool have = false;
        for (int attempt = 0; attempt < maxTries; ++attempt) {
            c.deadline.until = Clock::now() + kTimeout;
            const double t = t1 > t0 ? std::uniform_real_distribution<double>(t0, t1)(rng) : t0;
            seekTo(c, si, t, meta.duration, rng);
            std::string decErr;
            if (!decodeOne(c, si, decErr)) {
                if (c.dec->skip_frame == AVDISCARD_NONKEY) {
                    // Stream lacks keyframe flags: retry with full frame decode.
                    c.dec->skip_frame = AVDISCARD_DEFAULT;
                    seekTo(c, si, t, meta.duration, rng);
                    if (!decodeOne(c, si, decErr)) {
                        if (have) break;
                        err = decErr;
                        continue;
                    }
                } else {
                    if (have) break;
                    err = decErr;
                    continue;
                }
            }
            if (!frameToRgba(c, st, maxEdge, rotation, opts.hdrToneMap, px, w, h, err)) return !out.empty();
            ++meta.tries;
            const int64_t pts = c.frame->best_effort_timestamp;
            time = pts == AV_NOPTS_VALUE
                       ? t
                       : (pts - (st->start_time != AV_NOPTS_VALUE ? st->start_time : 0)) * av_q2d(st->time_base);
            cx0 = 0, cy0 = 0, cx1 = w, cy1 = h;
            if (opts.cropLetterbox) findLetterbox(px.data(), w, h, cx0, cy0, cx1, cy1);
            have = true;
            if (!opts.rejectBlack) break;
            if (!isMostlyBlackRect(px.data(), w, cx0, cy0, cx1, cy1)) break;
        }
        if (!have) {
            if (out.empty()) continue;
            break;
        }
        out.push_back(cropAndFlip(px, w, cx0, cy0, cx1, cy1));
        times.push_back(time);
    }
    if (out.empty()) {
        if (err.empty()) err = "no frame decoded";
        return false;
    }
    meta.time = times.front();
    err.clear();
    return true;
}

bool grabRandomFrame(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                     DecodedImage& out, VideoMeta& meta, std::string& err) {
    std::vector<DecodedImage> frames;
    std::vector<double> times;
    if (!grabRandomFrames(path, opts, rng, maxEdge, 1, frames, times, meta, err)) return false;
    out = std::move(frames.front());
    return true;
}

bool grabVideoClip(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                   int maxFrames, float targetFps, std::vector<DecodedImage>& out, double& startTime,
                   std::string& err) {
    out.clear();
    startTime = 0.0;
    VideoMeta meta;
    Ctx c;
    int si = -1;
    if (!openVideo(c, path, opts, si, meta, err)) return false;
    AVStream* st = c.fmt->streams[si];

    double w0 = 0.0, w1 = 0.0;
    videoTimeWindow(meta.duration, opts, w0, w1);
    const double t = w1 > w0 ? std::uniform_real_distribution<double>(w0, std::max(w0, w1 - 4.0))(rng) : w0;
    seekTo(c, si, t, meta.duration, rng);
    const int rotation = displayRotation(st);

    const double stepSec = 1.0 / std::max(1.0f, targetFps);
    double lastPts = -1e9;
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
    bool haveCrop = false;
    for (int guard = 0; guard < maxFrames * 6 && static_cast<int>(out.size()) < maxFrames; ++guard) {
        c.deadline.until = Clock::now() + kTimeout;
        std::string decErr;
        if (!decodeOne(c, si, decErr)) break;
        const int64_t pts = c.frame->best_effort_timestamp;
        const double curSec =
            pts == AV_NOPTS_VALUE
                ? (lastPts < -1e8 ? t : lastPts + stepSec)
                : (pts - (st->start_time != AV_NOPTS_VALUE ? st->start_time : 0)) * av_q2d(st->time_base);
        if (lastPts > -1e8 && curSec - lastPts < stepSec * 0.85) continue;
        std::vector<uint8_t> px;
        int w = 0, h = 0;
        if (!frameToRgba(c, st, maxEdge, rotation, opts.hdrToneMap, px, w, h, err)) break;
        if (!haveCrop) {
            cx0 = 0;
            cy0 = 0;
            cx1 = w;
            cy1 = h;
            if (opts.cropLetterbox) findLetterbox(px.data(), w, h, cx0, cy0, cx1, cy1);
            if (opts.rejectBlack && isMostlyBlackRect(px.data(), w, cx0, cy0, cx1, cy1)) {
                err = "dark clip";
                return false;
            }
            haveCrop = true;
            startTime = curSec;
        }
        lastPts = curSec;
        out.push_back(cropAndFlip(px, w, cx0, cy0, cx1, cy1));
    }
    if (out.size() < 4) {
        out.clear();
        if (err.empty()) err = "clip too short";
        return false;
    }
    err.clear();
    return true;
}

}  // namespace it
