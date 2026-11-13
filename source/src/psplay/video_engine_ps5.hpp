// PS Play Native GL v7.11 - motore di riproduzione, implementazione PS5 (ffmpeg).
// Vedi video_engine.hpp per il perche'. Thread:
//   demux  : legge i pacchetti, decodifica audio (-> ring del mixer) e sottotitoli,
//            accoda i pacchetti video, esegue seek e cambi traccia
//   video  : decodifica e converte in RGBA (fino a 1920x1080) in una coda di 3 fotogrammi
//   UI     : grab_video() consegna il fotogramma il cui pts e' arrivato al clock
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h> // v1.005: bitstream filter (mp4->Annex-B) for HW decode
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include "ppcore/pp_clock.h"
}

#include "audio/stream_ring.hpp"
#include "psplay/net.hpp" // redact_url
#include <cmath>
#include "psplay/plog.hpp"
#include "psplay/readahead.hpp"
#include "psplay/time_stretch.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstring>
#include "audio/bt_route.hpp" // v9.74
#include <deque>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

#include "psplay/curl_io.hpp" // v9.52
#include "psplay/pp_hwdec.hpp" // v1.005: sceVideodec2 HW decode (ProsperoWeb port)
namespace psplay
{

class VideoPlayer
{
  public:
    void set_light(bool v) { light_.store(v); } // v9.68
    long long rx_total() const { return rx_total_.load(); } // v9.76
    static constexpr int kMaxW = 1920, kMaxH = 1080;
    static constexpr std::size_t kAudioFill = 12000;   // ~0.25 s di audio nel ring
    static constexpr double kOutLatency = 0.045;        // mixer + uscita audio stimati
    static constexpr std::size_t kMaxFrames = 16; // v9.98: was 10       // fotogrammi convertiti in coda (v7.39: era 3; v9.69: 10 - decode bursts)
    static constexpr std::size_t kMaxVideoPackets = 360;

    ~VideoPlayer()
    {
        close();
    }

    // start_at: posizione iniziale in secondi (riprendi). Ritorna false solo per errori
    // immediati; altrimenti l'apertura prosegue in background (opening()).
    bool open(const std::string &url, double start_at = 0.0, bool wait = true) // v9.25: wait=false never blocks the caller
    {
        close();
        // v1.005: hardware decode toggle - OFF unless the config file holds "1" (build 32: opt-in)
        hw_enabled_ = false;
        if (FILE *hf = std::fopen(psplay::dp("/data/ps_play/config/hwdec.txt"), "rb")) {
            int v = 0; if (std::fscanf(hf, "%d", &v) == 1) hw_enabled_ = v != 0;
            std::fclose(hf);
        }
        url_ = url;
        set_error("");
        stop_ = false;
        opened_ = false;
        failed_ = false;
        opening_ = true;
        eof_ = false;
        paused_ = false;
        start_at_ = start_at;
        seek_req_ = -1.0;
        sel_audio_req_ = INT_MIN;
        sel_sub_req_ = INT_MIN;
        audio_end_pts_ = -1.0;
        audio_started_ = false;
        presented_any_ = false;
        force_wall_ = false; // v9.96
        stall_clk_ = -1e9;
        wall_started_ = false;
        shown_pts_ = start_at;
        {
            std::lock_guard<std::mutex> lk(sub_mu_);
            cues_.clear();
            ext_cues_.clear();
            ext_source_.clear();
            audio_tracks_.clear();
            sub_tracks_.clear();
        }
        const std::string shown = redact_url(url);
        ::psplay::log::set_ctx(::psplay::log::Ctx::media, shown);
        PPL_I("video", "apertura %s%s", shown.c_str(), start_at > 0 ? " (ripresa)" : "");
        t_open_ms_ = ::psplay::log::now_ms();
        if (!spawn_worker("video_demux", &VideoPlayer::demux_main, this))
        {
            set_error("thread not created");
            opening_ = false;
            return false;
        }
        thread_on_ = true;
        // errori immediati (DNS, file mancante) restano sincroni per i chiamanti
        for (int i = 0; wait && i < 150 && !opened_ && !failed_; ++i)
            usleep(10000);
        if (failed_)
        {
            close();
            return false;
        }
        if (!opened_)
            PPL_I("video", "apertura in corso in background");
        return true;
    }

    void close()
    {
        if (!thread_on_)
            return;
        stop_ = true;
        vq_cv_.notify_all();
        fq_cv_.notify_all();
        while (!demux_done_.load())
            usleep(5000);
        demux_done_ = false;
        thread_on_ = false;
        opened_ = false;
        opening_ = false;
        clear_frames();
        spill_clear(); // v9.73
        ring_.drain();
    }

    bool active() const
    {
        return opened_ || opening_;
    }
    bool opening() const
    {
        return opening_ && !opened_;
    }
    bool eof() const
    {
        return eof_;
    }

    void set_paused(bool p)
    {
        std::lock_guard<std::mutex> lk(fq_mu_);
        if (p && !paused_)
        {
            paused_clock_ = clock_locked();
            if (paused_clock_ < 0)
                paused_clock_ = shown_pts_;
            paused_ = true;
            ring_.drain(); // il mixer smette subito di suonare
            if (wall_started_)
                pp_clock_pause(&wall_);
        }
        else if (!p && paused_)
        {
            paused_ = false;
            if (wall_started_)
                pp_clock_resume(&wall_);
            if (audio_started_)
            {
                // l'audio riparte da dove era il decoder: il clock riprende da li'
                audio_end_pts_ = paused_clock_ + kOutLatency;
            }
        }
    }
    bool paused() const
    {
        return paused_;
    }
    // v7.31: 0 SDR, 1 HDR10 (PQ), 2 HLG
    int hdr_transfer() const
    {
        return hdr_trc_;
    }

    std::string error() const
    {
        std::lock_guard<std::mutex> lk(err_mu_);
        return error_;
    }

    // Chiamare una volta per frame dal thread UI: true se c'e' un fotogramma nuovo.
    // v1.004: the frame that is due now (A/V clock, late drops, stats) - shared by grab_video and grab_video_with
    bool pop_due_frame(AVFrame *&out)
    {
        std::unique_lock<std::mutex> lk(fq_mu_);
        if (fq_.empty())
            return false;
        const double clk = clock_smooth_locked(); // v7.39: orologio levigato
        bool take = false;
        if (clk < 0.0)
        {
            // niente clock ancora (audio non partito): mostra il primo fotogramma e
            // senza audio fa partire il clock di parete (pp_clock dell'ELF)
            if (!presented_any_)
            {
                take = true;
                if (!has_audio_)
                {
                    pp_clock_init(&wall_, 80000, 40000);
                    pp_clock_start(&wall_, static_cast<int64_t>(fq_.front().pts * 1e6));
                    wall_started_ = true;
                }
            }
            else if (has_audio_ && !wall_started_ &&
                     std::chrono::steady_clock::now() - first_present_t_ > std::chrono::milliseconds(2500))
            {
                // v9.70: the audio never started (v9.69 log: pixeldrain film = first frame only): play with the wall clock and say why
                PPL_W("video", "audio non partito dopo 2.5 s (pacchetti %d, frame %d, errori %d, ring %zu): uso l'orologio di parete",
                      a_pkts_.load(), a_frames_.load(), a_errs_.load(), static_cast<std::size_t>(ring_.available()));
                pp_clock_init(&wall_, 80000, 40000);
                pp_clock_start(&wall_, static_cast<int64_t>(fq_.front().pts * 1e6));
                wall_started_ = true;
            }
        }
        else
        {
            if (has_audio_ && !force_wall_ && !paused_ && presented_any_)
            {
                const auto now = std::chrono::steady_clock::now();
                const bool waiting = fq_.front().pts > clk + 0.020;
                const bool moved = clk - stall_clk_ > 0.010 || clk < stall_clk_ - 0.5;
                if (!waiting || moved) { stall_clk_ = clk; stall_since_ = now; }
                else if (now - stall_since_ > std::chrono::milliseconds(1500))
                {
                    PPL_W("video", "picture waiting 1.5 s on the audio clock: clock %.3f s, next frame %.3f s (ahead %.2f s), audio end %.3f s, "
                                   "audio queued %zu, started %d, packets %d, frames %d, errors %d - switching to the wall clock",
                          clk, fq_.front().pts, fq_.front().pts - clk, static_cast<double>(audio_end_pts_), static_cast<std::size_t>(ring_.available()),
                          audio_started_ ? 1 : 0, a_pkts_.load(), a_frames_.load(), a_errs_.load());
                    pp_clock_init(&wall_, 80000, 40000);
                    pp_clock_start(&wall_, static_cast<int64_t>(fq_.front().pts * 1e6));
                    wall_started_ = true;
                    force_wall_ = true;
                    sm_valid_ = false;
                    return false; // the next call uses the wall clock
                }
            }
            // v9.69: drop only frames really behind (next one due > 25 ms ago): the v9.68 log counted 600+ drops in
            // ~80 s on a 1080p stream and 2-12 % on YouTube 720p - every small clock/decoder jitter dropped a frame
            while (fq_.size() > 1 && fq_[1].pts <= clk - 0.025)
            {
                av_frame_free(&fq_.front().frame); // in ritardo: si salta
                fq_.pop_front();
                ++late_drops_;
            }
            take = fq_.front().pts <= clk + 0.020;
        }
        if (!take)
            return false;
        Frame f = fq_.front();
        fq_.pop_front();
        if (!presented_any_) first_present_t_ = std::chrono::steady_clock::now(); // v9.70
        presented_any_ = true;
        if (++shown_n_ % 240 == 0) // v7.39: statistiche (~10 s a 24 fps)
        {
            const auto stat_now = std::chrono::steady_clock::now();
            const double stat_dt = stat_t_.time_since_epoch().count() ? std::chrono::duration<double>(stat_now - stat_t_).count() : 0.0;
            stat_t_ = stat_now;
            PPL_I("video", "riproduzione: %llu fotogrammi mostrati, %llu scartati in ritardo, coda %zu, copia fotogramma %.1f ms, dati %.1f Mbit/s, decodifica %.1f ms, salto frame %s (%d volte), ritardo video %.0f ms, audio in coda %.0f ms",
                  static_cast<unsigned long long>(shown_n_), static_cast<unsigned long long>(late_drops_.load()),
                  fq_.size(), static_cast<double>(copy_us_.exchange(0)) / 240.0 / 1000.0,
                  stat_dt > 0.1 ? static_cast<double>(rx_bytes_.exchange(0)) * 8e-6 / stat_dt : 0.0,
                  static_cast<double>(dec_us_.exchange(0)) / 240.0 / 1000.0, skipping_.load() ? "si" : "no", skip_n_.load(),
                  (clk - f.pts) * 1000.0, static_cast<double>(aspill_frames_.load()) / 48.0);
        }
        shown_pts_ = f.pts;
        lk.unlock();
        fq_cv_.notify_all();
        out = f.frame;
        return true;
    }
    bool grab_video(std::vector<unsigned char> &rgba, int &w, int &h)
    {
        Frame f;
        if (!pop_due_frame(f.frame)) return false;
        w = f.frame->width;
        h = f.frame->height;
        const auto copy_t0 = std::chrono::steady_clock::now(); // v9.70: cost of this copy on the UI thread
        rgba.resize(static_cast<std::size_t>(w) * h * 4);
        const std::size_t row = static_cast<std::size_t>(w) * 4;
        for (int y = 0; y < h; ++y)
            std::memcpy(rgba.data() + y * row, f.frame->data[0] + y * f.frame->linesize[0], row);
        copy_us_ += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - copy_t0).count();
        av_frame_free(&f.frame);
        fw_ = w;
        fh_ = h;
        return true;
    }

