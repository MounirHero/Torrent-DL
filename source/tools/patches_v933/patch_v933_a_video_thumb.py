# v9.33 (a): Gallery video thumbnails (webm share captures of the PS5 had none).
# video_thumb_ffmpeg read up to 400 packets after the seek to 10% and asked for one frame per packet, but never
# drained the decoder: decoders with a delay (VP9/VP8 in webm, H.264 with B-frames) keep their frames until the
# end of input, so a short clip or a seek that lands near the end gave "no frame". Now:
#  - every attempt drains the decoder (send_packet(nullptr) + receive) when reading stops;
#  - if the attempt from 10% gives no frame, the decoder is flushed and it tries again from the start
#    (seek to the start; if the container refuses the seek, the file is opened again);
#  - each failing step (open, stream info, video stream, decoder, open decoder, seek, no frame, scale) is written to
#    the log with tag "gallery" and FFmpeg's error text (at most 60 lines per session).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
REL = 'src/psplay/image_ff.cpp'
s = load(REL)
start = s.index('// v8.36: one frame of a video (about 10% in), scaled to fit max_side, as RGBA')
end = s.index('} // namespace psplay', start)
assert s.count('bool video_thumb_ffmpeg(') == 1
NEW = r'''// v8.36: one frame of a video (about 10% in), scaled to fit max_side, as RGBA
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
bool video_thumb_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side)
{
    FfLock ff_lock;
    AVFormatContext *fc = nullptr;
    int rc = avformat_open_input(&fc, path.c_str(), nullptr, nullptr);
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
        if (fc->duration > 0)
        {
            rc = av_seek_frame(fc, -1, fc->duration / 10, AVSEEK_FLAG_BACKWARD);
            if (rc < 0) vthumb_log(path, "seek to 10%", rc); // not fatal: reading goes on from the start
            else seeked = true;
        }
        got = vthumb_grab(fc, ctx, pkt, frm, si, 400, grc);
        if (!got && seeked) // v9.33: second attempt from the start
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
'''
s = s[:start] + NEW + s[end:]
if '#include <libavutil/pixdesc.h>' not in s:
    a = '#include <libswscale/swscale.h>\n'
    assert s.count(a) == 1
    s = s.replace(a, a + '#include <libavutil/pixdesc.h>\n#include <libavutil/error.h>\n')
save(REL, s)
print('patch_v933_a_video_thumb: ok')
