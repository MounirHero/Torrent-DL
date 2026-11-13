// ppweb_webaudio.cpp (b52) - the Web Audio API's sound: decodeAudioData through the app's FFmpeg (any format it
// knows -> 48 kHz stereo float), the buffers a page registered, and a voice mixer (buffer sources and oscillators,
// with delay, offset, loop, rate and left / right gain) the app's audio thread drains together with <video> / <audio>
// (nsb_audio_take). The graph's gains / panning are worked out by gameapi.js and sent as per-voice gains.
#include "psplay/quickjs_ng.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include <string>
#include <algorithm>

namespace {
struct WABuf { std::vector<float> l, r; };   // 48 kHz
struct Voice {
    std::shared_ptr<WABuf> buf; int osc = 0; double freq = 440, phase = 0;   // osc: 0 buffer, 1 sine, 2 square, 3 sawtooth, 4 triangle
    double pos = 0, rate = 1, loop_a = 0, loop_b = 0; bool loop = false;
    long delay = 0, stop_at = -1; float gl = 1, gr = 1; bool ended = false;
};
std::mutex g_wmx;
std::map<int, std::shared_ptr<WABuf>> g_bufs;
std::map<int, Voice> g_voices;
std::vector<int> g_ended;
constexpr double kRate = 48000.0;

struct Mem { const uint8_t *p; size_t n, pos; };
int m_read(void *o, uint8_t *b, int n) { Mem *m = static_cast<Mem *>(o); const size_t k = std::min((size_t)n, m->n - m->pos); if (!k) return AVERROR_EOF; memcpy(b, m->p + m->pos, k); m->pos += k; return (int)k; }
int64_t m_seek(void *o, int64_t off, int wh) { Mem *m = static_cast<Mem *>(o); if (wh == AVSEEK_SIZE) return (int64_t)m->n; int64_t np = wh == SEEK_SET ? off : wh == SEEK_CUR ? (int64_t)m->pos + off : (int64_t)m->n + off; if (np < 0 || np > (int64_t)m->n) return -1; m->pos = (size_t)np; return np; }
// any compressed / PCM file FFmpeg knows -> 48 kHz stereo float
bool decode(const uint8_t *data, size_t n, WABuf &out) {
    Mem m{data, n, 0};
    const int iob = 32768;
    uint8_t *buf = static_cast<uint8_t *>(av_malloc(iob));
    AVIOContext *io = avio_alloc_context(buf, iob, 0, &m, m_read, nullptr, m_seek);
    AVFormatContext *fmt = avformat_alloc_context(); fmt->pb = io;
    bool ok = false;
    AVCodecContext *d = nullptr; SwrContext *swr = nullptr; AVPacket *pk = av_packet_alloc(); AVFrame *fr = av_frame_alloc();
    int ai = -1;
    if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) < 0) { fmt = nullptr; goto done; }
    if (avformat_find_stream_info(fmt, nullptr) < 0) goto done;
    ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (ai < 0) goto done;
    {
        const AVCodec *codec = avcodec_find_decoder(fmt->streams[ai]->codecpar->codec_id);
        if (!codec) goto done;
        d = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(d, fmt->streams[ai]->codecpar);
        if (avcodec_open2(d, codec, nullptr) < 0) goto done;
        AVChannelLayout st = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&swr, &st, AV_SAMPLE_FMT_FLT, 48000, &d->ch_layout, d->sample_fmt, d->sample_rate, 0, nullptr) < 0 || swr_init(swr) < 0) goto done;
        std::vector<float> tmp;
        auto drain = [&]() {
            while (avcodec_receive_frame(d, fr) == 0) {
                const int cap = (int)av_rescale_rnd(swr_get_delay(swr, d->sample_rate) + fr->nb_samples, 48000, d->sample_rate, AV_ROUND_UP);
                tmp.resize((size_t)cap * 2);
                uint8_t *o[1] = {reinterpret_cast<uint8_t *>(tmp.data())};
                const int got = swr_convert(swr, o, cap, (const uint8_t **)fr->extended_data, fr->nb_samples);
                for (int k = 0; k < got; ++k) { out.l.push_back(tmp[(size_t)k * 2]); out.r.push_back(tmp[(size_t)k * 2 + 1]); }
                av_frame_unref(fr);
            }
        };
        while (av_read_frame(fmt, pk) >= 0) { if (pk->stream_index == ai && avcodec_send_packet(d, pk) == 0) drain(); av_packet_unref(pk); }
        avcodec_send_packet(d, nullptr); drain();
        ok = !out.l.empty();
    }