    // v1.004: no copies on the UI thread - the caller uploads straight from the decoder's buffer (GL_UNPACK_ROW_LENGTH)
    template <class Fn> bool grab_video_with(Fn &&fn)
    {
        Frame f;
        if (!pop_due_frame(f.frame)) return false;
        const int w = f.frame->width, h = f.frame->height;
        const auto t0 = std::chrono::steady_clock::now();
        fn(static_cast<const unsigned char *>(f.frame->data[0]), f.frame->linesize[0], w, h);
        copy_us_ += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        av_frame_free(&f.frame);
        fw_ = w;
        fh_ = h;
        return true;
    }

    void seek_rel(double sec)
    {
        seek_to(position() + sec);
    }
    void seek_to(double t)
    {
        const double d = dur_.load();
        if (d > 0)
            t = std::min(t, d - 1.0);
        seek_req_ = std::max(0.0, t);
        vq_cv_.notify_all();
        fq_cv_.notify_all();
    }

    // posizione mostrata (clock di presentazione), non quella del demuxer
    double position() const
    {
        std::lock_guard<std::mutex> lk(fq_mu_);
        const double c = clock_locked();
        return c >= 0 ? c : shown_pts_.load();
    }
    double duration() const
    {
        return dur_;
    }
    const char *codec_v() const
    {
        return codec_v_.c_str();
    }
    const char *codec_a() const
    {
        return codec_a_.c_str();
    }
    void frame_size(int &w, int &h)
    {
        w = fw_;
        h = fh_;
    }
    void set_speed(double s)
    {
        speed_ = s;
    }
    double speed() const
    {
        return speed_applied_;
    }
    unsigned long long late_drops() const
    {
        return late_drops_;
    }

