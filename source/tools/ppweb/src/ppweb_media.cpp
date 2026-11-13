// ppweb_media.cpp (b51) - <video> / <audio> played in the page: libavformat + libavcodec (the app's FFmpeg),
// progressive files (streamed with libcurl) and Media Source Extensions (the page appends fMP4 / WebM segments to
// SourceBuffers). One decode thread per source; video frames -> RGBA for the element's box (handed to the page by the
// engine thread: ppmedia_pump), audio -> 48 kHz stereo float in a ring the app's mixer drains (ppmedia_audio_take);
// the clock is the audio actually played (or the wall clock without audio).
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>
#include <libavutil/channel_layout.h>
}
#include <curl/curl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C" void ppweb_video_publish(int id, const unsigned char *rgba, int w, int h);   // container: the <video>'s picture

namespace {
double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
// ---- a growing byte stream (a download, or what a SourceBuffer got)
struct Bytes {
    std::mutex mx; std::condition_variable cv;
    std::vector<uint8_t> data; size_t pos = 0; bool ended = false; std::atomic<bool> abort{false};
};
int b_read(void *o, uint8_t *buf, int n) {
    Bytes *b = static_cast<Bytes *>(o);
    std::unique_lock<std::mutex> lk(b->mx);
    b->cv.wait_for(lk, std::chrono::seconds(30), [&] { return b->pos < b->data.size() || b->ended || b->abort.load(); });
    if (b->abort) return AVERROR_EXIT;
    if (b->pos >= b->data.size()) return AVERROR_EOF;
    const size_t k = std::min((size_t)n, b->data.size() - b->pos);
    std::memcpy(buf, b->data.data() + b->pos, k); b->pos += k;
    return (int)k;
}
int64_t b_seek(void *o, int64_t off, int whence) {
    Bytes *b = static_cast<Bytes *>(o);
    std::unique_lock<std::mutex> lk(b->mx);
    if (whence & AVSEEK_SIZE) return b->ended ? (int64_t)b->data.size() : -1;
    whence &= ~AVSEEK_FORCE;
    int64_t np = whence == SEEK_SET ? off : whence == SEEK_CUR ? (int64_t)b->pos + off : whence == SEEK_END && b->ended ? (int64_t)b->data.size() + off : -1;
    if (np < 0) return -1;
    if (np > (int64_t)b->data.size()) {   // ahead of what arrived: wait a little for it
        b->cv.wait_for(lk, std::chrono::seconds(10), [&] { return (int64_t)b->data.size() >= np || b->ended || b->abort.load(); });
        if (np > (int64_t)b->data.size()) return -1;
    }
    b->pos = (size_t)np;
    return np;
}
// ---- the audio ring the mixer drains (one page plays at a time)
std::mutex g_amx;
std::vector<float> g_ring(48000 * 2);   // 0.5 s stereo at 48 kHz
size_t g_rh = 0, g_rt = 0, g_rn = 0;    // head (write), tail (read), frames held
std::atomic<long long> g_played{0};     // frames the mixer took (the audio clock)
std::atomic<int> g_audio_owner{0};
size_t ring_free() { std::lock_guard<std::mutex> lk(g_amx); return g_ring.size() / 2 - g_rn; }
void ring_write(const float *st, size_t frames) {
    std::lock_guard<std::mutex> lk(g_amx);
    const size_t cap = g_ring.size() / 2;
    for (size_t i = 0; i < frames && g_rn < cap; i++) { g_ring[g_rh * 2] = st[i * 2]; g_ring[g_rh * 2 + 1] = st[i * 2 + 1]; g_rh = (g_rh + 1) % cap; g_rn++; }
}
void ring_clear() { std::lock_guard<std::mutex> lk(g_amx); g_rh = g_rt = g_rn = 0; }

struct Player;
struct Coded { int64_t pts = 0, dts = 0, dur = 0; bool key = false; int cfg = 0; std::vector<uint8_t> data; };   // times in microseconds
struct Src {   // one byte stream and its decoding: a progressive file, or one SourceBuffer
    Bytes bytes; std::thread th; Player *pl = nullptr; int index = 0;
    std::atomic<double> buffered_end{0};
    // b52 - Media Source Extensions as browsers do it: every appended segment is demuxed at once (with the current
    // initialization segment) into coded frames kept by decode time; buffered = the time ranges present
    bool mse = false;
    std::mutex smx;
    std::vector<uint8_t> init;                     // the current initialization segment
    std::vector<AVCodecParameters *> cfgs;         // one per initialization segment
    std::map<int64_t, Coded> frames;               // by dts
    std::atomic<int> gen{0};                       // changes when frames are added / removed
};
struct Player {
    ~Player();   // b52: a player destroyed while open (exit, a lost reference) stops and joins its threads first
    int id = 0; std::string url;
    std::vector<std::unique_ptr<Src>> srcs;
    std::atomic<bool> playing{false}, quit{false}, ended{false}, has_audio{false}, has_video{false}, ready{false};
    std::atomic<double> seek_to{-1}, duration{0}, volume{1};
    std::atomic<bool> muted{false};
    std::atomic<int> vw{0}, vh{0};
    std::atomic<double> rate{1};   // b52: playbackRate (the clock scales; the audio is resampled to match)
    // the clock
    std::mutex cmx; double base_t = 0, wall0 = 0; long long played0 = 0; bool running = false;
    double clock() {
        std::lock_guard<std::mutex> lk(cmx);
        if (!running) return base_t;
        if (has_audio && !muted && g_audio_owner == id && owner_since_set) return base_t + (double)(g_played - played0) / 48000.0 * rate;
        return base_t + (now_s() - wall0) * rate;
    }
    void clock_set(double t, bool run) { std::lock_guard<std::mutex> lk(cmx); base_t = t; wall0 = now_s(); played0 = g_played; running = run; owner_since_set = g_audio_owner == id; }
    bool owner_since_set = false;   // the audio clock counts only from a point where this player owned the ring
    // the newest frame
    std::mutex fmx; std::vector<uint8_t> frame; int fw = 0, fh = 0; bool fnew = false;
    std::thread dl;   // a progressive download
    std::string err;
    std::atomic<int> seek_gen{0};
};
std::mutex g_pmx;
std::map<int, std::shared_ptr<Player>> g_players;
int g_pseq = 0;

size_t dl_write(char *p, size_t s, size_t n, void *o) {
    Src *src = static_cast<Src *>(o);
    if (src->bytes.abort) return 0;
    std::lock_guard<std::mutex> lk(src->bytes.mx);
    src->bytes.data.insert(src->bytes.data.end(), (uint8_t *)p, (uint8_t *)p + s * n);
    src->bytes.cv.notify_all();
    return s * n;
}
void download(Player *pl, Src *src) {
    CURL *c = curl_easy_init();
    if (c) {
        curl_easy_setopt(c, CURLOPT_URL, pl->url.c_str());
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/2");
        if (access("/app0/assets/browser/res/ca-bundle.pem", R_OK) == 0) curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
        else curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, dl_write);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, src);
        const CURLcode r = curl_easy_perform(c);
        if (r != CURLE_OK && !src->bytes.abort) pl->err = curl_easy_strerror(r);
        curl_easy_cleanup(c);
    }
    std::lock_guard<std::mutex> lk(src->bytes.mx);
    src->bytes.ended = true;
    src->bytes.cv.notify_all();
}
// ---- decoding one source
void decode(Player *pl, Src *src) {
    const int iobuf = 64 * 1024;
    uint8_t *buf = (uint8_t *)av_malloc(iobuf);
    AVIOContext *io = avio_alloc_context(buf, iobuf, 0, &src->bytes, b_read, nullptr, b_seek);
    AVFormatContext *fmt = avformat_alloc_context();
    fmt->pb = io; fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    AVCodecContext *vd = nullptr, *ad = nullptr; int vi = -1, ai = -1;
    SwsContext *sws = nullptr; SwrContext *swr = nullptr;
    AVPacket *pkt = av_packet_alloc(); AVFrame *fr = av_frame_alloc();
    std::vector<uint8_t> rgba; std::vector<float> pcm;
    int sw_w = 0, sw_h = 0, sw_fmt = -1; double swr_rate = 1;
    if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) < 0) { pl->err = "unsupported media"; goto done; }
    fmt->probesize = 1 << 20;
    avformat_find_stream_info(fmt, nullptr);
    vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    for (int k = 0; k < 2; k++) {
        const int si = k ? ai : vi;
        if (si < 0) continue;
        const AVCodec *codec = avcodec_find_decoder(fmt->streams[si]->codecpar->codec_id);
        if (!codec) continue;
        AVCodecContext *d = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(d, fmt->streams[si]->codecpar);
        d->thread_count = k ? 1 : 2;
        if (avcodec_open2(d, codec, nullptr) < 0) { avcodec_free_context(&d); continue; }
        if (k) ad = d; else vd = d;
    }
    if (!vd && !ad) { pl->err = "no decoder"; goto done; }
    if (vd) { pl->has_video = true; pl->vw = vd->width; pl->vh = vd->height; }
    if (ad) pl->has_audio = true;
    if (fmt->duration > 0) pl->duration = std::max(pl->duration.load(), fmt->duration / (double)AV_TIME_BASE);
    pl->ready = true;
    {
        bool first = true; int my_gen = pl->seek_gen;
        double drop_until = -1;
        while (!pl->quit) {
            if (pl->seek_gen != my_gen) {   // a seek: back in the stream, decoders flushed
                my_gen = pl->seek_gen;
                const double t = pl->seek_to;
                av_seek_frame(fmt, -1, (int64_t)(t * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
                if (vd) avcodec_flush_buffers(vd); if (ad) avcodec_flush_buffers(ad);
                drop_until = t; first = true;
            }
            if (!pl->playing && !first) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
            const int r = av_read_frame(fmt, pkt);
            if (r == AVERROR_EOF || r == AVERROR_EXIT) {
                if (r == AVERROR_EXIT || pl->quit) break;
                // the end (MSE: until more is appended / the stream ends)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                bool fin; { std::lock_guard<std::mutex> lk(src->bytes.mx); fin = src->bytes.ended && src->bytes.pos >= src->bytes.data.size(); }
                if (fin) { if (pl->playing && pl->clock() >= pl->duration - 0.2) { pl->ended = true; pl->playing = false; } std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
                avio_feof(fmt->pb); fmt->pb->eof_reached = 0;
                continue;
            }
            if (r < 0) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
            AVCodecContext *d = pkt->stream_index == vi ? vd : pkt->stream_index == ai ? ad : nullptr;
            if (!d) { av_packet_unref(pkt); continue; }
            const AVRational tb = fmt->streams[pkt->stream_index]->time_base;
            if (pkt->pts != AV_NOPTS_VALUE) src->buffered_end = std::max(src->buffered_end.load(), (pkt->pts + pkt->duration) * av_q2d(tb));
            avcodec_send_packet(d, pkt);
            av_packet_unref(pkt);
            while (!pl->quit && avcodec_receive_frame(d, fr) == 0) {
                const double t = fr->best_effort_timestamp != AV_NOPTS_VALUE ? fr->best_effort_timestamp * av_q2d(tb) : 0;
                if (t > pl->duration) pl->duration = t;
                if (drop_until >= 0 && t < drop_until - 0.02) { av_frame_unref(fr); continue; }
                if (d == vd) {
                    const int w = std::min(fr->width, 1280), h = fr->height * w / std::max(1, fr->width);
                    if (!sws || sw_w != fr->width || sw_h != fr->height || sw_fmt != fr->format) {
                        sws_freeContext(sws);
                        sws = sws_getContext(fr->width, fr->height, (AVPixelFormat)fr->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                        sw_w = fr->width; sw_h = fr->height; sw_fmt = fr->format;
                    }
                    rgba.resize((size_t)w * h * 4);
                    uint8_t *dst[4] = {rgba.data(), nullptr, nullptr, nullptr}; int ls[4] = {w * 4, 0, 0, 0};
                    if (sws) sws_scale(sws, fr->data, fr->linesize, 0, fr->height, dst, ls);
                    // on time: wait for the clock (not when it is the first frame - the poster - or paused)
                    while (!first && pl->playing && !pl->quit && pl->seek_gen == my_gen && t > pl->clock() + 0.01) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    if (first || t >= pl->clock() - 0.25 || !pl->playing) {   // late frames are dropped
                        std::lock_guard<std::mutex> lk(pl->fmx);
                        pl->frame = rgba; pl->fw = w; pl->fh = h; pl->fnew = true;
                    }
                    first = false;
                    if (drop_until >= 0) { drop_until = -1; pl->clock_set(t, pl->playing); }
                } else if (d == ad && pl->playing) {
                    if (swr && swr_rate != pl->rate) swr_free(&swr);
                    if (!swr) {
                        swr_rate = pl->rate;
                        AVChannelLayout st = AV_CHANNEL_LAYOUT_STEREO;
                        swr_alloc_set_opts2(&swr, &st, AV_SAMPLE_FMT_FLT, 48000, &ad->ch_layout, ad->sample_fmt, (int)(ad->sample_rate * swr_rate), 0, nullptr);
                        if (swr) swr_init(swr);
                    }
                    if (swr) {
                        const int out_n = (int)av_rescale_rnd(swr_get_delay(swr, ad->sample_rate) + fr->nb_samples, 48000, ad->sample_rate, AV_ROUND_UP) + 64;
                        pcm.resize((size_t)out_n * 2);
                        uint8_t *o[1] = {(uint8_t *)pcm.data()};
                        const int got = swr_convert(swr, o, out_n, (const uint8_t **)fr->extended_data, fr->nb_samples);
                        if (got > 0 && !pl->muted) {   // a muted player writes nothing (and keeps the wall clock)
                            const float g = (float)pl->volume;
                            for (int i = 0; i < got * 2; i++) pcm[(size_t)i] *= g;
                            if (g_audio_owner != pl->id) { ring_clear(); g_audio_owner = pl->id; pl->clock_set(pl->clock(), true); }   // this one is heard now
                            while (!pl->quit && pl->playing && pl->seek_gen == my_gen && ring_free() < (size_t)got) std::this_thread::sleep_for(std::chrono::milliseconds(5));   // the mixer's pace
                            if (pl->seek_gen == my_gen) ring_write(pcm.data(), (size_t)got);
                        }
                    }
                    if (drop_until >= 0 && !vd) { drop_until = -1; pl->clock_set(t, true); }
                }
                av_frame_unref(fr);
            }
        }
    }
done:
    sws_freeContext(sws); swr_free(&swr);
    av_frame_free(&fr); av_packet_free(&pkt);
    avcodec_free_context(&vd); avcodec_free_context(&ad);
    avformat_close_input(&fmt);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
}

// ---------------------------------------------------------------- Media Source Extensions (b52)
struct MemIO { const uint8_t *p; size_t n, pos; };
int m_read(void *o, uint8_t *buf, int n) { MemIO *m = static_cast<MemIO *>(o); if (m->pos >= m->n) return AVERROR_EOF; const size_t k = std::min((size_t)n, m->n - m->pos); std::memcpy(buf, m->p + m->pos, k); m->pos += k; return (int)k; }
int64_t m_seek(void *o, int64_t off, int whence) {
    MemIO *m = static_cast<MemIO *>(o);
    if (whence & AVSEEK_SIZE) return (int64_t)m->n;
    whence &= ~AVSEEK_FORCE;
    const int64_t np = whence == SEEK_SET ? off : whence == SEEK_CUR ? (int64_t)m->pos + off : (int64_t)m->n + off;
    if (np < 0 || np > (int64_t)m->n) return -1;
    m->pos = (size_t)np; return np;
}
// demux bytes held in memory; calls each(packet, stream) for the SourceBuffer's track; false when nothing opens
template <class F> bool demux_mem(const std::vector<uint8_t> &bytes, F each, AVCodecParameters **par_out) {
    MemIO m{bytes.data(), bytes.size(), 0};
    const int iob = 64 * 1024; uint8_t *buf = (uint8_t *)av_malloc(iob);
    AVIOContext *io = avio_alloc_context(buf, iob, 0, &m, m_read, nullptr, m_seek);
    AVFormatContext *fmt = avformat_alloc_context(); fmt->pb = io; fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    bool ok = avformat_open_input(&fmt, nullptr, nullptr, nullptr) >= 0;
    int si = -1;
    if (ok) {
        si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (si < 0) si = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (si < 0) ok = false;
    }
    if (ok && par_out) { *par_out = avcodec_parameters_alloc(); avcodec_parameters_copy(*par_out, fmt->streams[si]->codecpar); }
    if (ok) {
        AVPacket *pkt = av_packet_alloc();
        while (av_read_frame(fmt, pkt) >= 0) { if (pkt->stream_index == si) each(pkt, fmt->streams[si]); av_packet_unref(pkt); }
        av_packet_free(&pkt);
    }
    if (fmt) avformat_close_input(&fmt);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    return ok;
}
bool is_init_segment(const uint8_t *d, int n) {
    if (n >= 4 && d[0] == 0x1A && d[1] == 0x45 && d[2] == 0xDF && d[3] == 0xA3) return true;   // WebM: an EBML header
    if (n >= 8) { const std::string t((const char *)d + 4, 4); if (t == "ftyp" || t == "moov") return true; }   // MP4
    return false;
}
void mse_append(Src *src, const uint8_t *data, int len) {
    std::vector<uint8_t> seg;
    if (is_init_segment(data, len)) {
        std::vector<uint8_t> in(data, data + len);
        AVCodecParameters *par = nullptr;
        demux_mem(in, [](AVPacket *, AVStream *) {}, &par);
        std::lock_guard<std::mutex> lk(src->smx);
        src->init = in;
        if (par) src->cfgs.push_back(par);
        // an initialization segment may carry media too (init + first fragment): process it below as well
        seg = in;
    }
    std::vector<uint8_t> all;
    int cfg = 0;
    {
        std::lock_guard<std::mutex> lk(src->smx);
        if (src->cfgs.empty()) return;
        cfg = (int)src->cfgs.size() - 1;
        if (seg.empty()) { all = src->init; all.insert(all.end(), data, data + len); } else all = seg;
    }
    std::vector<Coded> got;
    demux_mem(all, [&](AVPacket *pkt, AVStream *st) {
        Coded cf;
        const AVRational us = {1, 1000000};
        const int64_t pts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
        cf.pts = av_rescale_q(pts, st->time_base, us);
        cf.dts = av_rescale_q(pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pts, st->time_base, us);
        cf.dur = pkt->duration > 0 ? av_rescale_q(pkt->duration, st->time_base, us) : 0;
        cf.key = (pkt->flags & AV_PKT_FLAG_KEY) != 0; cf.cfg = cfg;
        cf.data.assign(pkt->data, pkt->data + pkt->size);
        got.push_back(std::move(cf));
    }, nullptr);
    if (got.empty()) return;
    int64_t lo = INT64_MAX, hi = INT64_MIN;
    for (auto &c : got) { lo = std::min(lo, c.pts); hi = std::max(hi, c.pts + std::max<int64_t>(c.dur, 1)); }
    std::lock_guard<std::mutex> lk(src->smx);
    // coded frame processing: what the new segment covers replaces what was there
    for (auto it = src->frames.begin(); it != src->frames.end();) { if (it->second.pts >= lo && it->second.pts < hi) it = src->frames.erase(it); else ++it; }
    for (auto &c : got) { int64_t k = c.dts; while (src->frames.count(k)) ++k; src->frames[k] = std::move(c); }
    const double end = hi / 1e6;
    if (end > src->buffered_end) src->buffered_end = end;
    if (src->pl && end > src->pl->duration) src->pl->duration = end;
    src->gen++;
}
// the buffered time ranges of a source (seconds), merging gaps below a frame or two
std::vector<std::pair<double, double>> mse_ranges(Src *src) {
    std::vector<std::pair<int64_t, int64_t>> iv;
    { std::lock_guard<std::mutex> lk(src->smx); for (auto &e : src->frames) iv.push_back({e.second.pts, e.second.pts + std::max<int64_t>(e.second.dur, 1)}); }
    std::sort(iv.begin(), iv.end());
    std::vector<std::pair<double, double>> out;
    for (auto &x : iv) {
        if (!out.empty() && x.first / 1e6 <= out.back().second + 0.1) out.back().second = std::max(out.back().second, x.second / 1e6);
        else out.push_back({x.first / 1e6, x.second / 1e6});
    }
    return out;
}
// the decoding of one SourceBuffer from its coded frames
void decode_mse(Player *pl, Src *src) {
    AVCodecContext *d = nullptr; int cur_cfg = -1; bool video = false;
    SwsContext *sws = nullptr; SwrContext *swr = nullptr; double swr_rate = 1;
    AVPacket *pkt = av_packet_alloc(); AVFrame *fr = av_frame_alloc();
    std::vector<uint8_t> rgba; std::vector<float> pcm;
    int sw_w = 0, sw_h = 0, sw_fmt = -1;
    int my_gen = -1; bool first = true; double drop_until = -1; int64_t next_dts = INT64_MIN;
    while (!pl->quit) {
        if (pl->seek_gen != my_gen) {   // a seek (or the start): from the last keyframe at or before the target
            const double t = pl->seek_to >= 0 ? pl->seek_to.load() : pl->clock();
            const int64_t tu = (int64_t)(t * 1e6);
            int64_t start = INT64_MIN; bool have = false;
            { std::lock_guard<std::mutex> lk(src->smx);
              for (auto &e : src->frames) if (e.second.key && e.second.pts <= tu + 20000) { start = e.first; have = true; } else if (have && e.second.pts > tu) break; }
            if (!have) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }   // the data is not there yet
            my_gen = pl->seek_gen; next_dts = start;
            if (d) avcodec_flush_buffers(d);
            drop_until = t; first = true;
        }
        if (!pl->playing && !first) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
        Coded cf; bool got = false;
        { std::lock_guard<std::mutex> lk(src->smx); auto it = src->frames.lower_bound(next_dts); if (it != src->frames.end()) { cf = it->second; next_dts = it->first + 1; got = true; } }
        if (!got) {   // nothing more appended yet (or the stream ended)
            bool fin; { std::lock_guard<std::mutex> lk(src->bytes.mx); fin = src->bytes.ended; }
            if (fin && pl->playing && pl->clock() >= pl->duration - 0.2) { pl->ended = true; pl->playing = false; }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (cf.cfg != cur_cfg) {   // a new initialization segment (a quality switch): the decoder follows it
            AVCodecParameters *par; { std::lock_guard<std::mutex> lk(src->smx); par = src->cfgs[(size_t)cf.cfg]; }
            avcodec_free_context(&d);
            const AVCodec *codec = avcodec_find_decoder(par->codec_id);
            if (codec) { d = avcodec_alloc_context3(codec); avcodec_parameters_to_context(d, par); d->pkt_timebase = AVRational{1, 1000000}; d->thread_count = par->codec_type == AVMEDIA_TYPE_VIDEO ? 2 : 1; if (avcodec_open2(d, codec, nullptr) < 0) avcodec_free_context(&d); }
            cur_cfg = cf.cfg;
            if (!d) { pl->err = "no decoder"; continue; }
            video = d->codec_type == AVMEDIA_TYPE_VIDEO;
            if (video) { pl->has_video = true; if (par->width > 0) { pl->vw = par->width; pl->vh = par->height; } } else pl->has_audio = true;
            pl->ready = true;
        }
        if (!d) continue;
        if (av_new_packet(pkt, (int)cf.data.size()) < 0) continue;
        std::memcpy(pkt->data, cf.data.data(), cf.data.size());
        pkt->pts = cf.pts; pkt->dts = cf.dts; pkt->duration = cf.dur; if (cf.key) pkt->flags |= AV_PKT_FLAG_KEY;
        avcodec_send_packet(d, pkt);
        av_packet_unref(pkt);
        while (!pl->quit && avcodec_receive_frame(d, fr) == 0) {
            const double t = (fr->best_effort_timestamp != AV_NOPTS_VALUE ? fr->best_effort_timestamp : fr->pts) / 1e6;
            if (drop_until >= 0 && t < drop_until - 0.02) { av_frame_unref(fr); continue; }
            if (video) {
                if (fr->width != pl->vw || fr->height != pl->vh) { pl->vw = fr->width; pl->vh = fr->height; }   // a resolution change
                const int w = std::min(fr->width, 1280), h = fr->height * w / std::max(1, fr->width);
                if (!sws || sw_w != fr->width || sw_h != fr->height || sw_fmt != fr->format) {
                    sws_freeContext(sws);
                    sws = sws_getContext(fr->width, fr->height, (AVPixelFormat)fr->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                    sw_w = fr->width; sw_h = fr->height; sw_fmt = fr->format;
                }
                rgba.resize((size_t)w * h * 4);
                uint8_t *dst[4] = {rgba.data(), nullptr, nullptr, nullptr}; int ls[4] = {w * 4, 0, 0, 0};
                if (sws) sws_scale(sws, fr->data, fr->linesize, 0, fr->height, dst, ls);
                while (!first && pl->playing && !pl->quit && pl->seek_gen == my_gen && t > pl->clock() + 0.01) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                if (first || t >= pl->clock() - 0.25 || !pl->playing) { std::lock_guard<std::mutex> lk(pl->fmx); pl->frame = rgba; pl->fw = w; pl->fh = h; pl->fnew = true; }
                first = false;
                if (drop_until >= 0) { drop_until = -1; if (!pl->has_audio) pl->clock_set(t, pl->playing); }
            } else if (pl->playing) {
                if (swr && swr_rate != pl->rate) swr_free(&swr);
                if (!swr) {
                    swr_rate = pl->rate;
                    AVChannelLayout st = AV_CHANNEL_LAYOUT_STEREO;
                    swr_alloc_set_opts2(&swr, &st, AV_SAMPLE_FMT_FLT, 48000, &d->ch_layout, d->sample_fmt, (int)(d->sample_rate * swr_rate), 0, nullptr);
                    if (swr) swr_init(swr);
                }
                if (swr) {
                    const int out_n = (int)av_rescale_rnd(swr_get_delay(swr, d->sample_rate) + fr->nb_samples, 48000, d->sample_rate, AV_ROUND_UP) + 64;
                    pcm.resize((size_t)out_n * 2);
                    uint8_t *o[1] = {(uint8_t *)pcm.data()};
                    const int gotn = swr_convert(swr, o, out_n, (const uint8_t **)fr->extended_data, fr->nb_samples);
                    if (gotn > 0 && !pl->muted) {
                        const float g = (float)pl->volume;
                        for (int i = 0; i < gotn * 2; i++) pcm[(size_t)i] *= g;
                        if (g_audio_owner != pl->id) { ring_clear(); g_audio_owner = pl->id; pl->clock_set(pl->clock(), true); }
                        while (!pl->quit && pl->playing && pl->seek_gen == my_gen && ring_free() < (size_t)gotn) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        if (pl->seek_gen == my_gen) ring_write(pcm.data(), (size_t)gotn);
                    }
                }
                if (drop_until >= 0) { drop_until = -1; pl->clock_set(t, true); }
            }
            av_frame_unref(fr);
        }
    }
    sws_freeContext(sws); swr_free(&swr); av_frame_free(&fr); av_packet_free(&pkt); avcodec_free_context(&d);
}
std::shared_ptr<Player> find(int id) { std::lock_guard<std::mutex> lk(g_pmx); auto it = g_players.find(id); return it == g_players.end() ? nullptr : it->second; }
Src *add_src(Player *pl, bool mse = false) {
    pl->srcs.emplace_back(new Src());
    Src *s = pl->srcs.back().get(); s->pl = pl; s->index = (int)pl->srcs.size() - 1; s->mse = mse;
    s->th = mse ? std::thread(decode_mse, pl, s) : std::thread(decode, pl, s);
    return s;
}
void stop(Player *pl) {
    pl->quit = true; pl->playing = false;
    for (auto &s : pl->srcs) { s->bytes.abort = true; std::lock_guard<std::mutex> lk(s->bytes.mx); s->bytes.cv.notify_all(); }
    if (pl->dl.joinable()) pl->dl.join();
    for (auto &s : pl->srcs) if (s->th.joinable()) s->th.join();
    if (g_audio_owner == pl->id) { ring_clear(); g_audio_owner = 0; }
}
Player::~Player() { if (dl.joinable() || std::any_of(srcs.begin(), srcs.end(), [](const std::unique_ptr<Src> &x) { return x && x->th.joinable(); })) stop(this); }
}

extern "C" {
// "url" (progressive) or "" (Media Source: sources come with ppmedia_add_source)
int ppmedia_open(const char *url) {
    auto pl = std::make_shared<Player>();
    { std::lock_guard<std::mutex> lk(g_pmx); pl->id = ++g_pseq; g_players[pl->id] = pl; }
    if (url && url[0]) { pl->url = url; Src *s = add_src(pl.get()); pl->dl = std::thread(download, pl.get(), s); }
    return pl->id;
}
int ppmedia_add_source(int id) { auto pl = find(id); if (!pl) return -1; return add_src(pl.get(), true)->index; }
// b52: the buffered ranges of one SourceBuffer (pairs of seconds in out; returns how many pairs)
int ppmedia_ranges(int id, int src, double *out, int max_pairs) {
    auto pl = find(id); if (!pl || src < 0 || src >= (int)pl->srcs.size()) return 0;
    Src *sr = pl->srcs[(size_t)src].get(); if (!sr->mse) { if (max_pairs > 0 && sr->buffered_end > 0) { out[0] = 0; out[1] = sr->buffered_end; return 1; } return 0; }
    auto r = mse_ranges(sr); int n = 0;
    for (auto &x : r) { if (n >= max_pairs) break; out[n * 2] = x.first; out[n * 2 + 1] = x.second; ++n; }
    return n;
}
void ppmedia_remove(int id, int src, double start, double end) {
    auto pl = find(id); if (!pl || src < 0 || src >= (int)pl->srcs.size()) return;
    Src *sr = pl->srcs[(size_t)src].get(); if (!sr->mse) return;
    const int64_t a = (int64_t)(start * 1e6), b = (int64_t)(end * 1e6);
    std::lock_guard<std::mutex> lk(sr->smx);
    for (auto it = sr->frames.begin(); it != sr->frames.end();) { if (it->second.pts >= a && it->second.pts < b) it = sr->frames.erase(it); else ++it; }
    sr->gen++;
}
void ppmedia_rate(int id, double r) { auto pl = find(id); if (!pl) return; r = std::max(0.0625, std::min(16.0, r)); pl->clock_set(pl->clock(), pl->playing); pl->rate = r; }
void ppmedia_append(int id, int src, const unsigned char *data, int len) {
    auto pl = find(id); if (!pl || src < 0 || src >= (int)pl->srcs.size() || len <= 0) return;
    if (pl->srcs[(size_t)src]->mse) { mse_append(pl->srcs[(size_t)src].get(), data, len); return; }
    Bytes &b = pl->srcs[(size_t)src]->bytes;
    std::lock_guard<std::mutex> lk(b.mx);
    b.data.insert(b.data.end(), data, data + len);
    b.cv.notify_all();
}
void ppmedia_end_source(int id, int src) { auto pl = find(id); if (!pl || src < 0 || src >= (int)pl->srcs.size()) return; Bytes &b = pl->srcs[(size_t)src]->bytes; std::lock_guard<std::mutex> lk(b.mx); b.ended = true; b.cv.notify_all(); }
void ppmedia_play(int id) { auto pl = find(id); if (!pl) return; if (pl->ended) { pl->ended = false; pl->seek_to = 0; pl->seek_gen++; } pl->clock_set(pl->clock(), true); pl->playing = true; }
void ppmedia_pause(int id) { auto pl = find(id); if (!pl) return; pl->clock_set(pl->clock(), false); pl->playing = false; }
void ppmedia_seek(int id, double t) { auto pl = find(id); if (!pl) return; if (g_audio_owner == id) ring_clear(); pl->seek_to = t; pl->seek_gen++; pl->ended = false; pl->clock_set(t, pl->playing); }
void ppmedia_volume(int id, double v, int muted) { auto pl = find(id); if (!pl) return; pl->volume = v; pl->muted = muted != 0; }
// time, duration, width, height, flags (1 ready, 2 ended, 4 playing, 8 audio, 16 video, 32 error), buffered end
int ppmedia_state(int id, double *t, double *dur, int *w, int *h, double *buf_end, char *err, int ecap) {
    auto pl = find(id); if (!pl) return -1;
    *t = pl->clock(); *dur = pl->duration; *w = pl->vw; *h = pl->vh;
    double be = 0; for (auto &s : pl->srcs) be = s == pl->srcs.front() ? s->buffered_end.load() : std::min(be, s->buffered_end.load()); *buf_end = be;
    if (err && ecap) std::snprintf(err, (size_t)ecap, "%s", pl->err.c_str());
    if (pl->duration > 0 && *t > pl->duration) *t = pl->duration;
    return (pl->ready ? 1 : 0) | (pl->ended ? 2 : 0) | (pl->playing ? 4 : 0) | (pl->has_audio ? 8 : 0) | (pl->has_video ? 16 : 0) | (pl->err.empty() ? 0 : 32);
}
void ppmedia_close(int id) {
    std::shared_ptr<Player> pl;
    { std::lock_guard<std::mutex> lk(g_pmx); auto it = g_players.find(id); if (it == g_players.end()) return; pl = it->second; g_players.erase(it); }
    stop(pl.get());
}
void ppmedia_close_all(void) {
    std::map<int, std::shared_ptr<Player>> all;
    { std::lock_guard<std::mutex> lk(g_pmx); all.swap(g_players); }
    for (auto &e : all) stop(e.second.get());
}
// the engine thread: new frames -> the pages' <video> pictures; returns how many (the frame is repainted then)
int ppmedia_pump(void) {
    std::vector<std::shared_ptr<Player>> ps;
    { std::lock_guard<std::mutex> lk(g_pmx); for (auto &e : g_players) ps.push_back(e.second); }
    int n = 0;
    for (auto &pl : ps) {
        std::lock_guard<std::mutex> lk(pl->fmx);
        if (!pl->fnew) continue;
        pl->fnew = false;
        ppweb_video_publish(pl->id, pl->frame.data(), pl->fw, pl->fh);
        n++;
    }
    return n;
}
int ppmedia_active(void) { std::lock_guard<std::mutex> lk(g_pmx); for (auto &e : g_players) if (e.second->playing) return 1; return 0; }
// the mixer side (PS Play's audio thread): up to max frames of 48 kHz stereo float; the rest is silence
int ppmedia_audio_take(float *out, int max_frames) {
    std::lock_guard<std::mutex> lk(g_amx);
    const size_t cap = g_ring.size() / 2;
    int n = 0;
    while (n < max_frames && g_rn > 0) { out[n * 2] = g_ring[g_rt * 2]; out[n * 2 + 1] = g_ring[g_rt * 2 + 1]; g_rt = (g_rt + 1) % cap; g_rn--; n++; }
    g_played += n;
    return n;
}
}