done:
    if (swr) swr_free(&swr);
    if (d) avcodec_free_context(&d);
    av_frame_free(&fr); av_packet_free(&pk);
    if (fmt) avformat_close_input(&fmt);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    return ok;
}
float *f32(JSContext *c, JSValueConst v, size_t *count) {
    size_t off = 0, len = 0, bpe = 0, n = 0;
    JSValue ab = JS_GetTypedArrayBuffer(c, v, &off, &len, &bpe);
    if (JS_IsException(ab)) { JS_FreeValue(c, JS_GetException(c)); return nullptr; }
    uint8_t *p = JS_GetArrayBuffer(c, &n, ab); JS_FreeValue(c, ab);
    if (!p || bpe != 4 || off + len > n) return nullptr;
    *count = len / 4; return reinterpret_cast<float *>(p + off);
}
JSValue to_f32(JSContext *c, const std::vector<float> &v) {
    JSValue ab = JS_NewArrayBufferCopy(c, reinterpret_cast<const uint8_t *>(v.data()), v.size() * sizeof(float));
    JSValue r = JS_NewTypedArray(c, 1, &ab, JS_TYPED_ARRAY_FLOAT32);
    JS_FreeValue(c, ab);
    return r;
}
} // namespace

// JS: N.webaudio(op, ...)  op: 'decode' (ArrayBuffer) | 'buffer' (id, rate, ch0, ch1?) | 'play' (vid, bufId, osc, freq, delay, offset,
// gl, gr, loop, loopStart, loopEnd, rate) | 'set' (vid, gl, gr, rate, freq) | 'stop' (vid, delay) | 'ended' () | 'free' (bufId)
extern "C" JSValue ppweb_webaudio_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    auto D = [&](int i) { double v = 0; if (i < argc) JS_ToFloat64(c, &v, argv[i]); return v; };
    auto I = [&](int i) { int32_t v = 0; if (i < argc) JS_ToInt32(c, &v, argv[i]); return v; };
    const char *ops = argc > 0 ? JS_ToCString(c, argv[0]) : nullptr;
    const std::string op = ops ? ops : ""; if (ops) JS_FreeCString(c, ops);
    if (op == "decode") {
        size_t n = 0; uint8_t *p = argc > 1 ? JS_GetArrayBuffer(c, &n, argv[1]) : nullptr;
        if (!p) { JS_FreeValue(c, JS_GetException(c)); size_t off = 0, len = 0, bpe = 0; JSValue ab = JS_GetTypedArrayBuffer(c, argv[1], &off, &len, &bpe); if (JS_IsException(ab)) { JS_FreeValue(c, JS_GetException(c)); return JS_NULL; } size_t an = 0; uint8_t *b = JS_GetArrayBuffer(c, &an, ab); JS_FreeValue(c, ab); if (!b) return JS_NULL; p = b + off; n = len; }
        WABuf b; if (!decode(p, n, b)) return JS_NULL;
        JSValue o = JS_NewObject(c), arr = JS_NewArray(c);
        JS_SetPropertyUint32(c, arr, 0, to_f32(c, b.l)); JS_SetPropertyUint32(c, arr, 1, to_f32(c, b.r));
        JS_SetPropertyStr(c, o, "channels", JS_NewInt32(c, 2)); JS_SetPropertyStr(c, o, "length", JS_NewInt64(c, (int64_t)b.l.size()));
        JS_SetPropertyStr(c, o, "rate", JS_NewInt32(c, 48000)); JS_SetPropertyStr(c, o, "data", arr);
        return o;
    }
    std::lock_guard<std::mutex> lk(g_wmx);
    if (op == "buffer") {   // id, rate, ch0, ch1 (any rate: resampled to 48 kHz, linearly)
        size_t n0 = 0, n1 = 0; float *a = argc > 3 ? f32(c, argv[3], &n0) : nullptr; float *b = argc > 4 ? f32(c, argv[4], &n1) : nullptr;
        if (!a) return JS_FALSE;
        if (!b) { b = a; n1 = n0; }
        const double rate = D(2) > 0 ? D(2) : kRate, step = rate / kRate;
        auto wb = std::make_shared<WABuf>();
        const size_t outn = (size_t)std::floor((double)n0 / step);
        wb->l.resize(outn); wb->r.resize(outn);
        for (size_t k = 0; k < outn; ++k) { const double x = k * step; const size_t i0 = (size_t)x; const size_t i1 = std::min(i0 + 1, n0 - 1); const float t = (float)(x - (double)i0);
            wb->l[k] = a[i0] * (1 - t) + a[i1] * t; wb->r[k] = b[std::min(i0, n1 - 1)] * (1 - t) + b[std::min(i1, n1 - 1)] * t; }
        g_bufs[I(1)] = wb;
        return JS_TRUE;
    }
    if (op == "free") { g_bufs.erase(I(1)); return JS_UNDEFINED; }
    if (op == "play") {
        Voice v; const int bid = I(2); v.osc = I(3); v.freq = D(4);
        if (v.osc == 0) { auto it = g_bufs.find(bid); if (it == g_bufs.end()) return JS_FALSE; v.buf = it->second; }
        v.delay = (long)std::max(0.0, D(5) * kRate); v.pos = std::max(0.0, D(6) * kRate);
        v.gl = (float)D(7); v.gr = (float)D(8); v.loop = D(9) != 0; v.loop_a = D(10) * kRate; v.loop_b = D(11) * kRate; v.rate = D(12) > 0 ? D(12) : 1;
        g_voices[I(1)] = v;
        return JS_TRUE;
    }
    if (op == "set") { auto it = g_voices.find(I(1)); if (it != g_voices.end()) { it->second.gl = (float)D(2); it->second.gr = (float)D(3); if (D(4) > 0) it->second.rate = D(4); if (argc > 5) it->second.freq = D(5); } return JS_UNDEFINED; }
    if (op == "stop") { auto it = g_voices.find(I(1)); if (it != g_voices.end()) { const long d = (long)std::max(0.0, D(2) * kRate); it->second.stop_at = it->second.delay + d; if (d == 0) { it->second.ended = true; } } return JS_UNDEFINED; }
    if (op == "ended") {   // voices that finished since the last call (their onended fires in JS)
        JSValue a = JS_NewArray(c); uint32_t k = 0; for (int id : g_ended) JS_SetPropertyUint32(c, a, k++, JS_NewInt32(c, id)); g_ended.clear(); return a;
    }
    return JS_UNDEFINED;
}
// the audio thread: add every voice into out (48 kHz stereo float, frames)
extern "C" int ppwa_active(void) { std::lock_guard<std::mutex> lk(g_wmx); return g_voices.empty() ? 0 : 1; }
extern "C" void ppwa_mix(float *out, int frames) {
    std::lock_guard<std::mutex> lk(g_wmx);
    for (auto it = g_voices.begin(); it != g_voices.end();) {
        Voice &v = it->second;
        for (int f = 0; f < frames && !v.ended; ++f) {
            if (v.delay > 0) { v.delay--; if (v.stop_at > 0) v.stop_at--; continue; }
            if (v.stop_at == 0) { v.ended = true; break; }
            if (v.stop_at > 0) v.stop_at--;
            float l = 0, r = 0;
            if (v.osc) {
                const double ph = v.phase - std::floor(v.phase);
                const double s = v.osc == 1 ? std::sin(2 * M_PI * ph) : v.osc == 2 ? (ph < 0.5 ? 1.0 : -1.0) : v.osc == 3 ? 2 * ph - 1 : 1 - 4 * std::fabs(ph - 0.5);
                l = r = (float)s * 0.5f;
                v.phase += v.freq / kRate;
            } else {
                const WABuf &b = *v.buf;
                const double end = v.loop && v.loop_b > v.loop_a ? v.loop_b : (double)b.l.size();
                if (v.pos >= end) { if (v.loop) v.pos = v.loop_a + std::fmod(v.pos - v.loop_a, std::max(1.0, end - v.loop_a)); else { v.ended = true; break; } }
                const size_t i = (size_t)v.pos; if (i >= b.l.size()) { v.ended = true; break; }
                l = b.l[i]; r = b.r[i];
                v.pos += v.rate;
            }
            out[f * 2] += l * v.gl; out[f * 2 + 1] += r * v.gr;
        }
        if (v.ended) { g_ended.push_back(it->first); it = g_voices.erase(it); } else ++it;
    }
}
