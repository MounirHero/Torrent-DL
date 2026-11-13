// v8.60: Moonlight streaming session (moonlight-common-c). Video: H.264 Annex-B units -> FFmpeg (slice threads,
// low delay) -> RGBA (swscale) -> the main thread uploads it. Audio: Opus multistream -> 48 kHz stereo float ->
// StreamRing (attached to mixer stream 1 while streaming). Input: the pad state, sent when it changes.
// moonlight-common-c callbacks are plain C functions without a context, so the session is a single instance.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <opus/opus_multistream.h>
#include "moonlight/Limelight.h"
}
#include "audio/stream_ring.hpp"

namespace psplay
{
class MoonlightStream
{
  public:
    enum State { idle = 0, connecting = 1, streaming = 2, failed = 3, ended = 4 };
    static MoonlightStream &get() { static MoonlightStream s; return s; }
    hui::audio::StreamRing &ring() { return ring_; }
    int state() const { return state_.load(); }
    std::string message() const { std::lock_guard<std::mutex> lk(mx_); return msg_; }
    void (*log_sink)(const char *) = nullptr;

    void start(const std::string &addr, const std::string &appver, const std::string &gfever, const std::string &rtsp,
               int codec_support, int w, int h, int fps, int kbps, const unsigned char key[16], int keyid)
    {
        stop();
        addr_ = addr; appver_ = appver; gfever_ = gfever; rtsp_ = rtsp;
        set_msg("");
        state_.store(connecting);
        th_ = std::thread([=] {
            SERVER_INFORMATION si; LiInitializeServerInformation(&si);
            si.address = addr_.c_str(); si.serverInfoAppVersion = appver_.c_str();
            si.serverInfoGfeVersion = gfever_.c_str(); si.rtspSessionUrl = rtsp_.empty() ? nullptr : rtsp_.c_str();
            si.serverCodecModeSupport = codec_support;
            STREAM_CONFIGURATION sc; LiInitializeStreamConfiguration(&sc);
            sc.width = w; sc.height = h; sc.fps = fps; sc.bitrate = kbps; sc.packetSize = 1392;
            sc.streamingRemotely = STREAM_CFG_AUTO; sc.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
            sc.supportedVideoFormats = VIDEO_FORMAT_H264; sc.clientRefreshRateX100 = fps * 100;
            sc.encryptionFlags = ENCFLG_ALL;
            std::memcpy(sc.remoteInputAesKey, key, 16);
            std::memset(sc.remoteInputAesIv, 0, 16);
            const unsigned int be = ((unsigned)keyid >> 24 & 0xff) | ((unsigned)keyid >> 8 & 0xff00) | ((unsigned)keyid << 8 & 0xff0000) | ((unsigned)keyid << 24);
            std::memcpy(sc.remoteInputAesIv, &be, 4); // rikeyid, big-endian, as the launch request
            CONNECTION_LISTENER_CALLBACKS cl; LiInitializeConnectionCallbacks(&cl);
            cl.stageFailed = on_stage_failed; cl.connectionStarted = on_started; cl.connectionTerminated = on_terminated;
            cl.logMessage = on_log;
            DECODER_RENDERER_CALLBACKS dr; LiInitializeVideoCallbacks(&dr);
            dr.setup = v_setup; dr.cleanup = v_cleanup; dr.submitDecodeUnit = v_submit; dr.capabilities = CAPABILITY_DIRECT_SUBMIT;
            AUDIO_RENDERER_CALLBACKS ar; LiInitializeAudioCallbacks(&ar);
            ar.init = a_init; ar.cleanup = a_cleanup; ar.decodeAndPlaySample = a_play; ar.capabilities = CAPABILITY_DIRECT_SUBMIT;
            const int rc = LiStartConnection(&si, &sc, &cl, &dr, &ar, nullptr, 0, nullptr, 0);
            if (rc != 0)
            {
                if (message().empty()) set_msg("the connection to the PC failed (" + std::to_string(rc) + ")");
                state_.store(failed);
                return;
            }
            started_.store(true);
            while (!quit_.load() && state_.load() == streaming) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            LiStopConnection();
            started_.store(false);
            if (state_.load() == streaming) state_.store(ended);
        });
    }
    void stop()
    {
        quit_.store(true);
        if (th_.joinable()) th_.join();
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
    void pad(int buttons, unsigned char lt, unsigned char rt, short lx, short ly, short rx, short ry)
    {
        if (state_.load() == streaming) LiSendControllerEvent(buttons, lt, rt, lx, ly, rx, ry);
    }

  private:
    void set_msg(const std::string &m) { std::lock_guard<std::mutex> lk(mx_); msg_ = m; }
    static void on_log(const char *fmt, ...)
    {
        char b[512]; va_list ap; va_start(ap, fmt); std::vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
        std::size_t n = std::strlen(b); while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) b[--n] = 0;
        if (get().log_sink) get().log_sink(b);
    }
    static void on_stage_failed(int stage, int code)
    {
        get().set_msg(std::string("step \"") + LiGetStageName(stage) + "\" failed (" + std::to_string(code) + ")");
    }
    static void on_started() { get().state_.store(streaming); }
    static void on_terminated(int code)
    {
        get().set_msg(code == 0 ? "the PC ended the session" : "connection lost (" + std::to_string(code) + ")");
        get().state_.store(ended);
    }
    // ---- video ----
    static int v_setup(int fmt, int w, int h, int, void *, int)
    {
        MoonlightStream &s = get();
        if (!(fmt & VIDEO_FORMAT_H264)) { s.set_msg("the PC chose a video format PS Play does not decode yet"); return -1; }
        const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264);
        s.vc_ = c ? avcodec_alloc_context3(c) : nullptr;
        if (!s.vc_) return -1;
        s.vc_->thread_count = 4;
        s.vc_->thread_type = FF_THREAD_SLICE;   // slices, not frames: no extra latency
        s.vc_->flags |= AV_CODEC_FLAG_LOW_DELAY;
        s.vc_->flags2 |= AV_CODEC_FLAG2_FAST;
        if (avcodec_open2(s.vc_, c, nullptr) < 0) { avcodec_free_context(&s.vc_); return -1; }
        s.vf_ = av_frame_alloc(); s.vp_ = av_packet_alloc();
        s.fw_ = w; s.fh_ = h;
        return 0;
    }
    static void v_cleanup()
    {
        MoonlightStream &s = get();
        if (s.sws_) { sws_freeContext(s.sws_); s.sws_ = nullptr; }
        av_frame_free(&s.vf_); av_packet_free(&s.vp_);
        if (s.vc_) avcodec_free_context(&s.vc_);
    }
    static int v_submit(PDECODE_UNIT du)
    {
        MoonlightStream &s = get();
        if (!s.vc_) return DR_OK;
        s.au_.resize(static_cast<std::size_t>(du->fullLength) + AV_INPUT_BUFFER_PADDING_SIZE);
        std::size_t o = 0;
        for (PLENTRY e = du->bufferList; e; e = e->next) { std::memcpy(s.au_.data() + o, e->data, static_cast<std::size_t>(e->length)); o += static_cast<std::size_t>(e->length); }
        std::memset(s.au_.data() + o, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        s.vp_->data = s.au_.data(); s.vp_->size = static_cast<int>(o);
        if (avcodec_send_packet(s.vc_, s.vp_) < 0) return DR_NEED_IDR;
        while (avcodec_receive_frame(s.vc_, s.vf_) == 0)
        {
            const int w = s.vf_->width, h = s.vf_->height;
            s.sws_ = sws_getCachedContext(s.sws_, w, h, static_cast<AVPixelFormat>(s.vf_->format), w, h, AV_PIX_FMT_RGBA, SWS_POINT, nullptr, nullptr, nullptr);
            if (!s.sws_) continue;
            s.back_.resize(static_cast<std::size_t>(w) * h * 4);
            uint8_t *dst[1] = {s.back_.data()}; int ls[1] = {w * 4};
            sws_scale(s.sws_, s.vf_->data, s.vf_->linesize, 0, h, dst, ls);
            std::lock_guard<std::mutex> lk(s.fmx_);
            s.front_.swap(s.back_); s.fw_ = w; s.fh_ = h; ++s.seq_;
        }
        return DR_OK;
    }
    // ---- audio ----
    static int a_init(int, const POPUS_MULTISTREAM_CONFIGURATION oc, void *, int)
    {
        MoonlightStream &s = get();
        int e = 0;
        s.od_ = opus_multistream_decoder_create(oc->sampleRate, oc->channelCount, oc->streams, oc->coupledStreams, oc->mapping, &e);
        s.och_ = oc->channelCount; s.ospf_ = oc->samplesPerFrame;
        s.pcm_.assign(static_cast<std::size_t>(oc->samplesPerFrame) * oc->channelCount, 0.0f);
        return s.od_ && e == OPUS_OK ? 0 : -1;
    }
    static void a_cleanup()
    {
        MoonlightStream &s = get();
        if (s.od_) { opus_multistream_decoder_destroy(s.od_); s.od_ = nullptr; }
    }
    static void a_play(char *data, int len)
    {
        MoonlightStream &s = get();
        if (!s.od_) return;
        const int n = opus_multistream_decode_float(s.od_, reinterpret_cast<const unsigned char *>(data), len, s.pcm_.data(), s.ospf_, 0);
        if (n <= 0 || s.och_ != 2) return;
        if (s.ring_.space() < static_cast<std::size_t>(n)) return; // falling behind: drop, keep latency low
        s.ring_.write(s.pcm_.data(), static_cast<std::size_t>(n));
    }

    std::string addr_, appver_, gfever_, rtsp_;
    std::thread th_;
    std::atomic<int> state_{idle};
    std::atomic<bool> quit_{false}, started_{false};
    mutable std::mutex mx_;
    std::string msg_;
    AVCodecContext *vc_ = nullptr; AVFrame *vf_ = nullptr; AVPacket *vp_ = nullptr; SwsContext *sws_ = nullptr;
    std::vector<std::uint8_t> au_, back_, front_;
    std::mutex fmx_;
    int fw_ = 0, fh_ = 0; unsigned seq_ = 0, taken_ = 0;
    OpusMSDecoder *od_ = nullptr; int och_ = 2, ospf_ = 240;
    std::vector<float> pcm_;
    hui::audio::StreamRing ring_{1u << 14}; // ~0.34 s: low latency
};
} // namespace psplay
