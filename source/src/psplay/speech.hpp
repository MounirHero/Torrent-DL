// v8.58: screen reader voice - espeak-ng (built for the PS5 by tools/libbuild/build_espeak.sh; voice data
// for Italian and English compiled on the PC by tools/libbuild/build_espeak_data.sh, shipped in assets).
// One worker thread owns espeak-ng (it is not thread-safe). say() replaces whatever is pending or being
// spoken: the synthesis callback sees the new generation and stops, and the ring is flushed. Audio goes
// 22050 Hz mono -> 48000 Hz stereo float (continuous linear resampler, no clicks between chunks) into a
// StreamRing that the app attaches to mixer stream 2.
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <espeak-ng/speak_lib.h>
#include "audio/stream_ring.hpp"

namespace psplay
{
class Speech
{
  public:
    explicit Speech(std::string data_parent) : data_(std::move(data_parent)) {}
    ~Speech()
    {
        { std::lock_guard<std::mutex> lk(mx_); quit_ = true; }
        gen_.fetch_add(1);
        cv_.notify_all();
        if (th_.joinable()) th_.join();
    }
    hui::audio::StreamRing &ring() { return ring_; }
    // speak text with a voice ("it", "en"); replaces anything pending or playing
    void say(const std::string &text, const std::string &voice)
    {
        if (!th_.joinable()) th_ = std::thread([this] { run(); });
        {
            std::lock_guard<std::mutex> lk(mx_);
            pending_ = text;
            voice_ = voice;
            has_ = true;
        }
        gen_.fetch_add(1);       // stops the current sentence
        ring_.request_flush();   // and drops what is still buffered
        cv_.notify_all();
    }
    bool busy() const { return speaking_.load() || ring_.available() > 0; }
    bool failed() const { return failed_.load(); }

  private:
    static inline Speech *self_ = nullptr;
    static int on_audio(short *wav, int n, espeak_EVENT *)
    {
        Speech *s = self_;
        if (!s || s->gen_.load() != s->cur_gen_) return 1; // a newer sentence: stop this one
        if (!wav || n <= 0) return 0;
        // 22050 -> 48000 Hz, mono -> stereo, continuous across chunks
        const double step = 22050.0 / 48000.0;
        std::vector<float> out;
        out.reserve(static_cast<std::size_t>(n / step + 4) * 2);
        for (int i = 0; i < n; ++i)
        {
            const float cur = wav[i] / 32768.0f;
            while (s->phase_ < 1.0)
            {
                const float v = s->prev_ + (cur - s->prev_) * static_cast<float>(s->phase_);
                out.push_back(v); out.push_back(v);
                s->phase_ += step;
            }
            s->phase_ -= 1.0;
            s->prev_ = cur;
        }
        std::size_t done = 0, frames = out.size() / 2;
        while (done < frames)
        {
            if (s->gen_.load() != s->cur_gen_) return 1;
            done += s->ring_.write(out.data() + done * 2, frames - done);
            if (done < frames) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return 0;
    }
    void run()
    {
        self_ = this;
        if (espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, data_.c_str(), 0) <= 0) { failed_.store(true); return; }
        espeak_SetSynthCallback(on_audio);
        std::string cur_voice;
        for (;;)
        {
            std::string text, voice;
            {
                std::unique_lock<std::mutex> lk(mx_);
                cv_.wait(lk, [this] { return has_ || quit_; });
                if (quit_) break;
                text = pending_; voice = voice_; has_ = false;
                cur_gen_ = gen_.load();
            }
            if (voice != cur_voice) { espeak_SetVoiceByName(voice.c_str()); cur_voice = voice; }
            phase_ = 0.0; prev_ = 0.0f;
            speaking_.store(true);
            espeak_Synth(text.c_str(), text.size() + 1, 0, POS_CHARACTER, 0, espeakCHARS_UTF8, nullptr, nullptr);
            speaking_.store(false);
        }
        espeak_Terminate();
    }
    std::string data_;
    std::thread th_;
    std::mutex mx_;
    std::condition_variable cv_;
    std::string pending_, voice_;
    bool has_ = false, quit_ = false;
    std::atomic<unsigned> gen_{0};
    unsigned cur_gen_ = 0;
    std::atomic<bool> speaking_{false}, failed_{false};
    double phase_ = 0.0;
    float prev_ = 0.0f;
    hui::audio::StreamRing ring_{1u << 19}; // ~11 s at 48 kHz
};
} // namespace psplay
