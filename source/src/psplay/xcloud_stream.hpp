// PS Play v10.02 - Xbox Cloud Gaming stream: a cloud console provisioned through xcloud.hpp, then the WebRTC session of
// libxcstream (PSBox's stream code, C API). Video: H.264 Annex-B access units -> FFmpeg (slice threads, low delay) ->
// RGBA (swscale) -> the main thread uploads it (same path as Moonlight). Audio: Opus 48 kHz stereo -> StreamRing (mixer
// stream 1 while playing). Input: the DualSense as an Xbox pad, sent when it changes (and 4 times a second).
#pragma once
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <opus/opus.h>
#include <xcstream.h>
#include <gfnstream.h> // v10.02: GeForce NOW
}
#include "audio/stream_ring.hpp"
#include "psplay/xcloud.hpp"

namespace psplay
{
class XcloudStream
{
  public:
    enum State { idle = 0, connecting = 1, streaming = 2, failed = 3, ended = 4 };
    static XcloudStream &get() { static XcloudStream s; return s; }
    hui::audio::StreamRing &ring() { return ring_; }
    int state() const { return state_.load(); }
    std::string message() const { std::lock_guard<std::mutex> lk(mx_); return msg_; }
    std::string phase() const { std::lock_guard<std::mutex> lk(mx_); return phase_; }

