// v8.61: subtitles generated from a video's audio with Whisper (whisper.cpp + ggml, CPU, AVX2).
// Runs AHEAD of playback: its own FFmpeg reader decodes the audio from the current position, 16 kHz mono,
// in 30 s blocks transcribed on 6 threads (2 left to the player). It keeps ~2 minutes ahead, then waits;
// a seek outside the transcribed part restarts it there. The language is detected on the first block and
// then kept (short or quiet blocks are easily misdetected - a 1.6 s Italian phrase came out "Vietnamese").
// Model: the first *.bin in /data/ps_play/whisper (ggml-base.bin recommended).
#pragma once
#include "psplay/whisper_mem.hpp" // v8.99
#include <atomic>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
}
#include "whisper/whisper.h"

namespace psplay
{
class WhisperSubs
{
  public:
    struct Seg { double t0, t1; std::string text; };
    explicit WhisperSubs(std::string model_dir) : dir_(std::move(model_dir)) {}
    ~WhisperSubs() { stop(); if (ctx_) whisper_free(ctx_); }
    std::string model_path() const
    {
        std::string best;
        if (DIR *d = ::opendir(dir_.c_str()))
        {
            while (dirent *e = ::readdir(d))
            {
                const std::string n = e->d_name;
                if (n.size() > 4 && n.compare(n.size() - 4, 4, ".bin") == 0 && (best.empty() || n.find("base") != std::string::npos)) best = n;
            }
            ::closedir(d);
        }
        if (!best.empty()) return dir_ + "/" + best;
        // v9.84: the model PS Play ships in its assets (appassets/whisper/ggml-tiny.bin)
        const std::string shipped = std::string(psplay::dp("/data/ps_play/appassets/whisper")) + "/ggml-tiny.bin";
        struct stat st {};
        return ::stat(shipped.c_str(), &st) == 0 && st.st_size > 0 ? shipped : std::string();
    }
    const std::string &media() const { return media_; }
    // v9.89: auto-subtitles only for LOCAL files. On a YouTube/stream URL, Whisper opened a SECOND network stream to the
    // same source to read its audio - doubling the network buffers and running the app out of memory right after the first
    // frame (the SIGABRT crashes in the user's log: every one came one frame after a youtube: video started).
    static bool is_local(const std::string &m)
    {
        return !m.empty() && m[0] == '/' && m.rfind("http", 0) != 0;
    }
    void start(const std::string &media, double from)
    {
        if (!is_local(media)) { media_.clear(); set_status("stream: auto-subtitles are for local files"); return; }
        stop();
        media_ = media;
        { std::lock_guard<std::mutex> lk(mx_); segs_.clear(); status_ = "loading"; lang_.clear(); }
        done_from_.store(from); done_to_.store(from); pos_.store(from);
        quit_.store(false);
        th_ = std::thread([this, from] { run(from); });
    }
    void stop()
    {
        quit_.store(true);
        if (th_.joinable()) th_.join();
        media_.clear();
    }
    void set_position(double t) { pos_.store(t); }
    // true if the position left the transcribed part (the caller restarts there)
    bool out_of_range(double t) const { return t < done_from_.load() - 1.0 || t > done_to_.load() + 45.0; }
    std::string text_at(double t) const
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const Seg &s : segs_) if (t >= s.t0 && t <= s.t1) return s.text;
        return "";
    }
    std::string status() const { std::lock_guard<std::mutex> lk(mx_); return status_; }
    void (*log_sink)(const char *) = nullptr;

  private:
    void set_status(const std::string &s) { std::lock_guard<std::mutex> lk(mx_); status_ = s; }
    bool ensure_model()
    {
        if (ctx_) return true;
        const std::string p = model_path();
        if (p.empty()) { set_status("no model"); return false; }
        std::string why; // v8.99: ggml aborts the app on a failed allocation
        if (!psplay::whisper_memory_ok(p, why)) { set_status(why); return false; }
        whisper_context_params cp = whisper_context_default_params();
        cp.use_gpu = false;
        ctx_ = whisper_init_from_file_with_params(p.c_str(), cp);
        if (!ctx_) { set_status("model not loaded"); return false; }
        return true;
    }
    void transcribe(const std::vector<float> &pcm, double t0)
    {
        whisper_full_params wp = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        wp.n_threads = 6;
        wp.print_progress = wp.print_realtime = wp.print_timestamps = wp.print_special = false;
        wp.language = lang_.empty() ? "auto" : lang_.c_str();
        wp.suppress_blank = true;
        // v9.98: stop() joins this thread - without an abort it waited for the whole block to be transcribed (log: the
        // main thread frozen 7.7 s when the next song started on the Music page)
        wp.abort_callback = [](void *d) { return static_cast<std::atomic<bool> *>(d)->load(); };
        wp.abort_callback_user_data = &quit_;
        if (whisper_full(ctx_, wp, pcm.data(), static_cast<int>(pcm.size())) != 0) return;
        if (quit_.load()) return;
        if (lang_.empty()) lang_ = whisper_lang_str(whisper_full_lang_id(ctx_)); // keep it for the next blocks
        std::vector<Seg> add;
        for (int k = 0; k < whisper_full_n_segments(ctx_); ++k)
        {
            std::string tx = whisper_full_get_segment_text(ctx_, k);
            while (!tx.empty() && tx.front() == ' ') tx.erase(0, 1);
            if (tx.empty() || tx[0] == '[' || tx[0] == '(') continue; // [Music], (applause)...
            add.push_back({t0 + whisper_full_get_segment_t0(ctx_, k) / 100.0, t0 + whisper_full_get_segment_t1(ctx_, k) / 100.0, tx});
        }
        std::lock_guard<std::mutex> lk(mx_);
        segs_.insert(segs_.end(), add.begin(), add.end());
        status_ = "ok " + lang_;
    }
    void run(double from)
    {
        if (!ensure_model()) return;
        AVFormatContext *fc = nullptr;
        if (avformat_open_input(&fc, media_.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(fc, nullptr) < 0)
        { set_status("cannot read the audio"); if (fc) avformat_close_input(&fc); return; }
        const int si = av_find_best_stream(fc, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        const AVCodec *dec = si >= 0 ? avcodec_find_decoder(fc->streams[si]->codecpar->codec_id) : nullptr;
        AVCodecContext *cc = dec ? avcodec_alloc_context3(dec) : nullptr;
        if (!cc || avcodec_parameters_to_context(cc, fc->streams[si]->codecpar) < 0 || avcodec_open2(cc, dec, nullptr) < 0)
        { set_status("no audio track"); if (cc) avcodec_free_context(&cc); avformat_close_input(&fc); return; }
        if (from > 1.0) av_seek_frame(fc, -1, static_cast<int64_t>(from * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
        SwrContext *swr = nullptr;
        AVChannelLayout mono; av_channel_layout_default(&mono, 1);
        swr_alloc_set_opts2(&swr, &mono, AV_SAMPLE_FMT_FLT, 16000, &cc->ch_layout, cc->sample_fmt, cc->sample_rate, 0, nullptr);
        if (!swr || swr_init(swr) < 0) { set_status("audio conversion failed"); avcodec_free_context(&cc); avformat_close_input(&fc); return; }
        set_status("working");
        AVPacket *pk = av_packet_alloc(); AVFrame *fr = av_frame_alloc();
        const AVRational tb = fc->streams[si]->time_base;
        std::vector<float> buf;
        double chunk_t0 = -1;
        bool eof = false;
        while (!quit_.load() && !eof)
        {
            if (done_to_.load() > pos_.load() + 120.0) { std::this_thread::sleep_for(std::chrono::milliseconds(200)); continue; } // far enough ahead
            if (av_read_frame(fc, pk) < 0) eof = true;
            else if (pk->stream_index == si && avcodec_send_packet(cc, pk) == 0)
            {
                while (avcodec_receive_frame(cc, fr) == 0)
                {
                    const double ts = fr->best_effort_timestamp != AV_NOPTS_VALUE ? fr->best_effort_timestamp * av_q2d(tb) : -1;
                    if (ts >= 0 && ts < from - 0.5) continue; // before the seek target
                    if (chunk_t0 < 0) chunk_t0 = ts >= 0 ? ts : from;
                    const int outn = swr_get_out_samples(swr, fr->nb_samples);
                    const std::size_t at = buf.size();
                    buf.resize(at + static_cast<std::size_t>(std::max(0, outn)));
                    uint8_t *o[1] = {reinterpret_cast<uint8_t *>(buf.data() + at)};
                    const int got = swr_convert(swr, o, outn, const_cast<const uint8_t **>(fr->extended_data), fr->nb_samples);
                    buf.resize(at + static_cast<std::size_t>(std::max(0, got)));
                }
            }
            if (!eof) av_packet_unref(pk);
            if (buf.size() >= 16000u * 30u || (eof && buf.size() > 16000u))
            {
                transcribe(buf, chunk_t0);
                done_to_.store(chunk_t0 + buf.size() / 16000.0);
                buf.clear();
                chunk_t0 = -1;
            }
        }
        av_frame_free(&fr); av_packet_free(&pk); swr_free(&swr);
        avcodec_free_context(&cc); avformat_close_input(&fc);
        if (!quit_.load()) set_status("finished");
    }
    std::string dir_, media_;
    whisper_context *ctx_ = nullptr;
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::atomic<double> pos_{0}, done_from_{0}, done_to_{0};
    mutable std::mutex mx_;
    std::vector<Seg> segs_;
    std::string status_, lang_;
};
} // namespace psplay
