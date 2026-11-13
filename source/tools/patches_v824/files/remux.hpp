// v8.24: copy part of a video/stream into a new file without re-encoding (clips, recordings).
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/mathematics.h>
}
#include "psplay/plog.hpp"

namespace psplay
{
class Remuxer
{
  public:
    ~Remuxer() { stop(); }
    // from_sec: start point (0 = from the beginning / now for live); dur_sec < 0: until stop()
    bool start(const std::string &in, const std::string &out, double from_sec, double dur_sec)
    {
        if (running_.load()) return false;
        if (th_.joinable()) th_.join();
        stop_.store(false);
        running_.store(true);
        written_.store(0);
        ok_.store(false);
        th_ = std::thread([this, in, out, from_sec, dur_sec] { run(in, out, from_sec, dur_sec); running_.store(false); });
        return true;
    }
    void stop()
    {
        stop_.store(true);
        if (th_.joinable()) th_.join();
    }
    bool running() const { return running_.load(); }
    bool ok() const { return ok_.load(); }
    double seconds() const { return written_.load() / 1000.0; }
    std::string out() const { std::lock_guard<std::mutex> lk(mx_); return out_; }

  private:
    static int interrupt(void *self) { return static_cast<Remuxer *>(self)->stop_.load() ? 1 : 0; }
    void run(const std::string &in, const std::string &out, double from_sec, double dur_sec)
    {
        { std::lock_guard<std::mutex> lk(mx_); out_ = out; }
        AVFormatContext *ic = avformat_alloc_context();
        ic->interrupt_callback.callback = &Remuxer::interrupt;
        ic->interrupt_callback.opaque = this;
        AVDictionary *o = nullptr;
        av_dict_set(&o, "rw_timeout", "15000000", 0);
        av_dict_set(&o, "reconnect", "1", 0);
        if (avformat_open_input(&ic, in.c_str(), nullptr, &o) < 0) { av_dict_free(&o); PPL_W("remux", "cannot open %s", in.c_str()); return; }
        av_dict_free(&o);
        avformat_find_stream_info(ic, nullptr);
        AVFormatContext *oc = nullptr;
        if (avformat_alloc_output_context2(&oc, nullptr, "matroska", out.c_str()) < 0 || !oc) { avformat_close_input(&ic); return; }
        std::vector<int> map(ic->nb_streams, -1);
        bool has_video = false;
        double t0 = -1.0; // one start point for every track: audio and video stay in sync
        for (unsigned i = 0; i < ic->nb_streams; ++i)
        {
            const AVCodecParameters *cp = ic->streams[i]->codecpar;
            // video and audio only: some subtitle formats (MP4 mov_text) cannot go into .mkv as they are
            if (cp->codec_type != AVMEDIA_TYPE_VIDEO && cp->codec_type != AVMEDIA_TYPE_AUDIO)
                continue;
            if (ic->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) continue;
            AVStream *os = avformat_new_stream(oc, nullptr);
            if (!os || avcodec_parameters_copy(os->codecpar, cp) < 0) continue;
            os->codecpar->codec_tag = 0;
            os->time_base = ic->streams[i]->time_base;
            map[i] = os->index;
            if (cp->codec_type == AVMEDIA_TYPE_VIDEO) has_video = true;
        }
        oc->avoid_negative_ts = AVFMT_AVOID_NEG_TS_MAKE_ZERO;
        bool good = false;
        if (avio_open2(&oc->pb, out.c_str(), AVIO_FLAG_WRITE, &oc->interrupt_callback, nullptr) >= 0 &&
            avformat_write_header(oc, nullptr) >= 0)
        {
            if (from_sec > 0.5)
                av_seek_frame(ic, -1, static_cast<int64_t>(from_sec * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
            AVPacket *pkt = av_packet_alloc();
            while (!stop_.load() && av_read_frame(ic, pkt) >= 0)
            {
                const int si = pkt->stream_index;
                if (si < 0 || si >= static_cast<int>(map.size()) || map[si] < 0) { av_packet_unref(pkt); continue; }
                AVStream *ist = ic->streams[si];
                const int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
                if (ts == AV_NOPTS_VALUE) { av_packet_unref(pkt); continue; }
                const double t = ts * av_q2d(ist->time_base);
                const bool is_video = ist->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
                if (t0 < 0)
                {
                    // start on a video keyframe (audio before it is dropped), or on audio if no video
                    if (has_video && (!is_video || !(pkt->flags & AV_PKT_FLAG_KEY))) { av_packet_unref(pkt); continue; }
                    t0 = t;
                }
                if (t < t0 - 0.5) { av_packet_unref(pkt); continue; }
                const double rel = t - t0;
                if (dur_sec > 0 && rel > dur_sec) { av_packet_unref(pkt); break; }
                const int64_t off = static_cast<int64_t>(t0 / av_q2d(ist->time_base));
                if (pkt->pts != AV_NOPTS_VALUE) pkt->pts -= off;
                if (pkt->dts != AV_NOPTS_VALUE) pkt->dts -= off;
                AVStream *ost = oc->streams[map[si]];
                av_packet_rescale_ts(pkt, ist->time_base, ost->time_base);
                pkt->stream_index = map[si];
                pkt->pos = -1;
                if (is_video || !has_video)
                    written_.store(static_cast<long long>(rel * 1000.0));
                if (av_interleaved_write_frame(oc, pkt) < 0) { av_packet_unref(pkt); continue; } // skip a bad packet
                good = true;
            }
            av_packet_free(&pkt);
            av_write_trailer(oc);
        }
        if (oc->pb) avio_closep(&oc->pb);
        avformat_free_context(oc);
        avformat_close_input(&ic);
        ok_.store(good);
        PPL_I("remux", "%s -> %s: %s (%.1f s)", in.c_str(), out.c_str(), good ? "ok" : "failed", seconds());
    }
    std::thread th_;
    std::atomic<bool> stop_{false}, running_{false}, ok_{false};
    std::atomic<long long> written_{0};
    mutable std::mutex mx_;
    std::string out_;
};
} // namespace psplay
