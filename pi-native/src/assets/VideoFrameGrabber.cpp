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
#include <libswscale/swscale.h>
}

namespace it {

namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kTimeout = std::chrono::seconds(15);  // a stalled network read gives up after this
constexpr int kMaxPackets = 3000;                    // per decoded frame (long GOPs, interleaved audio)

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
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
    SwsContext* sws = nullptr;
    Deadline deadline;
    ~Ctx() {
        sws_freeContext(sws);
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
    }
};

// Decodes the next displayable frame of stream `si` into c.frame.
bool decodeOne(Ctx& c, int si, std::string& err) {
    av_frame_unref(c.frame);
    for (int n = 0; n < kMaxPackets; ++n) {
        int r = av_read_frame(c.fmt, c.pkt);
        if (r < 0) {  // end of file (or read error): drain what the decoder still holds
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
            if (r == AVERROR_INVALIDDATA) continue;  // damaged packet: try the next one
            err = "decode error (" + avErr(r) + ")";
            return false;
        }
        r = avcodec_receive_frame(c.dec, c.frame);
        if (r == 0) {
            if (c.frame->flags & AV_FRAME_FLAG_CORRUPT) {  // e.g. references missing after the seek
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
    if (r < 0 && c.fmt->pb) {  // unknown length or no index: jump to a byte position instead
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
        default: return f->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;  // untagged: guess by size
    }
}

// Rotates a top-row-first RGBA image clockwise by 90, 180 or 270 degrees.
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

// Clockwise rotation needed to show the video upright (phone videos carry a display matrix).
int displayRotation(const AVStream* st) {
    const AVPacketSideData* sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                         st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (!sd || sd->size < 9 * 4) return 0;
    const double ccw = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
    if (std::isnan(ccw)) return 0;
    int cw = static_cast<int>(std::lround(-ccw / 90.0)) * 90;
    return ((cw % 360) + 360) % 360;
}

// Converts c.frame to an upright, display-aspect, top-row-first RGBA image within maxEdge.
bool frameToRgba(Ctx& c, const AVStream* st, int maxEdge, int rotation, std::vector<uint8_t>& px, int& w, int& h,
                 std::string& err) {
    const AVFrame* f = c.frame;
    AVRational sar = f->sample_aspect_ratio.num > 0 ? f->sample_aspect_ratio : st->sample_aspect_ratio;
    double dw = f->width, dh = f->height;
    if (sar.num > 0 && sar.den > 0) dw = dw * sar.num / sar.den;  // anamorphic (DVD etc.)
    if (maxEdge > 0 && std::max(dw, dh) > maxEdge) {
        const double s = maxEdge / std::max(dw, dh);
        dw *= s;
        dh *= s;
    }
    w = std::max(2, static_cast<int>(std::lround(dw)));
    h = std::max(2, static_cast<int>(std::lround(dh)));
    c.sws = sws_getCachedContext(c.sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h,
                                 AV_PIX_FMT_RGBA, SWS_AREA, nullptr, nullptr, nullptr);
    if (!c.sws) {
        err = "unsupported pixel format";
        return false;
    }
    const int srcRange = f->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
    sws_setColorspaceDetails(c.sws, sws_getCoefficients(swsColorspace(f)), srcRange,
                             sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    px.assign(static_cast<size_t>(w) * h * 4, 0);
    uint8_t* dst[4] = {px.data(), nullptr, nullptr, nullptr};
    int dstStride[4] = {w * 4, 0, 0, 0};
    sws_scale(c.sws, f->data, f->linesize, 0, f->height, dst, dstStride);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;  // video is opaque
    rotateRgba(px, w, h, rotation);
    return true;
}

}  // namespace

bool grabRandomFrames(const std::string& path, const VideoGrabOptions& opts, std::mt19937& rng, int maxEdge,
                      int count, std::vector<DecodedImage>& out, std::vector<double>& times, VideoMeta& meta,
                      std::string& err) {
    // Decoding from a random seek point makes the H.264 decoder complain about missing references
    // ("mmco: unref short failure") although the frame is fine; keep ffmpeg's log to real errors.
    static const bool quiet = (av_log_set_level(AV_LOG_FATAL), true);
    (void)quiet;
    meta = VideoMeta{};
    out.clear();
    times.clear();
    Ctx c;
    c.deadline.until = Clock::now() + kTimeout;
    c.fmt = avformat_alloc_context();
    if (!c.fmt) {
        err = "out of memory";
        return false;
    }
    c.fmt->interrupt_callback = {interruptCb, &c.deadline};
    c.fmt->probesize = 2 * 1024 * 1024;  // headers only: these files are opened for a few frames
    c.fmt->max_analyze_duration = AV_TIME_BASE;
    int r = avformat_open_input(&c.fmt, path.c_str(), nullptr, nullptr);  // UTF-8 path (ffmpeg widens it on Windows)
    if (r < 0) {
        err = "cannot open (" + avErr(r) + ")";
        return false;
    }
    const AVCodec* codec = nullptr;
    int si = av_find_best_stream(c.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    // Stream info is only needed when the container header doesn't describe the video (AVI, TS).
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
    for (unsigned i = 0; i < c.fmt->nb_streams; ++i)  // let the demuxer skip audio/subtitle packets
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
    c.dec->thread_count = 1;  // parallelism comes from the loader's worker threads
    c.dec->pkt_timebase = st->time_base;
    if ((r = avcodec_open2(c.dec, codec, nullptr)) < 0) {
        err = "cannot open decoder (" + avErr(r) + ")";
        return false;
    }
    c.pkt = av_packet_alloc();
    c.frame = av_frame_alloc();
    if (!c.pkt || !c.frame) {
        err = "out of memory";
        return false;
    }

    double w0 = 0.0, w1 = 0.0;
    videoTimeWindow(meta.duration, opts, w0, w1);
    const int rotation = displayRotation(st);
    const int maxTries = opts.rejectBlack ? 4 : 1;
    count = std::max(1, count);
    // The window is split into `count` equal parts with one frame from a random time in each, so the
    // frames of one file come from different scenes; in order, so the file is read front to back.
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
                if (have) break;  // keep the earlier (dark) frame
                err = decErr;
                continue;
            }
            if (!frameToRgba(c, st, maxEdge, rotation, px, w, h, err)) return !out.empty();
            ++meta.tries;
            const int64_t pts = c.frame->best_effort_timestamp;
            time = pts == AV_NOPTS_VALUE
                       ? t
                       : (pts - (st->start_time != AV_NOPTS_VALUE ? st->start_time : 0)) * av_q2d(st->time_base);
            cx0 = 0, cy0 = 0, cx1 = w, cy1 = h;
            if (opts.cropLetterbox) findLetterbox(px.data(), w, h, cx0, cy0, cx1, cy1);
            have = true;
            if (!opts.rejectBlack) break;
            // Judge the picture without its bars, so letterboxed films aren't mistaken for dark frames.
            std::vector<uint8_t> inner(static_cast<size_t>(cx1 - cx0) * (cy1 - cy0) * 4);
            for (int y = cy0; y < cy1; ++y)
                std::memcpy(&inner[static_cast<size_t>(y - cy0) * (cx1 - cx0) * 4],
                            &px[(static_cast<size_t>(y) * w + cx0) * 4], static_cast<size_t>(cx1 - cx0) * 4);
            if (!isMostlyBlack(inner.data(), cx1 - cx0, cy1 - cy0)) break;
        }
        if (!have) {
            if (out.empty()) continue;  // the first frames failed: still try the other parts
            break;
        }
        // Crop and flip to bottom-row-first (GL / three.js flipY), like decodeImage().
        DecodedImage img;
        img.width = cx1 - cx0;
        img.height = cy1 - cy0;
        img.rgba.resize(static_cast<size_t>(img.width) * img.height * 4);
        const size_t rowBytes = static_cast<size_t>(img.width) * 4;
        for (int y = 0; y < img.height; ++y)
            std::memcpy(&img.rgba[static_cast<size_t>(img.height - 1 - y) * rowBytes],
                        &px[(static_cast<size_t>(cy0 + y) * w + cx0) * 4], rowBytes);
        out.push_back(std::move(img));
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

}  // namespace it
