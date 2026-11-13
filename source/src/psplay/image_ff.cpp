#include <algorithm>
// PS Play Native GL v7.28 - decodifica immagini con FFmpeg (JPEG progressivi, WebP)
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "psplay/plog.hpp"
#include <pthread.h>
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/time.h>   // b98: av_gettime_relative (the network thumbnails' deadline)
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libavutil/pixdesc.h>
#include <libavutil/error.h>
}

namespace psplay
{
// v7.81: una sola decodifica FFmpeg alla volta. FFmpeg qui non e' thread-safe per
// decodifiche concorrenti; 4 cover_worker in parallelo corrompevano la memoria (crash
// SIGSEGV rip=0x0 / SIGILL). La guardia si rilascia da sola a ogni return.
struct FfLock {
    FfLock() { static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; mx = &m; ::pthread_mutex_lock(mx); }
    ~FfLock() { ::pthread_mutex_unlock(mx); }
    pthread_mutex_t *mx;
};

// v8.33: width/height of a JPEG from its SOF marker (0 when not found)
static void jpeg_dims(const std::vector<std::uint8_t> &d, std::size_t n, int &w, int &h)
{
    w = h = 0;
    std::size_t i = 2;
    while (i + 9 < n)
    {
        if (d[i] != 0xff) { ++i; continue; }
        const int m = d[i + 1];
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) { i += 2; continue; }
        const int len = (d[i + 2] << 8) | d[i + 3];
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc)
        {
            h = (d[i + 5] << 8) | d[i + 6];
            w = (d[i + 7] << 8) | d[i + 8];
            return;
        }
        if (len < 2) return;
        i += 2 + static_cast<std::size_t>(len);
    }
}
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);
bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{
    return image_decode_ffmpeg_max(path, rgba, w, h, 0);
}
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side)
{
    FfLock ff_lock; // v7.81: serializza tutte le decodifiche FFmpeg
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 16 || sz > (24L << 20))
    {
        std::fclose(f);
        return false;
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz) + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    const std::size_t rd = std::fread(data.data(), 1, static_cast<std::size_t>(sz), f);
    std::fclose(f);
    if (rd != static_cast<std::size_t>(sz))
        return false;
    AVCodecID id = AV_CODEC_ID_NONE;
    if (data[0] == 0xff && data[1] == 0xd8)
        id = AV_CODEC_ID_MJPEG;
    else if (data[0] == 0x89 && data[1] == 'P')
        id = AV_CODEC_ID_PNG;
    else if (sz > 12 && !std::memcmp(data.data(), "RIFF", 4) && !std::memcmp(data.data() + 8, "WEBP", 4))
        id = AV_CODEC_ID_WEBP;
    if (id == AV_CODEC_ID_NONE)
        return false;
    const AVCodec *codec = avcodec_find_decoder(id);
    if (!codec)
        return false;
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    bool ok = false;
    if (ctx && pkt && frm)
    {
        ctx->thread_count = 1;
        if (id == AV_CODEC_ID_MJPEG) // v8.33: decode already reduced (memory: 24 MP = 96 MB at full size)
        {
            int jw = 0, jh = 0;
            jpeg_dims(data, static_cast<std::size_t>(sz), jw, jh);
            const int big = std::max(jw, jh);
            int lr = 0;
            if (big > 0)
            {
                while (lr < 3 && max_side > 0 && (big >> (lr + 1)) >= max_side) ++lr;
                while (lr < 3 && static_cast<long long>(jw >> lr) * (jh >> lr) * 4 > (64LL << 20)) ++lr;
                if (static_cast<long long>(jw >> lr) * (jh >> lr) * 4 > (64LL << 20))
                {
                    av_frame_free(&frm); av_packet_free(&pkt); avcodec_free_context(&ctx);
                    return false; // still too big even at 1/8
                }
            }
            ctx->lowres = lr;
        }
        if (avcodec_open2(ctx, codec, nullptr) == 0)
        {
            pkt->data = data.data();
            pkt->size = static_cast<int>(sz);
            if (avcodec_send_packet(ctx, pkt) == 0)
            {
                avcodec_send_packet(ctx, nullptr); // svuota (WebP animati: primo fotogramma)
                if (avcodec_receive_frame(ctx, frm) == 0 && frm->width > 0 && frm->height > 0 &&
                    frm->width <= 8192 && frm->height <= 8192)
                {
                    // v8.95: scale while converting (max_side, or 2048 for results over 16 MB) and write straight into
                    // the result - one full-size copy fewer, and PNGs are finally reduced too (4K game art ran out of memory)
                    const int sw0 = frm->width, sh0 = frm->height;
                    int cap_side = max_side > 0 ? max_side : 0;
                    if (cap_side == 0 && static_cast<long long>(sw0) * sh0 * 4 > (16LL << 20)) cap_side = 2048;
                    int dw = sw0, dh = sh0;
                    if (cap_side > 0 && std::max(sw0, sh0) > cap_side)
                    {
                        if (sw0 >= sh0) { dw = cap_side; dh = std::max(1, static_cast<int>(static_cast<long long>(sh0) * cap_side / sw0)); }
                        else { dh = cap_side; dw = std::max(1, static_cast<int>(static_cast<long long>(sw0) * cap_side / sh0)); }
                    }
                    SwsContext *sws = sws_getContext(sw0, sh0, static_cast<AVPixelFormat>(frm->format),
                                                     dw, dh, AV_PIX_FMT_RGBA, (dw != sw0 ? SWS_AREA : SWS_BILINEAR),
                                                     nullptr, nullptr, nullptr);
                    if (sws)
                    {
                        w = dw;
                        h = dh;
                        // v8.04: rows rounded to 64 with a margin (swscale SIMD writes past the row ends)
                        const int ls = ((w * 4) + 63) & ~63;
                        const std::size_t cap = static_cast<std::size_t>(ls) * static_cast<std::size_t>(h + 2) + 256 + 64;
                        rgba.resize(cap);
                        std::uint8_t *base = rgba.data();
                        const std::size_t off = (64 - (reinterpret_cast<std::uintptr_t>(base) & 63)) & 63; // aligned like av_malloc
                        std::uint8_t *dst[4] = {base + off, nullptr, nullptr, nullptr};
                        int dst_ls[4] = {ls, 0, 0, 0};
                        ok = sws_scale(sws, frm->data, frm->linesize, 0, sh0, dst, dst_ls) == h;
                        if (ok)
                        {
                            for (int y = 0; y < h; ++y) // pack the rows in place (the destination is never after the source)
                                std::memmove(base + static_cast<std::size_t>(y) * w * 4u, base + off + static_cast<std::size_t>(y) * ls, static_cast<std::size_t>(w) * 4u);
                            rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
                        }
                        else
                            rgba.clear();
                        sws_freeContext(sws);
                    }
                }
            }
        }
    }
    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    if (!ok)
        PPL_D("covers", "FFmpeg non decodifica %s", path.c_str());
    return ok;
}
} // namespace psplay

