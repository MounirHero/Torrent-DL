// v8.55: "What's this song?" - Chromaprint fingerprint + AcoustID lookup.
// Decodes ~25 s of audio (from the given position) with FFmpeg to 16-bit mono 11025 Hz, computes
// the Chromaprint fingerprint and asks api.acoustid.org (needs a free client key).
#pragma once
#include <cstring>
#include <string>
#include <vector>
#include "chromaprint.h"
#include "ppcore/cJSON.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
}

namespace psplay
{
struct SongMatch { std::string title, artist, album, cover; int score = 0; }; // v9.24: cover = Cover Art Archive URL

// PCM s16 mono 11025 Hz of [start, start+secs); false + err on failure
inline bool song_decode(const std::string &src, double start, double secs, std::vector<int16_t> &pcm, std::string &err)
{
    pcm.clear();
    AVFormatContext *fc = nullptr;
    if (avformat_open_input(&fc, src.c_str(), nullptr, nullptr) < 0) { err = "cannot open the audio"; return false; }
    bool ok = false;
    AVCodecContext *cc = nullptr;
    SwrContext *swr = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *fr = av_frame_alloc();
    do
    {
        if (avformat_find_stream_info(fc, nullptr) < 0) { err = "unreadable audio"; break; }
        const int si = av_find_best_stream(fc, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (si < 0) { err = "no audio track"; break; }
        const AVCodec *dec = avcodec_find_decoder(fc->streams[si]->codecpar->codec_id);
        cc = dec ? avcodec_alloc_context3(dec) : nullptr;
        if (!cc || avcodec_parameters_to_context(cc, fc->streams[si]->codecpar) < 0 || avcodec_open2(cc, dec, nullptr) < 0)
        { err = "no decoder for this audio"; break; }
        if (start > 1.0 && fc->duration > 0)
            av_seek_frame(fc, -1, static_cast<int64_t>(start * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
        AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
        if (swr_alloc_set_opts2(&swr, &mono, AV_SAMPLE_FMT_S16, 11025, &cc->ch_layout, cc->sample_fmt, cc->sample_rate, 0, nullptr) < 0 ||
            swr_init(swr) < 0) { err = "audio conversion failed"; break; }
        const size_t want = static_cast<size_t>(secs * 11025);
        std::vector<int16_t> tmp;
        while (pcm.size() < want && av_read_frame(fc, pkt) >= 0)
        {
            if (pkt->stream_index == si && avcodec_send_packet(cc, pkt) == 0)
                while (avcodec_receive_frame(cc, fr) == 0)
                {
                    const int cap = swr_get_out_samples(swr, fr->nb_samples) + 64;
                    tmp.resize(static_cast<size_t>(cap));
                    uint8_t *out[1] = {reinterpret_cast<uint8_t *>(tmp.data())};
                    const int n = swr_convert(swr, out, cap, const_cast<const uint8_t **>(fr->extended_data), fr->nb_samples);
                    if (n > 0) pcm.insert(pcm.end(), tmp.begin(), tmp.begin() + n);
                }
            av_packet_unref(pkt);
        }
        if (pcm.size() < 11025 * 8) { err = "not enough audio (need at least 8 seconds)"; break; }
        ok = true;
    } while (false);
    av_frame_free(&fr);
    av_packet_free(&pkt);
    swr_free(&swr);
    avcodec_free_context(&cc);
    avformat_close_input(&fc);
    return ok;
}
inline bool song_fingerprint(const std::vector<int16_t> &pcm, std::string &fp, int &duration, std::string &err)
{
    ChromaprintContext *ctx = chromaprint_new(CHROMAPRINT_ALGORITHM_DEFAULT);
    if (!ctx) { err = "fingerprint engine"; return false; }
    char *raw = nullptr;
    const bool ok = chromaprint_start(ctx, 11025, 1) && chromaprint_feed(ctx, pcm.data(), static_cast<int>(pcm.size())) &&
                    chromaprint_finish(ctx) && chromaprint_get_fingerprint(ctx, &raw) && raw;
    if (ok) fp = raw; else err = "fingerprint failed";
    if (raw) chromaprint_dealloc(raw);
    chromaprint_free(ctx);
    duration = static_cast<int>(pcm.size() / 11025);
    return ok;
}
// parse an AcoustID lookup answer; best recording first
inline bool song_parse_acoustid(const std::string &json, SongMatch &m, std::string &err)
{
    cJSON *root = cJSON_Parse(json.c_str());
    if (!root) { err = "unreadable answer"; return false; }
    bool ok = false;
    const cJSON *st = cJSON_GetObjectItem(root, "status");
    if (!cJSON_IsString(st) || std::string(st->valuestring) != "ok")
    {
        const cJSON *e = cJSON_GetObjectItem(root, "error");
        const cJSON *msg = e ? cJSON_GetObjectItem(e, "message") : nullptr;
        err = cJSON_IsString(msg) ? msg->valuestring : "service error";
    }
    else
    {
        const cJSON *results = cJSON_GetObjectItem(root, "results");
        for (int i = 0; !ok && cJSON_IsArray(results) && i < cJSON_GetArraySize(results); ++i)
        {
            const cJSON *r = cJSON_GetArrayItem(results, i);
            const cJSON *recs = cJSON_GetObjectItem(r, "recordings");
            const cJSON *sc = cJSON_GetObjectItem(r, "score");
            for (int k = 0; cJSON_IsArray(recs) && k < cJSON_GetArraySize(recs); ++k)
            {
                const cJSON *rec = cJSON_GetArrayItem(recs, k);
                const cJSON *t = cJSON_GetObjectItem(rec, "title");
                if (!cJSON_IsString(t)) continue;
                m.title = t->valuestring;
                const cJSON *ar = cJSON_GetObjectItem(rec, "artists");
                if (cJSON_IsArray(ar) && cJSON_GetArraySize(ar) > 0)
                {
                    const cJSON *an = cJSON_GetObjectItem(cJSON_GetArrayItem(ar, 0), "name");
                    if (cJSON_IsString(an)) m.artist = an->valuestring;
                }
                const cJSON *rg = cJSON_GetObjectItem(rec, "releasegroups");
                if (cJSON_IsArray(rg) && cJSON_GetArraySize(rg) > 0)
                {
                    const cJSON *rt = cJSON_GetObjectItem(cJSON_GetArrayItem(rg, 0), "title");
                    if (cJSON_IsString(rt)) m.album = rt->valuestring;
                    const cJSON *rid = cJSON_GetObjectItem(cJSON_GetArrayItem(rg, 0), "id"); // v9.24: its cover
                    if (cJSON_IsString(rid) && std::strlen(rid->valuestring) == 36)
                        m.cover = std::string("https://coverartarchive.org/release-group/") + rid->valuestring + "/front-250";
                }
                m.score = cJSON_IsNumber(sc) ? static_cast<int>(sc->valuedouble * 100 + 0.5) : 0;
                ok = true;
                break;
            }
        }
        if (!ok) err = "song not found";
    }
    cJSON_Delete(root);
    return ok;
}
} // namespace psplay