    // ---- tracce ----
    std::vector<MediaTrack> audio_tracks() const
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        return audio_tracks_;
    }
    std::vector<MediaTrack> subtitle_tracks() const
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        return sub_tracks_;
    }
    int audio_track() const
    {
        return cur_audio_;
    }
    int subtitle_track() const
    {
        return cur_sub_;
    }
    void select_audio(int stream_index)
    {
        sel_audio_req_ = stream_index;
    }
    void select_subtitle(int stream_index) // -1 = nessuna traccia interna
    {
        sel_sub_req_ = stream_index;
    }
    // lingue preferite per la traccia interna (es. {"ita","it"}); se nessuna c'e' e
    // any_text e' vero si prende la prima traccia testuale (da tradurre)
    // v7.39: lingue audio preferite in ordine (ogni voce: codici e nomi, es. {"ita","it","italian"})
    void set_audio_preference(const std::vector<std::vector<std::string>> &prefs)
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        audio_pref_ = prefs;
    }

    void set_sub_preference(const std::vector<std::string> &langs, bool any_text)
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        sub_pref_ = langs;
        sub_any_ = any_text;
    }

    // ---- sottotitoli ----
    void load_external_subtitles(std::vector<SubCue> cues, const std::string &source)
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        ext_cues_ = std::move(cues);
        ext_source_ = source;
        PPL_I("subs", "esterni: %zu battute da %s", ext_cues_.size(), source.c_str());
    }
    std::string subtitle_source() const
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        if (!ext_cues_.empty())
            return ext_source_;
        if (cur_sub_ >= 0)
            return "internal track";
        return "";
    }
    bool subtitle_at(double t, std::string &out) const
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        const std::vector<SubCue> &v = !ext_cues_.empty() ? ext_cues_ : cues_;
        out.clear();
        for (const SubCue &c : v)
            if (t >= c.t0 && t <= c.t1)
            {
                if (!out.empty())
                    out += '\n';
                out += c.text;
            }
        return !out.empty();
    }
    // testi delle battute che iniziano nei prossimi `ahead` secondi (pre-traduzione)
    std::vector<std::string> upcoming_subtitles(double t, double ahead) const
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        const std::vector<SubCue> &v = !ext_cues_.empty() ? ext_cues_ : cues_;
        std::vector<std::string> out;
        for (const SubCue &c : v)
            if (c.t0 >= t && c.t0 <= t + ahead && out.size() < 12)
                out.push_back(c.text);
        return out;
    }

    hui::audio::StreamRing ring_{1u << 15};
    // v9.73: decoded audio that does not fit the ring yet. The demuxer used to WAIT for the ring to drain (0.25 s of audio): in a file
    // whose audio leads its video by more than that (usual in MKV) the video packets stayed unread, every frame reached the screen
    // late and ~70 % were dropped (v9.72 log: HEVC 1920x800 from pixeldrain, 240 shown / ~570 dropped per interval, queue always 0,
    // decoding 2-6 ms). Now the audio waits here (up to 10 s) and a small feeder thread moves it into the ring as the mixer drains it.
    std::mutex aspill_mu_;
    std::deque<std::vector<float>> aspill_;
    std::size_t aspill_off_ = 0;
    std::atomic<std::size_t> aspill_frames_{0};
    static constexpr std::size_t kAudioSpillMax = 48000u * 10;
    void spill_clear()
    {
        std::lock_guard<std::mutex> lk(aspill_mu_);
        aspill_.clear();
        aspill_off_ = 0;
        aspill_frames_ = 0;
    }
    void spill_push(const float *p, std::size_t frames)
    {
        if (!p || frames == 0)
            return;
        std::lock_guard<std::mutex> lk(aspill_mu_);
        aspill_.emplace_back(p, p + frames * 2);
        aspill_frames_ += frames;
    }
    void spill_flush()
    {
        if (paused_.load())
            return; // paused: the mixer must stay silent (pause drains the ring)
        std::lock_guard<std::mutex> lk(aspill_mu_);
        while (!aspill_.empty())
        {
            const std::size_t have = ring_.available();
            if (have >= kAudioFill)
                break;
            const std::vector<float> &c = aspill_.front();
            const std::size_t left = c.size() / 2 - aspill_off_;
            const std::size_t w = ring_.write(c.data() + aspill_off_ * 2, std::min(left, kAudioFill - have));
            if (w == 0)
                break;
            aspill_off_ += w;
            aspill_frames_ -= w;
            if (aspill_off_ * 2 >= c.size())
            {
                aspill_.pop_front();
                aspill_off_ = 0;
            }
        }
    }
    static void *feed_main(void *self)
    {
        VideoPlayer *vp = static_cast<VideoPlayer *>(self);
        while (!vp->stop_.load())
        {
            vp->spill_flush();
            usleep(4000);
        }
        vp->feed_done_ = true;
        return nullptr;
    }

  private:
    struct Frame
    {
        AVFrame *frame = nullptr; // RGBA
        double pts = 0;
    };
    struct Pkt
    {
        AVPacket *pkt = nullptr;
        int gen = 0;
    };

    void set_error(const std::string &e)
    {
        std::lock_guard<std::mutex> lk(err_mu_);
        error_ = e;
    }

    // clock di presentazione; -1 se non ancora partito. Chiamare con fq_mu_ preso.
    // v7.39: orologio per la presentazione dei fotogrammi, levigato tra i gradini dell'audio
    double clock_smooth_locked() const
    {
        const double raw = clock_locked();
        const auto now = std::chrono::steady_clock::now();
        if (raw < 0.0 || paused_)
        {
            sm_valid_ = false;
            return raw;
        }
        if (!sm_valid_)
        {
            sm_valid_ = true;
            sm_clk_ = raw;
            sm_t_ = now;
            return raw;
        }
        const double dt = std::chrono::duration<double>(now - sm_t_).count();
        const double pred = sm_clk_ + dt * (speed_applied_ > 0 ? speed_applied_ : 1.0);
        const double err = raw - pred;
        sm_t_ = now;
        sm_clk_ = (err > 0.08 || err < -0.08) ? raw : pred + err * 0.02;
        return sm_clk_;
    }

    double clock_locked() const
    {
        if (paused_)
            return paused_clock_;
        if (has_audio_ && !force_wall_) // v9.96: a stuck audio clock hands over to the wall clock (see grab_video)
        {
            if (!audio_started_)
                return wall_started_ ? static_cast<double>(pp_clock_media_us(&wall_)) / 1e6 : -1.0; // v9.70: audio stalled -> wall clock
            const double queued = static_cast<double>(ring_.available() + aspill_frames_.load()) / 48000.0; // v9.73: + queued audio
            return audio_end_pts_ - queued * speed_applied_ - kOutLatency - static_cast<double>(hui::audio::g_bt_delay_ms.load()) / 1000.0; // v9.74: + Bluetooth latency
        }
        if (wall_started_)
            return static_cast<double>(pp_clock_media_us(&wall_)) / 1e6;
        return -1.0;
    }
    // v9.96: the picture waiting on an audio clock that does not move (or that is far behind the video's timestamps - a
    // separate HLS audio rendition) stayed on the first frame, often black (YouTube, the first video of a session)
    mutable bool force_wall_ = false;
    double stall_clk_ = -1e9;
    std::chrono::steady_clock::time_point stall_since_ {};

    void clear_frames()
    {
        std::lock_guard<std::mutex> lk(fq_mu_);
        for (Frame &f : fq_)
            av_frame_free(&f.frame);
        fq_.clear();
    }
    void clear_packets()
    {
        std::lock_guard<std::mutex> lk(vq_mu_);
        for (Pkt &p : vq_)
            av_packet_free(&p.pkt);
        vq_.clear();
    }

    static int interrupt_cb(void *self)
    {
        return static_cast<VideoPlayer *>(self)->stop_.load() ? 1 : 0;
    }

    static void *demux_main(void *self)
    {
        VideoPlayer *vp = static_cast<VideoPlayer *>(self);
        vp->use_curl_ = false; // v9.70: each opening starts with FFmpeg's own http
        vp->hls_curl_ = false; // v10.03
        vp->demux_open_retry_ = false;
        vp->a_pkts_ = 0; vp->a_frames_ = 0; vp->a_errs_ = 0; // v9.70
        vp->skip_n_ = 0; vp->skipping_ = false;              // v9.72
        vp->demux();
        if (vp->demux_open_retry_ && !vp->stop_.load()) // v9.70: FFmpeg failed -> the same through libcurl
        {
            vp->demux_open_retry_ = false;
            vp->demux();
        }
        vp->demux_done_ = true;
        return nullptr;
    }
    static void *video_main(void *self)
    {
        static_cast<VideoPlayer *>(self)->video_loop();
        static_cast<VideoPlayer *>(self)->video_done_ = true;
        return nullptr;
    }

    static std::string meta(AVStream *st, const char *key)
    {
        const AVDictionaryEntry *e = av_dict_get(st->metadata, key, nullptr, 0);
        return e && e->value ? e->value : "";
    }

    static bool text_sub_codec(AVCodecID id)
    {
        return id == AV_CODEC_ID_SUBRIP || id == AV_CODEC_ID_SRT || id == AV_CODEC_ID_ASS ||
               id == AV_CODEC_ID_SSA || id == AV_CODEC_ID_MOV_TEXT || id == AV_CODEC_ID_WEBVTT ||
               id == AV_CODEC_ID_TEXT;
    }

    // testo di un AVSubtitleRect: ASS "ReadOrder,Layer,Style,Name,ML,MR,MV,Effect,Testo"
    static std::string rect_text(const AVSubtitleRect *r)
    {
        std::string s;
        if (r->ass)
        {
            const char *p = r->ass;
            for (int commas = 0; *p && commas < 8; ++p)
                if (*p == ',')
                    ++commas;
            s = p;
        }
        else if (r->text)
            s = r->text;
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '{')
            {
                const std::size_t c = s.find('}', i);
                if (c != std::string::npos)
                {
                    i = c;
                    continue;
                }
            }
            if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == 'N' || s[i + 1] == 'n'))
            {
                out += '\n';
                ++i;
                continue;
            }
            if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'h')
            {
                out += ' ';
                ++i;
                continue;
            }
            if (s[i] != '\r')
                out += s[i];
        }
        while (!out.empty() && (out.back() == '\n' || out.back() == ' '))
            out.pop_back();
        return out;
    }

    AVCodecContext *open_decoder(AVStream *st, int threads)
    {
        const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
        if (!c)
            return nullptr;
        AVCodecContext *d = avcodec_alloc_context3(c);
        if (!d)
            return nullptr;
        avcodec_parameters_to_context(d, st->codecpar);
        d->pkt_timebase = st->time_base;
        if (threads > 0)
            d->thread_count = threads;
        if (threads > 1)
            d->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; // v8.77: several cores (v8.99: 2 at most, memory)
        if (avcodec_open2(d, c, nullptr) < 0)
        {
            PPL_W("video", "decoder %s non apribile", c->name);
            avcodec_free_context(&d);
        }
        return d;
    }

    // v1.005: open the HW decoder + an mp4->Annex-B bitstream filter for this
    // stream. Only 8-bit H.264/HEVC; anything else leaves hw_active_ false.
    void hw_try_open(AVStream *st)
    {
        const AVCodecParameters *cp = st->codecpar;
        const bool is_h264 = cp->codec_id == AV_CODEC_ID_H264;
        const bool is_hevc = cp->codec_id == AV_CODEC_ID_HEVC;
        if (!is_h264 && !is_hevc) return;
        if (cp->format != AV_PIX_FMT_NONE && cp->format != AV_PIX_FMT_YUV420P &&
            cp->format != AV_PIX_FMT_YUVJ420P)
            return; // 8-bit 4:2:0 only
        const int av_id = is_h264 ? psplay::PP_AV_CODEC_H264 : psplay::PP_AV_CODEC_HEVC;
        if (!hw_.open(av_id, cp->width, cp->height)) return;
        const AVBitStreamFilter *bsf =
            av_bsf_get_by_name(is_h264 ? "h264_mp4toannexb" : "hevc_mp4toannexb");
        if (bsf && av_bsf_alloc(bsf, &hw_bsf_) == 0) {
            avcodec_parameters_copy(hw_bsf_->par_in, cp);
            hw_bsf_->time_base_in = st->time_base;
            if (av_bsf_init(hw_bsf_) < 0) { av_bsf_free(&hw_bsf_); hw_bsf_ = nullptr; }
        }
        hw_active_ = true;
        PPL_I("video", "hardware decode active (%s %dx%d) via sceVideodec2",
              is_h264 ? "H.264" : "HEVC", cp->width, cp->height);
    }

    void hw_fallback(const char *why)
    {
        if (!hw_active_) return;
        hw_active_ = false;
        hw_.close();
        if (hw_bsf_) { av_bsf_free(&hw_bsf_); hw_bsf_ = nullptr; }
        PPL_W("video", "hardware decode off (%s): back to software", why);
    }

    // v1.005: decode one packet with sceVideodec2. Runs the Annex-B bitstream
    // filter, feeds the AU to the HW decoder, and on a shown picture fills frm
    // as an NV12 AVFrame (the swscale path below already accepts NV12 source).
    // Returns true when frm holds a picture.
    bool hw_decode_packet(AVPacket *pkt, AVFrame *frm, const AVStream *st)
    {
        if (!hw_.is_open()) return false;
        // Annex-B conversion (if the stream is length-prefixed mp4).
        AVPacket *use = pkt;
        AVPacket *filtered = nullptr;
        if (hw_bsf_)
        {
            if (av_bsf_send_packet(hw_bsf_, pkt) < 0) return false;
            filtered = av_packet_alloc();
            if (!filtered) return false;
            if (av_bsf_receive_packet(hw_bsf_, filtered) < 0)
            {
                av_packet_free(&filtered);
                return false; // nothing out yet (parameter sets buffered)
            }
            use = filtered;
        }
        psplay::PpNv12 nv;
        const bool got = hw_.decode(use->data, static_cast<std::size_t>(use->size),
                                    use->pts != AV_NOPTS_VALUE ? use->pts : use->dts, nv);
        const std::int64_t au_pts = use->pts != AV_NOPTS_VALUE ? use->pts : use->dts;
        if (filtered) av_packet_free(&filtered);
        if (!got || !nv.valid) return false;
        // Wrap NV12 into frm, referencing the decoder's buffer (no copy). The
        // picture is valid until the next hw_.decode(), which is after this
        // frame has been scaled below — safe on this single worker thread.
        av_frame_unref(frm);
        frm->format = AV_PIX_FMT_NV12;
        frm->width = nv.width;
        frm->height = nv.height;
        frm->data[0] = const_cast<std::uint8_t *>(nv.y);
        frm->data[1] = const_cast<std::uint8_t *>(nv.uv);
        frm->linesize[0] = nv.y_pitch;
        frm->linesize[1] = nv.uv_pitch;
        frm->pts = au_pts;
        frm->best_effort_timestamp = au_pts;
        frm->colorspace = st->codecpar->color_space;
        frm->color_range = st->codecpar->color_range;
        frm->color_trc = st->codecpar->color_trc;
        frm->sample_aspect_ratio = st->codecpar->sample_aspect_ratio;
        return true;
    }

    bool setup_swr()
    {
        swr_free(&swr_);
        if (!adec_)
            return false;
        AVChannelLayout out_ch;
        av_channel_layout_default(&out_ch, 2);
        speed_applied_ = speed_.load();
        const int in_rate = adec_->sample_rate; // v8.38: pitch kept, time_stretch changes the tempo
        stretch_.reset();
        if (swr_alloc_set_opts2(&swr_, &out_ch, AV_SAMPLE_FMT_FLT, 48000, &adec_->ch_layout,
                                adec_->sample_fmt, in_rate, 0, nullptr) < 0 ||
            swr_init(swr_) < 0)
        {
            PPL_W("video", "resampler audio non inizializzato");
            swr_free(&swr_);
            return false;
        }
        return true;
    }

    int pick_subtitle_stream()
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        for (const std::string &want : sub_pref_)
            for (const MediaTrack &t : sub_tracks_)
                if (t.text && t.lang == want)
                    return t.index;
        if (sub_any_)
        {
            for (const MediaTrack &t : sub_tracks_)
                if (t.text && (t.lang == "eng" || t.lang == "en"))
                    return t.index;
            for (const MediaTrack &t : sub_tracks_)
                if (t.text)
                    return t.index;
        }
        return -1;
    }

    void open_sub(int idx)
    {
        avcodec_free_context(&sdec_);
        cur_sub_ = -1;
        {
            std::lock_guard<std::mutex> lk(sub_mu_);
            cues_.clear();
        }
        if (idx < 0 || idx >= static_cast<int>(fmt_->nb_streams))
            return;
        AVStream *st = fmt_->streams[idx];
        if (st->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE || !text_sub_codec(st->codecpar->codec_id))
            return;
        sdec_ = open_decoder(st, 0);
        if (sdec_)
        {
            cur_sub_ = idx;
            PPL_I("subs", "traccia interna %d (%s)", idx, meta(st, "language").c_str());
        }
    }

    void decode_sub(AVPacket *pkt)
    {
        AVSubtitle sub;
        int got = 0;
        if (avcodec_decode_subtitle2(sdec_, &sub, &got, pkt) < 0 || !got)
            return;
        const AVStream *st = fmt_->streams[cur_sub_];
        double base = pkt->pts != AV_NOPTS_VALUE ? pkt->pts * av_q2d(st->time_base) : 0.0;
        SubCue c;
        c.t0 = base + sub.start_display_time / 1000.0;
        c.t1 = sub.end_display_time > sub.start_display_time
                   ? base + sub.end_display_time / 1000.0
                   : (pkt->duration > 0 ? base + pkt->duration * av_q2d(st->time_base) : c.t0 + 4.0);
        for (unsigned i = 0; i < sub.num_rects; ++i)
        {
            const std::string t = rect_text(sub.rects[i]);
            if (!t.empty())
                c.text += (c.text.empty() ? "" : "\n") + t;
        }
        avsubtitle_free(&sub);
        if (c.text.empty())
            return;
        std::lock_guard<std::mutex> lk(sub_mu_);
        if (cues_.size() < 20000)
            cues_.push_back(std::move(c));
    }

    void demux()
    {
        fmt_ = avformat_alloc_context();
        fmt_->interrupt_callback.callback = &VideoPlayer::interrupt_cb;
        fmt_->interrupt_callback.opaque = this;
        // v8.09: i video dei torrent si leggono da una scorta in memoria (thread dedicato)
        if (url_.rfind("http", 0) != 0 && url_.find("/torrents/") != std::string::npos)
        {
            auto *ra = new ReadAhead();
            if (ra->open(url_))
            {
                const int bs = 256 << 10;
                auto *iobuf = static_cast<unsigned char *>(av_malloc(bs));
                avio_ = avio_alloc_context(iobuf, bs, 0, ra, &ReadAhead::read_cb, nullptr, &ReadAhead::seek_cb);
                if (avio_)
                {
                    ra_ = ra;
                    fmt_->pb = avio_;
                    fmt_->flags |= AVFMT_FLAG_CUSTOM_IO;
                    PPL_I("video", "lettura in anticipo attiva (32 MB) per %s", url_.c_str());
                }
                else
                {
                    av_free(iobuf);
                    delete ra;
                }
            }
            else
                delete ra;
        }
        // v9.52: http(s) files (not playlists) through libcurl: FFmpeg's own https failed on Cloudflare hosts (FSL)
        if (use_curl_ && !avio_ && (url_.rfind("https://", 0) == 0 || url_.rfind("http://", 0) == 0) && // v9.70: rescue only
            url_.find(".m3u8") == std::string::npos && url_.find("/manifest") == std::string::npos &&
            url_.find(".mpd") == std::string::npos && url_.find("playlist") == std::string::npos)
        {
            auto *cio = new CurlIO();
            cio->intr = &stop_;
            if (cio->open(url_, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36"))
            {
                const int bs = 256 << 10;
                auto *iobuf = static_cast<unsigned char *>(av_malloc(bs));
                avio_ = avio_alloc_context(iobuf, bs, 0, cio, &CurlIO::read_cb, nullptr, &CurlIO::seek_cb);
                if (avio_)
                {
                    cio_ = cio;
                    fmt_->pb = avio_;
                    fmt_->flags |= AVFMT_FLAG_CUSTOM_IO;
                    PPL_I("video", "stream via libcurl: %s", url_.substr(0, 120).c_str());
                }
                else
                {
                    av_free(iobuf);
                    delete cio;
                }
            }
            else
                delete cio; // FFmpeg's http below gets its chance (and reports its own error)
        }
        AVDictionary *opts = nullptr;
        av_dict_set(&opts, "rw_timeout", "10000000", 0);
        av_dict_set(&opts, "timeout", "10000000", 0);
        av_dict_set(&opts, "reconnect", "1", 0);
        av_dict_set(&opts, "reconnect_streamed", "1", 0);
        av_dict_set(&opts, "user_agent", "Mozilla/5.0 (PlayStation 5) PSPlay", 0);
        if (url_.find("odycdn.com") != std::string::npos || url_.find("odysee.com") != std::string::npos) // v10.03 (log #68: HTTP 401)
        {
            av_dict_set(&opts, "headers", "Referer: https://odysee.com/\r\nOrigin: https://odysee.com\r\n", 0);
            av_dict_set(&opts, "user_agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36", 0);
        }
        // v8.06: buffer di lettura grande (file locali e torrent: letture rade e grosse)
        av_dict_set(&opts, "buffer_size", "8388608", 0);
        // v9.71: bigger TCP receive window (the v9.70 log: pixeldrain delivered ~64 % of real time on one connection)
        av_dict_set(&opts, "recv_buffer_size", "2097152", 0);
        if (url_.rfind("http", 0) == 0) // v8.17: optional proxy for streams (services.cfg proxy_url=)
            if (FILE *pf = std::fopen("/data/ps_play/services.cfg", "rb"))
            {
                char ln[512];
                while (std::fgets(ln, sizeof(ln), pf))
                    if (std::strncmp(ln, "proxy_url=", 10) == 0)
                    {
                        ln[std::strcspn(ln, "\r\n")] = 0;
                        if (ln[10]) av_dict_set(&opts, "http_proxy", ln + 10, 0);
                    }
                std::fclose(pf);
            }
        if (url_.rfind("rtsp", 0) == 0) // v10.02: IP cameras - RTSP over TCP (reliable over Wi-Fi), low latency
        {
            av_dict_set(&opts, "rtsp_transport", "tcp", 0);
            av_dict_set(&opts, "fflags", "nobuffer", 0);
            av_dict_set(&opts, "timeout", "8000000", 0);
        }
        else if (url_.rfind("http", 0) != 0)
            av_dict_set(&opts, "blocksize", "4194304", 0);
        if (url_.rfind("http", 0) != 0 && url_.find(".m3u8") != std::string::npos) // v9.52: local playlists of web streams (YouTube)
            av_dict_set(&opts, "protocol_whitelist", "file,http,https,tcp,tls,crypto,data", 0);
        if (url_.find(".m3u8") != std::string::npos) // v9.68: HLS starts faster - keep-alive, parallel fetch, short probe
        {
            av_dict_set(&opts, "http_persistent", "1", 0);
            // v9.70: no http_multiple - second YouTube video froze on its first frame (FFmpeg HLS parallel fetch)
            fmt_->probesize = 1 << 20;
            fmt_->max_analyze_duration = 2 * AV_TIME_BASE;
        }
        if (hls_curl_ && url_.rfind("http", 0) == 0) // v10.03: remote HLS through libcurl
        {
            if (!fmt_) fmt_ = avformat_alloc_context(); // the hook needs the context before the opening
            default_io_open_ = fmt_->io_open;
            fmt_->opaque = this;
            fmt_->io_open = &VideoPlayer::curl_io_open;
            fmt_->io_close2 = &VideoPlayer::curl_io_close;
            // FFmpeg's HLS keeps http connections alive by reaching into the URLContext behind each AVIOContext and
            // asserts it exists ("Assertion uc failed at libavformat/hls.c:636", log #66: the Twitch/Kick/Dailymotion
            // crashes) - ours are libcurl contexts: no persistent http
            av_dict_set(&opts, "http_persistent", "0", 0);
            av_dict_set(&opts, "http_multiple", "0", 0);
            // log #68: Twitch opened (3.2 s) and crashed ~30 s later at a playlist reload - without CUSTOM_IO the HLS demuxer
            // asks every AVIOContext for its "cookies" option through avio's child, i.e. reads our CurlIO as a URLContext
            fmt_->flags |= AVFMT_FLAG_CUSTOM_IO;
            PPL_I("video", "HLS via libcurl: %s", url_.substr(0, 100).c_str());
        }
        // v1.005 b44: Android Link - the phone's screen, raw Annex B H.264 from ppadb on 127.0.0.1:2141: no container, live.
        // Timestamps = arrival time (the phone sends frames only when the screen changes), no buffering, short probe.
        const AVInputFormat *forced_fmt = nullptr;
        if (url_.rfind("tcp://127.0.0.1:2141", 0) == 0 || url_.rfind("tcp://127.0.0.1:2158", 0) == 0)   // b97: + Miracast (ppcast :2158)
        {
            forced_fmt = av_find_input_format("h264");
            av_dict_set(&opts, "fflags", "nobuffer", 0);
            av_dict_set(&opts, "use_wallclock_as_timestamps", "1", 0);
            av_dict_set(&opts, "framerate", "60", 0);
            if (!fmt_) fmt_ = avformat_alloc_context();
            fmt_->probesize = 256 << 10;
            fmt_->max_analyze_duration = AV_TIME_BASE / 2;
            fmt_->flags |= AVFMT_FLAG_NOBUFFER;
        }
        const int orc = avformat_open_input(&fmt_, url_.c_str(), forced_fmt, &opts);
        av_dict_free(&opts);
        if (orc < 0 && !use_curl_ && !avio_ && !stop_.load() && url_.rfind("http", 0) == 0 &&
            url_.find(".m3u8") == std::string::npos && url_.find("/manifest") == std::string::npos)
        {
            // v9.70: FFmpeg's http could not open it (Cloudflare/FSL: "Input/output error") -> once more through libcurl
            char eb0[128] = {};
            av_strerror(orc, eb0, sizeof(eb0));
            PPL_W("video", "apertura con FFmpeg fallita (%s): riprovo con libcurl", eb0);
            use_curl_ = true;
            fmt_ = nullptr;
            demux_open_retry_ = true;
            return;
        }
        if (orc < 0 && !hls_curl_ && !stop_.load() && url_.rfind("http", 0) == 0 &&
            (url_.find(".m3u8") != std::string::npos || url_.find("/manifest") != std::string::npos))
        {
            char eb0[128] = {};
            av_strerror(orc, eb0, sizeof(eb0));
            PPL_W("video", "HLS con FFmpeg fallito (%s): riprovo con libcurl", eb0);
            hls_curl_ = true;
            fmt_ = nullptr;
            demux_open_retry_ = true;
            return;
        }
        if (orc < 0)
        {
            char eb[128] = {};
            av_strerror(orc, eb, sizeof(eb));
            set_error(std::string("stream cannot be opened: ") + eb);
            PPL_E("video", "apertura fallita: %s", eb);
            failed_ = true;
            opening_ = false;
            release_readahead(); // v8.09
            return; // avformat_open_input libera fmt_ in caso di errore
        }
        fmt_->probesize = 4 << 20;
        fmt_->max_analyze_duration = 3 * AV_TIME_BASE;
        {
            // v8.11: chapters (for Skip intro / Skip credits)
            std::vector<Chapter> ch;
            for (unsigned i = 0; i < fmt_->nb_chapters; ++i)
            {
                const AVChapter *c = fmt_->chapters[i];
                const double tb = av_q2d(c->time_base);
                Chapter x;
                x.start = c->start * tb;
                x.end = c->end * tb;
                if (const AVDictionaryEntry *t = av_dict_get(c->metadata, "title", nullptr, 0))
                    x.title = t->value;
                ch.push_back(x);
            }
            std::lock_guard<std::mutex> lk(chap_mu_);
            chapters_.swap(ch);
        }
        if (avformat_find_stream_info(fmt_, nullptr) < 0)
            PPL_W("video", "info stream incomplete, provo comunque");
        vs_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        // v7.17: la copertina di un file audio non e' video (senza consumatore dei
        // fotogrammi bloccava il demux e quindi l'audio)
        if (vs_ >= 0)
        {
            const AVStream *v = fmt_->streams[vs_];
            const AVCodecID c = v->codecpar->codec_id;
            const bool still = c == AV_CODEC_ID_PNG || c == AV_CODEC_ID_MJPEG || c == AV_CODEC_ID_BMP;
            if ((v->disposition & AV_DISPOSITION_ATTACHED_PIC) || (still && v->nb_frames <= 1))
            {
                PPL_I("video", "stream %d e' una copertina: riproduzione solo audio", vs_);
                vs_ = -1;
            }
        }
        const int as_best = av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        {
            std::lock_guard<std::mutex> lk(sub_mu_);
            for (unsigned i = 0; i < fmt_->nb_streams; ++i)
            {
                AVStream *st = fmt_->streams[i];
                MediaTrack t;
                t.index = static_cast<int>(i);
                t.lang = meta(st, "language");
                t.title = meta(st, "title");
                t.codec = avcodec_get_name(st->codecpar->codec_id);
                if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
                    audio_tracks_.push_back(t);
                else if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE)
                {
                    t.text = text_sub_codec(st->codecpar->codec_id);
                    sub_tracks_.push_back(t);
                }
            }
        }
        if (vs_ >= 0)
            { // v8.99: 6 frame threads (v8.77) ran out of memory on 1080p - each keeps a frame in flight
                const AVCodecParameters *cp = fmt_->streams[vs_]->codecpar;
                const long long px = static_cast<long long>(cp->width) * cp->height;
                // v9.68: 1080p 4 threads, 4K 2 (v8.99 cut them for memory; the heap now grows into direct memory)
                const int vthreads = px <= 1920LL * 1088 ? 6 : 4; // v9.68: full screen = the rest of the app is idle
                vdec_ = open_decoder(fmt_->streams[vs_], vthreads);
            }
            if (vdec_) PPL_I("video", "video decoder %s: %d threads, type %d", vdec_->codec ? vdec_->codec->name : "?", vdec_->thread_count, vdec_->thread_type);
            hw_active_ = false; // v1.005: try hardware decode for this stream
            if (vdec_ && hw_enabled_) hw_try_open(fmt_->streams[vs_]);
        int as = as_best;
        {   // v7.39: traccia audio nella lingua preferita (poi quella di riserva)
            std::lock_guard<std::mutex> lk(sub_mu_);
            auto lower = [](std::string x) {
                for (char &c : x)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return x;
            };
            bool found = false;
            for (std::size_t k = 0; k < audio_pref_.size() && !found; ++k)
                for (const MediaTrack &t : audio_tracks_)
                {
                    const std::string lang = lower(t.lang), title = lower(t.title);
                    for (const std::string &w : audio_pref_[k])
                        if ((!lang.empty() && lang == w) || (w.size() > 3 && title.find(w) != std::string::npos))
                        {
                            as = t.index;
                            found = true;
                            PPL_I("video", "audio: traccia %d (%s %s) dalla lingua preferita n.%zu", t.index,
                                  t.lang.c_str(), t.title.c_str(), k + 1);
                            break;
                        }
                    if (found)
                        break;
                }
            if (!found && !audio_pref_.empty() && audio_tracks_.size() > 1)
                PPL_I("video", "audio: nessuna traccia nelle lingue preferite, uso quella predefinita");
            // v9.70: TrueHD / DTS (lossless) decode on one thread and starve the player: prefer a lighter track of the
            // same language (AC3 / E-AC3 / AAC ...) when the film has one
            {
                auto heavy = [](const std::string &c) { return c == "truehd" || c == "mlp" || c == "dts"; };
                const MediaTrack *cur = nullptr;
                for (const MediaTrack &t : audio_tracks_)
                    if (t.index == as) cur = &t;
                if (cur && heavy(cur->codec))
                    for (const MediaTrack &t : audio_tracks_)
                        if (t.index != as && !heavy(t.codec) && lower(t.lang) == lower(cur->lang))
                        {
                            PPL_I("video", "audio: %s e' pesante, uso la traccia %d (%s)", cur->codec.c_str(), t.index, t.codec.c_str());
                            as = t.index;
                            break;
                        }
            }
        }
        if (as >= 0)
        {
            adec_ = open_decoder(fmt_->streams[as], 1);
            if (adec_ && setup_swr())
                cur_audio_ = as;
            else
                avcodec_free_context(&adec_);
        }
        if (!vdec_ && !adec_)
        {
            set_error("no decodable track");
            failed_ = true;
            opening_ = false;
            { AVIOContext *own = (hls_curl_ && fmt_ && (fmt_->flags & AVFMT_FLAG_CUSTOM_IO)) ? fmt_->pb : nullptr; avformat_close_input(&fmt_); if (own) curl_io_close(nullptr, own); } /* v10.03: our CurlIO main input (custom IO is not closed by FFmpeg) */
            release_readahead(); // v8.09
            return;
        }
        has_audio_ = adec_ != nullptr;
        open_sub(pick_subtitle_stream());
        if (vdec_)
            codec_v_ = avcodec_get_name(fmt_->streams[vs_]->codecpar->codec_id);
        if (adec_)
            codec_a_ = avcodec_get_name(fmt_->streams[cur_audio_]->codecpar->codec_id);
        if (fmt_->duration > 0)
            dur_ = static_cast<double>(fmt_->duration) / AV_TIME_BASE;
        if (start_at_ > 1.0)
            seek_req_ = start_at_.load();
        video_done_ = false;
        if (vdec_ && !spawn_worker("video_decode", &VideoPlayer::video_main, this))
        {
            PPL_E("video", "thread di decodifica video non creato");
            avcodec_free_context(&vdec_);
            video_done_ = true;
        }
        else if (!vdec_)
            video_done_ = true;
        feed_done_ = true; // v9.73: audio feeder (queued audio -> ring)
        if (adec_)
        {
            feed_done_ = false;
            if (!spawn_worker("audio_feed", &VideoPlayer::feed_main, this))
            {
                PPL_W("video", "thread audio_feed non creato");
                feed_done_ = true;
            }
        }
        opened_ = true;
        opening_ = false;
        PPL_I("video", "aperto in %llu ms: video=%s %dx%d audio=%s (%zu tracce) sub=%zu durata=%.1f s",
              static_cast<unsigned long long>(::psplay::log::now_ms() - t_open_ms_), codec_v_.c_str(),
              vdec_ ? vdec_->width : 0, vdec_ ? vdec_->height : 0, codec_a_.c_str(),
              audio_tracks_.size(), sub_tracks_.size(), dur_.load());

        AVPacket *pkt = av_packet_alloc();
        AVFrame *afrm = av_frame_alloc();
        std::vector<float> abuf;
        double seek_target = -1.0;
        while (!stop_)
        {
            if (!fmt_) { usleep(5000); continue; } // v10.02: open failed / retrying through libcurl - never deref a null context
            // cambio traccia audio / sottotitoli: riapertura e risincronizzazione
            const int sa = sel_audio_req_.exchange(INT_MIN);
            if (sa != INT_MIN && sa != cur_audio_ && sa >= 0 && sa < static_cast<int>(fmt_->nb_streams) &&
                fmt_->streams[sa]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            {
                AVCodecContext *nd = open_decoder(fmt_->streams[sa], 1);
                if (nd)
                {
                    avcodec_free_context(&adec_);
                    adec_ = nd;
                    cur_audio_ = sa;
                    setup_swr();
                    codec_a_ = avcodec_get_name(fmt_->streams[sa]->codecpar->codec_id);
                    seek_req_ = position();
                    PPL_I("video", "traccia audio -> %d", sa);
                }
            }
            const int ss = sel_sub_req_.exchange(INT_MIN);
            if (ss != INT_MIN && ss != cur_sub_)
            {
                open_sub(ss);
                if (ss >= 0)
                    seek_req_ = position(); // le battute precedenti arrivano dal seek
            }
            const double rq = seek_req_.exchange(-1.0);
            if (rq >= 0.0)
            {
                const int64_t ts = static_cast<int64_t>(rq * AV_TIME_BASE);
                if (avformat_seek_file(fmt_, -1, INT64_MIN, ts, ts, 0) >= 0)
                {
                    if (adec_)
                        avcodec_flush_buffers(adec_);
                        stretch_.reset(); // v8.38
                    if (sdec_)
                        avcodec_flush_buffers(sdec_);
                    ++gen_;
                    clear_packets();
                    {
                        std::lock_guard<std::mutex> lk(fq_mu_);
                        for (Frame &f : fq_)
                            av_frame_free(&f.frame);
                        fq_.clear();
                        audio_started_ = false;
                        audio_end_pts_ = -1.0;
                        presented_any_ = false;
        force_wall_ = false; // v9.96
        stall_clk_ = -1e9;
                        wall_started_ = false;
                        if (paused_)
                            paused_clock_ = rq;
                        shown_pts_ = rq;
                    }
                    seek_target_ = rq;
                    seek_target = rq;
                    spill_clear(); // v9.73: audio queued before the seek belongs to the old position
                    ring_.drain();
                    eof_ = false;
                    fq_cv_.notify_all();
                    vq_cv_.notify_all();
                    PPL_D("video", "seek %.2f s", rq);
                }
                else
                    PPL_W("video", "seek a %.1f s non riuscito", rq);
            }
            if (paused_)
            {
                usleep(20000);
                continue;
            }
            if (adec_ && speed_.load() != speed_applied_)
                setup_swr();
            // contropressione: audio abbastanza avanti e coda video piena -> attesa
            std::size_t vq_size;
            {
                std::lock_guard<std::mutex> lk(vq_mu_);
                vq_size = vq_.size();
            }
            const bool audio_full = !adec_ || ring_.available() + aspill_frames_.load() >= kAudioFill;
            if (audio_full && (vq_size >= kMaxVideoPackets || !vdec_))
            {
                usleep(4000);
                continue;
            }
            if (vq_size >= kMaxVideoPackets * 3) // l'audio e' fermo: non crescere oltre
            {
                usleep(4000);
                continue;
            }
            const int rr = av_read_frame(fmt_, pkt);
            if (rr < 0)
            {
                if (rr == AVERROR_EOF || (fmt_->pb && fmt_->pb->eof_reached))
                {
                    if (!eof_)
                        PPL_I("video", "fine del flusso");
                    eof_ = true;
                }
                usleep(eof_ ? 100000 : 50000); // live: si riprova
                continue;
            }
            rx_bytes_ += pkt->size; // v9.71: data rate in the log
            rx_total_ += pkt->size; // v9.76: the network speed in the top bar
            if (vdec_ && pkt->stream_index == vs_)
            {
                Pkt p{av_packet_clone(pkt), gen_.load()};
                {
                    std::lock_guard<std::mutex> lk(vq_mu_);
                    vq_.push_back(p);
                }
                vq_cv_.notify_one();
            }
            else if (adec_ && pkt->stream_index == cur_audio_)
            {
                const AVStream *st = fmt_->streams[cur_audio_];
                const int asr = avcodec_send_packet(adec_, pkt); // v9.70: audio counters for the log
                ++a_pkts_;
                if (asr < 0 && ++a_errs_ <= 3) PPL_W("video", "audio: pacchetto non decodificato (%d)", asr);
                if (asr >= 0)
                    while (avcodec_receive_frame(adec_, afrm) >= 0)
                    {
                        ++a_frames_;
                        const int64_t ts = afrm->best_effort_timestamp;
                        const double pts = ts != AV_NOPTS_VALUE ? ts * av_q2d(st->time_base)
                                                                : std::max(0.0, audio_end_pts_.load());
                        const double end = pts + static_cast<double>(afrm->nb_samples) / afrm->sample_rate;
                        if (seek_target >= 0 && end < seek_target)
                            continue; // prima del punto del seek
                        if (!swr_)
                            continue;
                        const int cap = swr_get_out_samples(swr_, afrm->nb_samples);
                        abuf.resize(static_cast<std::size_t>(std::max(cap, 0)) * 2);
                        uint8_t *dst[1] = {reinterpret_cast<uint8_t *>(abuf.data())};
                        const int got = swr_convert(swr_, dst, cap,
                                                    const_cast<const uint8_t **>(afrm->data),
                                                    afrm->nb_samples);
                        if (got <= 0)
                            continue;
                        float *outp = abuf.data(); // v8.38: speed without pitch change
                        int outn = got;
                        if (std::fabs(speed_applied_ - 1.0) > 1e-3)
                        {
                            sbuf_.clear();
                            stretch_.set_tempo(speed_applied_);
                            stretch_.process(abuf.data(), got, sbuf_);
                            outp = sbuf_.data();
                            outn = static_cast<int>(sbuf_.size() / 2);
                            if (outn <= 0)
                                continue;
                        }
                        if (night_.load()) // v8.11: night mode (v8.38: on floats)
                            night_process(outp, outn);
                        if (crossfeed_.load()) // v8.19: headphone mode (v8.38: on floats)
                            crossfeed_process(outp, outn);
                        // v9.73: never block the demuxer on the audio ring (see aspill_): queue the chunk, the feeder fills the ring
                        while (!stop_ && !paused_ && seek_req_.load() < 0 && aspill_frames_.load() > kAudioSpillMax)
                        {
                            spill_flush();
                            usleep(3000);
                        }
                        if (stop_ || paused_ || seek_req_.load() >= 0)
                            break;
                        spill_push(outp, static_cast<std::size_t>(outn));
                        spill_flush();
                        {
                            std::lock_guard<std::mutex> lk(fq_mu_);
                            audio_end_pts_ = end;
                            if (!audio_started_)
                                PPL_I("video", "audio: primo blocco in uscita (%d canali, %d Hz, pacchetti %d)", adec_->ch_layout.nb_channels,
                                      adec_->sample_rate, a_pkts_.load());
                            audio_started_ = true;
                        }
                        seek_target = -1.0;
                    }
            }
            else if (sdec_ && pkt->stream_index == cur_sub_)
                decode_sub(pkt);
            av_packet_unref(pkt);
        }
        stop_ = true;
        vq_cv_.notify_all();
        fq_cv_.notify_all();
        while (!video_done_.load())
            usleep(3000);
        while (!feed_done_.load()) // v9.73
            usleep(1000);
        av_frame_free(&afrm);
        av_packet_free(&pkt);
        clear_packets();
        clear_frames();
        swr_free(&swr_);
        avcodec_free_context(&adec_);
        avcodec_free_context(&vdec_);
        avcodec_free_context(&sdec_);
        { AVIOContext *own = (hls_curl_ && fmt_ && (fmt_->flags & AVFMT_FLAG_CUSTOM_IO)) ? fmt_->pb : nullptr; avformat_close_input(&fmt_); if (own) curl_io_close(nullptr, own); } /* v10.03: our CurlIO main input (custom IO is not closed by FFmpeg) */
        release_readahead(); // v8.09
        opened_ = false;
    }

    void video_loop()
    {
        AVFrame *frm = av_frame_alloc();
        SwsContext *sws = nullptr;
        int sw = 0, sh = 0, sfmt = -1, dw = 0, dh = 0;
        bool sws_light = false; // v10.00: the scaler was made for the PiP size
        int gen = gen_.load();
        const AVStream *st = fmt_->streams[vs_];
        while (!stop_)
        {
            Pkt p;
            {
                std::unique_lock<std::mutex> lk(vq_mu_);
                vq_cv_.wait_for(lk, std::chrono::milliseconds(50),
                                [&] { return stop_.load() || !vq_.empty(); });
                if (stop_)
                    break;
                if (vq_.empty())
                    continue;
                p = vq_.front();
                vq_.pop_front();
            }
            if (p.gen != gen_.load())
            {
                av_packet_free(&p.pkt);
                continue;
            }
            if (p.gen != gen)
            {
                avcodec_flush_buffers(vdec_);
                gen = p.gen;
            }
            { // v9.72: adaptive frame skipping. The v9.71 log: 15-20 % of the frames dropped AFTER decoding with the frame queue
              // always at 0 (8 Mbit/s H.264 1920x800, HEVC 1080p at 3 Mbit/s): the CPU cannot decode every frame. When packets wait
              // and no frame is ready, non-reference frames are not decoded at all (and their loop filter is skipped).
                std::size_t waiting = 0, ready = 0;
                {
                    std::lock_guard<std::mutex> lk(vq_mu_);
                    waiting = vq_.size();
                }
                {
                    std::lock_guard<std::mutex> lk(fq_mu_);
                    ready = fq_.size();
                }
                if (!skipping_.load() && waiting >= 6 && ready <= 1) { skipping_ = true; ++skip_n_; }
                else if (skipping_.load() && (ready >= 4 || waiting <= 1)) skipping_ = false;
            }
            vdec_->skip_loop_filter = light_.load() ? AVDISCARD_ALL : (skipping_.load() ? AVDISCARD_NONREF : AVDISCARD_DEFAULT); // v9.68 PiP / v9.72
            vdec_->skip_frame = skipping_.load() ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            const auto dec_t0 = std::chrono::steady_clock::now();
            // v1.005: hardware decode path. Feed the (Annex-B) access unit to
            // sceVideodec2; on a shown picture, wrap the NV12 output in frm and
            // run the same swscale/upload path. Failure falls back to ffmpeg.
            bool hw_done = false;
            if (hw_active_)
            {
                hw_done = hw_decode_packet(p.pkt, frm, st);
                if (!hw_done && hw_.fatal()) hw_fallback("decode error");
            }
            if (hw_active_ && hw_.is_open())
            {
                dec_us_ += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - dec_t0).count();
                av_packet_free(&p.pkt);
                if (!hw_done) continue; // AU queued, no picture yet
            }
            else
            {
                const int sr = avcodec_send_packet(vdec_, p.pkt);
                dec_us_ += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - dec_t0).count();
                av_packet_free(&p.pkt);
                if (sr < 0) continue;
                hw_done = false;
            }
            bool hw_first = true;
            while (!stop_ && (hw_done ? hw_first : (avcodec_receive_frame(vdec_, frm) >= 0)))
            {
                hw_first = false;
                const int64_t ts = frm->best_effort_timestamp;
                const double pts = ts != AV_NOPTS_VALUE ? ts * av_q2d(st->time_base) : shown_pts_.load();
                const double target = seek_target_.load();
                if (target >= 0 && pts < target - 0.04)
                    continue; // seek preciso: fino al punto richiesto non si mostra niente
                if (frm->width != sw || frm->height != sh || frm->format != sfmt || !sws || sws_light != light_.load()) // v10.00: + PiP size
                {
                    sws_light = light_.load();
                    sw = frm->width;
                    sh = frm->height;
                    sfmt = frm->format;
                    double sar = frm->sample_aspect_ratio.num > 0
                                     ? av_q2d(frm->sample_aspect_ratio)
                                     : 1.0;
                    double aw = sw * sar, ah = sh;
                    // v10.00: in picture-in-picture the frames are made at most 960x540 - a quarter of the pixels to convert and
                    // to upload on the UI thread (full 1080p frames cost the interface dropped frames while browsing)
                    const double mw = sws_light ? std::min<double>(kMaxW, 960.0) : kMaxW, mh = sws_light ? std::min<double>(kMaxH, 540.0) : kMaxH;
                    const double k = std::min({1.0, mw / aw, mh / ah});
                    dw = std::max(2, static_cast<int>(aw * k) & ~1);
                    dh = std::max(2, static_cast<int>(ah * k) & ~1);
                    sws_freeContext(sws);
                    sws = sws_alloc_context();
                    av_opt_set_int(sws, "srcw", sw, 0);
                    av_opt_set_int(sws, "srch", sh, 0);
                    av_opt_set_int(sws, "src_format", sfmt, 0);
                    av_opt_set_int(sws, "dstw", dw, 0);
                    av_opt_set_int(sws, "dsth", dh, 0);
                    av_opt_set_int(sws, "dst_format", AV_PIX_FMT_RGBA, 0);
                    av_opt_set_int(sws, "sws_flags", (dw == sw && dh == sh) ? SWS_POINT : SWS_BILINEAR, 0);
                    if (av_opt_set_int(sws, "threads", 4, 0) < 0)
                        PPL_D("video", "swscale senza thread multipli");
                    int sws_rc = sws_init_context(sws, nullptr, nullptr);
                    if (sws_rc < 0) // v9.32: sliced (threads=4) scaling can refuse some sizes: retry single-threaded
                    {
                        sws_freeContext(sws);
                        sws = sws_alloc_context();
                        av_opt_set_int(sws, "srcw", sw, 0);
                        av_opt_set_int(sws, "srch", sh, 0);
                        av_opt_set_int(sws, "src_format", sfmt, 0);
                        av_opt_set_int(sws, "dstw", dw, 0);
                        av_opt_set_int(sws, "dsth", dh, 0);
                        av_opt_set_int(sws, "dst_format", AV_PIX_FMT_RGBA, 0);
                        av_opt_set_int(sws, "sws_flags", SWS_BILINEAR, 0);
                        sws_rc = sws_init_context(sws, nullptr, nullptr);
                        if (sws_rc >= 0) PPL_W("video", "swscale %dx%d fmt %d: single-threaded (sliced init refused)", sw, sh, sfmt);
                    }
                    if (sws_rc < 0)
                    {
                        static int s_last_fail = -1000; // v9.32: once per format, not once per frame
                        if (s_last_fail != sfmt * 100000 + sw)
                            PPL_E("video", "swscale non inizializzato %dx%d fmt %d -> %d (rc %d)", sw, sh, sfmt, dw, sws_rc);
                        s_last_fail = sfmt * 100000 + sw;
                        sws_freeContext(sws);
                        sws = nullptr;
                        continue;
                    }
                    {   // v7.31: matrice e gamma del fotogramma (prima sempre BT.601)
                        int cs = SWS_CS_ITU709;
                        switch (frm->colorspace)
                        {
                        case AVCOL_SPC_BT709: cs = SWS_CS_ITU709; break;
                        case AVCOL_SPC_BT2020_NCL:
                        case AVCOL_SPC_BT2020_CL: cs = SWS_CS_BT2020; break;
                        case AVCOL_SPC_SMPTE170M:
                        case AVCOL_SPC_BT470BG: cs = SWS_CS_ITU601; break;
                        default: cs = sh >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601; break;
                        }
                        const int src_full = frm->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
                        sws_setColorspaceDetails(sws, sws_getCoefficients(cs), src_full,
                                                 sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
                        const int trc = frm->color_trc == AVCOL_TRC_SMPTE2084      ? 1
                                        : frm->color_trc == AVCOL_TRC_ARIB_STD_B67 ? 2
                                                                                    : 0;
                        hdr_trc_ = trc;
                        PPL_I("video", "colore: matrice %s, gamma %s, %s",
                              cs == SWS_CS_BT2020 ? "BT.2020" : cs == SWS_CS_ITU709 ? "BT.709" : "BT.601",
                              src_full ? "piena" : "limitata", trc == 1 ? "HDR10 (PQ)" : trc == 2 ? "HLG" : "SDR");
                    }
                    PPL_I("video", "uscita %dx%d da %dx%d (%s)", dw, dh, sw, sh,
                          av_get_pix_fmt_name(static_cast<AVPixelFormat>(sfmt)));
                }
                AVFrame *out = av_frame_alloc();
                out->format = AV_PIX_FMT_RGBA;
                out->width = dw;
                out->height = dh;
                if (av_frame_get_buffer(out, 32) < 0 || sws_scale_frame(sws, out, frm) < 0)
                {
                    av_frame_free(&out);
                    continue;
                }
                std::unique_lock<std::mutex> lk(fq_mu_);
                fq_cv_.wait(lk, [&] {
                    return stop_.load() || fq_.size() < kMaxFrames || p.gen != gen_.load();
                });
                if (stop_ || p.gen != gen_.load())
                {
                    av_frame_free(&out);
                    break;
                }
                fq_.push_back(Frame{out, pts});
                if (target >= 0)
                    seek_target_ = -1.0;
            }
        }
        sws_freeContext(sws);
        // v1.005: frm may reference HW decoder buffers (data[] set, no buf[]
        // refs), so av_frame_free only clears pointers - safe. Close HW last.
        if (frm) { frm->data[0] = frm->data[1] = nullptr; frm->linesize[0] = frm->linesize[1] = 0; }
        av_frame_free(&frm);
        hw_fallback("stream ended");
    }

    std::string url_;
    mutable std::mutex err_mu_;
    std::string error_;
    std::atomic<bool> stop_{false}, opened_{false}, opening_{false}, failed_{false}, eof_{false};
    std::atomic<bool> light_{false}; // v9.68: picture-in-picture: skip the deblocking filter (less CPU)
    std::atomic<int> a_pkts_{0}, a_frames_{0}, a_errs_{0}; // v9.70: audio diagnostics
    std::atomic<long long> copy_us_{0};
    std::atomic<long long> rx_bytes_{0}; // v9.71
    std::atomic<long long> rx_total_{0}; // v9.76: never reset
    std::atomic<bool> skipping_{false};  // v9.72: decoder is skipping non-reference frames
    std::atomic<int> skip_n_{0};
    std::atomic<long long> dec_us_{0};
    std::chrono::steady_clock::time_point stat_t_{};
    std::chrono::steady_clock::time_point first_present_t_{};
    std::atomic<bool> paused_{false}, thread_on_{false}, demux_done_{false}, video_done_{true}, feed_done_{true};
    std::atomic<double> start_at_{0.0}, seek_req_{-1.0}, seek_target_{-1.0}, speed_{1.0};
    std::atomic<double> dur_{0.0}, shown_pts_{0.0}, audio_end_pts_{-1.0};
    std::atomic<int> sel_audio_req_{INT_MIN}, sel_sub_req_{INT_MIN}, cur_audio_{-1}, cur_sub_{-1};
    std::atomic<int> gen_{0};
    std::atomic<int> hdr_trc_{0}; // v7.31
    std::atomic<unsigned long long> late_drops_{0};
    // v7.39: orologio levigato (usato solo da grab_video, sotto fq_mu_) e statistiche
    mutable bool sm_valid_ = false;
    mutable double sm_clk_ = 0.0;
    mutable std::chrono::steady_clock::time_point sm_t_{};
    unsigned long long shown_n_ = 0;
    double speed_applied_ = 1.0, paused_clock_ = 0.0;
    std::uint64_t t_open_ms_ = 0;

    // ffmpeg (solo thread demux, tranne vdec_ usato dal thread video)
    AVFormatContext *fmt_ = nullptr;

  public:
    struct Chapter { double start = 0, end = 0; std::string title; }; // v8.11
    std::vector<Chapter> chapters() const
    {
        std::lock_guard<std::mutex> lk(chap_mu_);
        return chapters_;
    }
    void set_night(bool on) { night_.store(on); } // v8.11: night mode compressor
    void set_crossfeed(bool on) { crossfeed_.store(on); } // v8.19: headphone mode

  private:
    mutable std::mutex chap_mu_;
    std::vector<Chapter> chapters_;
    std::atomic<bool> night_{false};
    std::atomic<bool> crossfeed_{false};
    float cf_l_ = 0.0f, cf_r_ = 0.0f;
    // v8.19: headphone crossfeed - each ear also hears the other channel, low-passed (~700 Hz)
    // and quieter, like speakers in a room. Interleaved stereo s16, audio thread only.
    void crossfeed_process(float *p, int frames) // v8.38: float samples (the player's format)
    {
        const float a = 0.087f; // one-pole low-pass at ~700 Hz for 48 kHz
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i], r = p[2 * i + 1];
            cf_l_ += a * (l - cf_l_);
            cf_r_ += a * (r - cf_r_);
            p[2 * i] = std::clamp(l * 0.78f + cf_r_ * 0.22f, -0.98f, 0.98f);
            p[2 * i + 1] = std::clamp(r * 0.78f + cf_l_ * 0.22f, -0.98f, 0.98f);
        }
    }
    float night_env_ = 0.0f;
    TimeStretch stretch_;       // v8.38
    std::vector<float> sbuf_;   // v8.38: stretched output
    // v8.11: gentle compressor on interleaved stereo s16 (audio thread only)
    void night_process(float *p, int frames) // v8.38: float samples (the player's format)
    {
        const float thr = 0.18f, ratio = 3.0f, makeup = 1.8f;
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i], r = p[2 * i + 1];
            const float peak = std::max(std::fabs(l), std::fabs(r));
            const float a = peak > night_env_ ? 0.02f : 0.0005f; // fast attack, slow release
            night_env_ += (peak - night_env_) * a;
            float g = 1.0f;
            if (night_env_ > thr)
                g = (thr + (night_env_ - thr) / ratio) / night_env_;
            g *= makeup;
            p[2 * i] = std::clamp(l * g, -0.98f, 0.98f);
            p[2 * i + 1] = std::clamp(r * g, -0.98f, 0.98f);
        }
    }
    AVIOContext *avio_ = nullptr;   // v8.09: I/O personalizzato (lettura in anticipo)
    ReadAhead *ra_ = nullptr;
    CurlIO *cio_ = nullptr; // v9.52: http(s) through libcurl

    // v10.03: remote HLS (Twitch, Kick, Dailymotion...) - FFmpeg's own https failed in ~80 ms ("Input/output error",
    // log #64 on usher.ttvnw.net) while PS Play's libcurl reaches those hosts. On the retry every URL the HLS demuxer
    // opens (master, variant playlists, segments) goes through a CurlIO.
    static int curl_io_open(AVFormatContext *s, AVIOContext **pb, const char *url, int flags, AVDictionary **options)
    {
        if (!url || (std::strncmp(url, "http://", 7) != 0 && std::strncmp(url, "https://", 8) != 0))
            return s->opaque ? static_cast<VideoPlayer *>(s->opaque)->default_io_open_(s, pb, url, flags, options) : AVERROR(EIO);
        auto *cio = new CurlIO();
        if (s->opaque) cio->intr = &static_cast<VideoPlayer *>(s->opaque)->stop_;
        if (!cio->open(url, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36"))
        {
            delete cio;
            return AVERROR(EIO);
        }
        const int bs = 64 << 10;
        auto *buf = static_cast<unsigned char *>(av_malloc(bs));
        *pb = avio_alloc_context(buf, bs, 0, cio, &CurlIO::read_cb, nullptr, &CurlIO::seek_cb);
        if (!*pb) { av_free(buf); delete cio; return AVERROR(ENOMEM); }
        return 0;
    }
    static int curl_io_close(AVFormatContext *s, AVIOContext *pb)
    {
        (void)s;
        if (!pb) return 0;
        if (pb->write_flag == 0 && pb->opaque && pb->read_packet == &CurlIO::read_cb)
        {
            delete static_cast<CurlIO *>(pb->opaque);
            av_freep(&pb->buffer);
            avio_context_free(&pb);
            return 0;
        }
        avio_closep(&pb);
        return 0;
    }
    int (*default_io_open_)(AVFormatContext *, AVIOContext **, const char *, int, AVDictionary **) = nullptr;
    bool hls_curl_ = false; // v10.03
    bool use_curl_ = false;          // v9.70: libcurl only after FFmpeg's http failed
    bool demux_open_retry_ = false;  // v9.70
    void release_readahead()
    {
        if (avio_)
        {
            av_freep(&avio_->buffer);
            avio_context_free(&avio_);
        }
        delete ra_;
        ra_ = nullptr;
        delete cio_; // v9.52
        cio_ = nullptr;
    }

  public:
    // v8.05: posizione di lettura approssimata del demuxer (per lo streaming da torrent)
    long long read_pos() const
    {
        const AVFormatContext *f = fmt_;
        return (f && f->pb) ? static_cast<long long>(f->pb->pos) : -1;
    }

  private:
    AVCodecContext *vdec_ = nullptr, *adec_ = nullptr, *sdec_ = nullptr;
    // v1.005: hardware decode (sceVideodec2). hw_ is open only when the stream
    // is 8-bit H.264/HEVC and the console offers the decoder; else it stays
    // closed and the ffmpeg software path above runs as before.
    psplay::PpHwDecoder hw_;
    AVBSFContext *hw_bsf_ = nullptr; // mp4→Annex-B for the HW decoder
    bool hw_enabled_ = false;        // user toggle (Settings, opt-in); software if false
    bool hw_active_ = false;         // this stream is being HW-decoded
    SwrContext *swr_ = nullptr;
    int vs_ = -1;
    bool has_audio_ = false;

    std::mutex vq_mu_;
    std::condition_variable vq_cv_;
    std::deque<Pkt> vq_;

    mutable std::mutex fq_mu_;
    std::condition_variable fq_cv_;
    std::deque<Frame> fq_;
    bool audio_started_ = false, presented_any_ = false, wall_started_ = false; // sotto fq_mu_
    pp_clock wall_{};

    mutable std::mutex sub_mu_;
    std::vector<SubCue> cues_, ext_cues_;
    std::string ext_source_;
    std::vector<MediaTrack> audio_tracks_, sub_tracks_;
    std::vector<std::string> sub_pref_;
    std::vector<std::vector<std::string>> audio_pref_; // v7.39
    bool sub_any_ = false;

    std::string codec_v_, codec_a_;
    int fw_ = 0, fh_ = 0;
};

} // namespace psplay