namespace psplay
{
// v8.36: one frame of a video (about 10% in), scaled to fit max_side, as RGBA
// v9.33: drain the decoder when reading stops, retry from the start if the 10% attempt gives no frame, and log the
// step that fails (tag "gallery") - webm captures of the PS5 had no thumbnail and the log said only "failed"
static void vthumb_log(const std::string &path, const char *step, int rc)
{
    static int lines = 0; // at most 60 lines per session (a folder of broken files must not flood the log)
    if (lines >= 60) return;
    ++lines;
    char eb[128] = "";
    if (rc < 0) av_strerror(rc, eb, sizeof(eb));
    PPL_W("gallery", "video thumbnail: %s failed (rc=%d %s): %s", step, rc, eb, path.c_str());
}
// Reads up to max_pk packets from the current position and returns true with a decoded frame in frm. When reading
// stops (end of file or limit) the decoder is drained: it may still hold frames (VP9 / H.264 with delay).
static bool vthumb_grab(AVFormatContext *fc, AVCodecContext *ctx, AVPacket *pkt, AVFrame *frm, int si, int max_pk,
                        int &last_rc)
{
    last_rc = 0;
    for (int n = 0; n < max_pk; ++n)
    {
        const int rr = av_read_frame(fc, pkt);
        if (rr < 0) { last_rc = rr; break; }
        if (pkt->stream_index != si) { av_packet_unref(pkt); continue; }
        const int sr = avcodec_send_packet(ctx, pkt);
        av_packet_unref(pkt);
        if (sr < 0 && sr != AVERROR(EAGAIN)) last_rc = sr; // a broken packet: keep going, the next keyframe may decode
        const int fr = avcodec_receive_frame(ctx, frm);
        if (fr == 0) return true;
        if (fr != AVERROR(EAGAIN)) last_rc = fr;
    }
    // drain (end of input for the decoder)
    const int dr = avcodec_send_packet(ctx, nullptr);
    if (dr < 0 && dr != AVERROR_EOF) last_rc = dr;
    while (true)
    {
        const int fr = avcodec_receive_frame(ctx, frm);
        if (fr == 0) return true;
        if (fr != AVERROR_EOF && fr != AVERROR(EAGAIN)) last_rc = fr;
        break;
    }
    return false;
}
// b98: a network video (Recents: streams, IPTV, DLNA) must never hold this thread - or the FFmpeg lock - for long
struct VtDeadline { std::int64_t until_us; };
static int vt_interrupt(void *p) { return av_gettime_relative() > static_cast<VtDeadline *>(p)->until_us ? 1 : 0; }
bool video_thumb_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side)
{
    FfLock ff_lock;
    const bool net = path.rfind("http", 0) == 0 || path.rfind("rtsp", 0) == 0 || path.rfind("rtmp", 0) == 0;
    VtDeadline dl{av_gettime_relative() + 15 * 1000000LL};   // b98: 15 s in all, then FFmpeg gives up
    AVFormatContext *fc = nullptr;
    AVDictionary *opts = nullptr;
    if (net)
    {
        fc = avformat_alloc_context();
        if (!fc) return false;
        fc->interrupt_callback.callback = vt_interrupt;
        fc->interrupt_callback.opaque = &dl;
        av_dict_set(&opts, "rw_timeout", "8000000", 0);
        av_dict_set(&opts, "timeout", "8000000", 0);
        av_dict_set(&opts, "user_agent", "Mozilla/5.0 (PlayStation; PlayStation 5) PS Play", 0);
    }
    int rc = avformat_open_input(&fc, path.c_str(), nullptr, net ? &opts : nullptr);
    av_dict_free(&opts);
    if (rc < 0) { vthumb_log(path, "open", rc); return false; }
    bool ok = false;
    AVCodecContext *ctx = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    do
    {
        if (!pkt || !frm) { vthumb_log(path, "alloc", 0); break; }
        if ((rc = avformat_find_stream_info(fc, nullptr)) < 0) { vthumb_log(path, "stream info", rc); break; }
        const int si = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (si < 0) { vthumb_log(path, "video stream", si); break; }
        const AVCodec *codec = avcodec_find_decoder(fc->streams[si]->codecpar->codec_id);
        if (!codec) { vthumb_log(path, (std::string("decoder for ") + avcodec_get_name(fc->streams[si]->codecpar->codec_id)).c_str(), AVERROR_DECODER_NOT_FOUND); break; }
        ctx = avcodec_alloc_context3(codec);
        if (!ctx) { vthumb_log(path, "decoder alloc", 0); break; }
        if ((rc = avcodec_parameters_to_context(ctx, fc->streams[si]->codecpar)) < 0) { vthumb_log(path, "decoder params", rc); break; }
        ctx->thread_count = 1;
        if ((rc = avcodec_open2(ctx, codec, nullptr)) < 0) { vthumb_log(path, "decoder open", rc); break; }
        bool got = false, seeked = false;
        int grc = 0;
        if (fc->streams[si]->disposition & AV_DISPOSITION_ATTACHED_PIC)
        {   // b98: an audio file's embedded cover: the picture itself (the seek to 10% would skip it)
            if (avcodec_send_packet(ctx, &fc->streams[si]->attached_pic) >= 0 && avcodec_receive_frame(ctx, frm) >= 0) got = true;
            else { avcodec_send_packet(ctx, nullptr); got = avcodec_receive_frame(ctx, frm) >= 0; }
            if (!got) { vthumb_log(path, "embedded cover", 0); break; }
        }
        else if (fc->duration > 0)
        {
            rc = av_seek_frame(fc, -1, fc->duration / 10, AVSEEK_FLAG_BACKWARD);
            if (rc < 0) vthumb_log(path, "seek to 10%", rc); // not fatal: reading goes on from the start
            else seeked = true;
        }
        if (!got) got = vthumb_grab(fc, ctx, pkt, frm, si, 400, grc);
        if (!got && seeked && !net) // v9.33: second attempt from the start (b98: not over the network: the deadline)
        {
            vthumb_log(path, "frame after the seek to 10% (retrying from the start)", grc);
            avcodec_flush_buffers(ctx); // the drain left the decoder at end of input
            const std::int64_t t0 = fc->start_time != AV_NOPTS_VALUE ? fc->start_time : 0;
            rc = av_seek_frame(fc, -1, t0, AVSEEK_FLAG_BACKWARD);
            if (rc < 0) // the container refused: open the file again
            {
                vthumb_log(path, "seek to the start (opening the file again)", rc);
                avformat_close_input(&fc);
                if ((rc = avformat_open_input(&fc, path.c_str(), nullptr, nullptr)) < 0) { vthumb_log(path, "open again", rc); break; }
                if ((rc = avformat_find_stream_info(fc, nullptr)) < 0) { vthumb_log(path, "stream info again", rc); break; }
                if (si >= static_cast<int>(fc->nb_streams)) { vthumb_log(path, "video stream again", 0); break; }
            }
            got = vthumb_grab(fc, ctx, pkt, frm, si, 400, grc);
        }
        if (!got) { vthumb_log(path, "decoded frame", grc); break; }
        if (frm->width <= 0 || frm->height <= 0) { vthumb_log(path, "frame size", 0); break; }
        const int big = std::max(frm->width, frm->height);
        const double k = max_side > 0 && big > max_side ? static_cast<double>(max_side) / big : 1.0;
        const int ow = std::max(1, static_cast<int>(frm->width * k)), oh = std::max(1, static_cast<int>(frm->height * k));
        SwsContext *sws = sws_getContext(frm->width, frm->height, static_cast<AVPixelFormat>(frm->format), ow, oh,
                                         AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws)
        {
            const char *pf = av_get_pix_fmt_name(static_cast<AVPixelFormat>(frm->format));
            vthumb_log(path, (std::string("scaler from ") + (pf ? pf : "?")).c_str(), 0);
            break;
        }
        // aligned rows with margin: sws_scale may write past the last pixel with SIMD (v8.04)
        const int stride = (ow * 4 + 63) & ~63;
        std::vector<std::uint8_t> tmp(static_cast<std::size_t>(stride) * (oh + 2) + 64);
        std::uint8_t *dst[4] = {tmp.data(), nullptr, nullptr, nullptr};
        int dls[4] = {stride, 0, 0, 0};
        const int sh = sws_scale(sws, frm->data, frm->linesize, 0, frm->height, dst, dls);
        sws_freeContext(sws);
        if (sh <= 0) { vthumb_log(path, "scale", sh); break; }
        rgba.resize(static_cast<std::size_t>(ow) * oh * 4);
        for (int y = 0; y < oh; ++y)
            std::memcpy(rgba.data() + static_cast<std::size_t>(y) * ow * 4, tmp.data() + static_cast<std::size_t>(y) * stride,
                        static_cast<std::size_t>(ow) * 4);
        for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        w = ow;
        h = oh;
        ok = true;
    } while (false);
    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fc);
    return ok;
}
} // namespace psplay