    void start(const std::string &title_id, const std::string &resolution)
    {
        stop();
        set_msg("");
        set_phase(L("Signing in to Xbox"));
        state_.store(connecting);
        th_ = std::thread([this, title_id, resolution] {
            log::thread_enter("xcloud_stream");
            xcs_set_log([](int level, const char *line) {
                if (level >= 3) PPL_E("xcstream", "%s", line);
                else if (level == 2) PPL_W("xcstream", "%s", line);
                else PPL_I("xcstream", "%s", line);
            });
            std::string err;
            if (!ms::xc::login(err)) return fail(err);
            set_phase(L("Starting a console in the cloud (there may be a queue)"));
            std::string surl;
            err = ms::xc::provision_session(title_id, true, &surl);
            if (!err.empty()) return fail(err);
            surl_ = surl;
            set_phase(L("Connecting the stream"));
            xcs_config c{};
            c.session_url = surl_.c_str();
            c.http = &XcloudStream::http;
            c.video = &XcloudStream::on_video;
            c.audio = &XcloudStream::on_audio;
            c.closed = &XcloudStream::on_closed;
            c.user = this;
            c.resolution = resolution.empty() ? "1080" : resolution.c_str();
            c.max_bitrate = 25000000;
            if (!open_decoders()) return fail("video decoder not available");
            xcs_session *s = xcs_create(&c);
            if (!s) return fail("stream session not created");
            { std::lock_guard<std::mutex> lk(smx_); sess_ = s; }
            char e[300] = "";
            if (!xcs_start(s, e, sizeof e)) return fail(e[0] ? e : "the stream did not connect");
            PPL_I("xcloud", "streaming %s", title_id.c_str());
            state_.store(streaming);
            while (!quit_.load() && state_.load() == streaming) // keepalives and periodic key frames
            {
                for (int i = 0; i < 10 && !quit_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::lock_guard<std::mutex> lk(smx_);
                if (sess_) xcs_tick(sess_);
            }
        });
    }
    // v10.02: GeForce NOW on the same pipeline (decoders, audio ring, frames, pad) - libgfnstream instead of libxcstream
    void start_gfn(const std::string &signaling, const std::string &session_id, const std::string &media_ip, int media_port,
                   const std::string &device)
    {
        stop();
        set_msg("");
        set_phase(L("Connecting to GeForce NOW"));
        state_.store(connecting);
        th_ = std::thread([this, signaling, session_id, media_ip, media_port, device] {
            log::thread_enter("gfn_stream");
            gfns_set_log([](int level, const char *line) {
                if (level >= 2) PPL_W("gfnstream", "%s", line);
                else PPL_I("gfnstream", "%s", line);
            });
            gfns_config c{};
            c.signaling_url = signaling.c_str();
            c.session_id = session_id.c_str();
            c.media_ip = media_ip.c_str();
            c.media_port = media_port;
            c.device_id = device.c_str();
            c.max_bitrate_kbps = 25000;
            c.video = &XcloudStream::on_video;
            c.audio = &XcloudStream::on_audio;
            c.closed = &XcloudStream::on_closed;
            c.user = this;
            if (!open_decoders()) return fail("video decoder not available");
            gfns_session *s = gfns_create(&c);
            if (!s) return fail("stream session not created");
            { std::lock_guard<std::mutex> lk(smx_); gfn_ = s; }
            char e[300] = "";
            if (!gfns_start(s, e, sizeof e)) return fail(e[0] ? e : "the stream did not connect");
            PPL_I("gfn", "streaming session %s", session_id.c_str());
            state_.store(streaming);
            while (!quit_.load() && state_.load() == streaming)
            {
                for (int i = 0; i < 10 && !quit_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::lock_guard<std::mutex> lk(smx_);
                if (gfn_ && gfns_failed(gfn_)) break;
            }
        });
    }
    void stop()
    {
        quit_.store(true);
        if (th_.joinable()) th_.join();
        {
            std::lock_guard<std::mutex> lk(smx_);
            if (sess_) { xcs_destroy(sess_); sess_ = nullptr; }
            if (gfn_) { gfns_destroy(gfn_); gfn_ = nullptr; }
        }
        if (!surl_.empty()) { ms::xc::stop_session(surl_); surl_.clear(); } // free the cloud console at once
        close_decoders();
        quit_.store(false);
        if (state_.load() != failed) state_.store(idle);
    }
    bool take_frame(std::vector<std::uint8_t> &rgba, int &w, int &h)
    {
        std::lock_guard<std::mutex> lk(fmx_);
        if (seq_ == taken_ || front_.empty()) return false;
        taken_ = seq_; rgba = front_; w = fw_; h = fh_;
        return true;
    }
    void pad(const xcs_gamepad &g)
    {
        std::lock_guard<std::mutex> lk(smx_);
        if (sess_ && state_.load() == streaming) xcs_gamepad_send(sess_, &g);
        if (gfn_ && state_.load() == streaming) // XInput layout for GeForce NOW
        {
            static const struct { uint16_t x, xi; } kMap[] = {{XCS_UP, 0x0001}, {XCS_DOWN, 0x0002}, {XCS_LEFT, 0x0004}, {XCS_RIGHT, 0x0008},
                {XCS_MENU, 0x0010}, {XCS_VIEW, 0x0020}, {XCS_LS, 0x0040}, {XCS_RS, 0x0080}, {XCS_LB, 0x0100}, {XCS_RB, 0x0200},
                {XCS_NEXUS, 0x0400}, {XCS_A, 0x1000}, {XCS_B, 0x2000}, {XCS_X, 0x4000}, {XCS_Y, 0x8000}};
            gfns_gamepad p{};
            for (const auto &m : kMap) if (g.buttons & m.x) p.buttons |= m.xi;
            auto ax = [](float v) { return static_cast<int16_t>(std::max(-32767.0f, std::min(32767.0f, v * 32767.0f))); };
            p.lx = ax(g.left_x); p.ly = ax(g.left_y); p.rx = ax(g.right_x); p.ry = ax(g.right_y);
            p.left_trigger = static_cast<uint8_t>(std::max(0.0f, std::min(1.0f, g.left_trigger)) * 255.0f);
            p.right_trigger = static_cast<uint8_t>(std::max(0.0f, std::min(1.0f, g.right_trigger)) * 255.0f);
            gfns_gamepad_send(gfn_, &p);
        }
    }
    int rtt() { std::lock_guard<std::mutex> lk(smx_); return sess_ ? xcs_rtt_ms(sess_) : -1; }

  private:
    void set_msg(const std::string &m) { std::lock_guard<std::mutex> lk(mx_); msg_ = m; }
    void set_phase(const std::string &m) { std::lock_guard<std::mutex> lk(mx_); phase_ = m; }
    void fail(const std::string &e)
    {
        PPL_W("xcloud", "stream: %s", e.c_str());
        set_msg(e);
        state_.store(failed);
    }
    // HTTP for the SDP / ICE exchange: PS Play's HTTPS stack with the xCloud headers
    static int http(void *, const char *method, const char *url, const char *body, char **resp, size_t *resp_len)
    {
        std::string out;
        const int st = api_req(method, url, ms::xc::gs_headers(), body ? body : "", out, 1 << 20);
        *resp = static_cast<char *>(std::malloc(out.size() + 1));
        if (*resp) { std::memcpy(*resp, out.data(), out.size()); (*resp)[out.size()] = 0; }
        *resp_len = out.size();
        return st;
    }
    static void on_closed(void *u, const char *reason, int recoverable)
    {
        auto *s = static_cast<XcloudStream *>(u);
        s->set_msg(std::string(reason ? reason : "") + (recoverable ? L(" (connection lost)") : ""));
        s->state_.store(ended);
    }
    bool open_decoders()
    {
        const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264);
        vc_ = c ? avcodec_alloc_context3(c) : nullptr;
        if (!vc_) return false;
        vc_->thread_count = 4;
        vc_->thread_type = FF_THREAD_SLICE; // slices, not frames: no extra latency
        vc_->flags |= AV_CODEC_FLAG_LOW_DELAY;
        vc_->flags2 |= AV_CODEC_FLAG2_FAST;
        if (avcodec_open2(vc_, c, nullptr) < 0) { avcodec_free_context(&vc_); return false; }
        vf_ = av_frame_alloc();
        vp_ = av_packet_alloc();
        int e = 0;
        od_ = opus_decoder_create(48000, 2, &e);
        pcm_.assign(5760 * 2, 0.0f);
        return true;
    }
    void close_decoders()
    {
        std::lock_guard<std::mutex> lk(dmx_);
        if (sws_) { sws_freeContext(sws_); sws_ = nullptr; }
        av_frame_free(&vf_);
        av_packet_free(&vp_);
        if (vc_) avcodec_free_context(&vc_);
        if (od_) { opus_decoder_destroy(od_); od_ = nullptr; }
    }
    static void on_video(void *u, const uint8_t *data, size_t len, uint32_t)
    {
        auto &s = *static_cast<XcloudStream *>(u);
        std::lock_guard<std::mutex> dl(s.dmx_);
        if (!s.vc_) return;
        s.au_.resize(len + AV_INPUT_BUFFER_PADDING_SIZE);
        std::memcpy(s.au_.data(), data, len);
        std::memset(s.au_.data() + len, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        s.vp_->data = s.au_.data();
        s.vp_->size = static_cast<int>(len);
        if (avcodec_send_packet(s.vc_, s.vp_) < 0) return;
        while (avcodec_receive_frame(s.vc_, s.vf_) == 0)
        {
            const int w = s.vf_->width, h = s.vf_->height;
            s.sws_ = sws_getCachedContext(s.sws_, w, h, static_cast<AVPixelFormat>(s.vf_->format), w, h, AV_PIX_FMT_RGBA, SWS_POINT, nullptr, nullptr, nullptr);
            if (!s.sws_) continue;
            s.back_.resize(static_cast<std::size_t>(w) * h * 4);
            uint8_t *dst[1] = {s.back_.data()};
            int ls[1] = {w * 4};
            sws_scale(s.sws_, s.vf_->data, s.vf_->linesize, 0, h, dst, ls);
            std::lock_guard<std::mutex> lk(s.fmx_);
            s.front_.swap(s.back_);
            s.fw_ = w;
            s.fh_ = h;
            ++s.seq_;
        }
    }
    static void on_audio(void *u, const uint8_t *data, size_t len, uint32_t)
    {
        auto &s = *static_cast<XcloudStream *>(u);
        std::lock_guard<std::mutex> dl(s.dmx_);
        if (!s.od_) return;
        const int n = opus_decode_float(s.od_, data, static_cast<opus_int32>(len), s.pcm_.data(), 5760, 0);
        if (n <= 0 || s.ring_.space() < static_cast<std::size_t>(n)) return; // behind: drop, keep latency low
        s.ring_.write(s.pcm_.data(), static_cast<std::size_t>(n));
    }

    std::thread th_;
    std::atomic<int> state_{idle};
    std::atomic<bool> quit_{false};
    mutable std::mutex mx_;
    std::string msg_, phase_, surl_;
    std::mutex smx_, dmx_, fmx_;
    xcs_session *sess_ = nullptr;
    gfns_session *gfn_ = nullptr; // v10.02: GeForce NOW
    AVCodecContext *vc_ = nullptr;
    AVFrame *vf_ = nullptr;
    AVPacket *vp_ = nullptr;
    SwsContext *sws_ = nullptr;
    std::vector<std::uint8_t> au_, back_, front_;
    int fw_ = 0, fh_ = 0;
    unsigned seq_ = 0, taken_ = 0;
    OpusDecoder *od_ = nullptr;
    std::vector<float> pcm_;
    hui::audio::StreamRing ring_{1u << 14};
};
} // namespace psplay
