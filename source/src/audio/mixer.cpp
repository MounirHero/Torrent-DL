// ps5-homebrew-ui - Real-time stereo mixer (48 kHz, S16 output).
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio/mixer.hpp"

#include <algorithm>
#include <cmath>

namespace hui::audio
{

namespace
{

constexpr double kTwoPi = 6.283185307179586;
// Per-sample smoothing toward target gains (about 5 ms), avoiding zipper noise.
constexpr float kGainSmoothing = 0.004f;

void pan_gains(float pan, float *left, float *right)
{
    const float clamped = std::clamp(pan, -1.0f, 1.0f);
    const float angle = (clamped + 1.0f) * 0.25f * 3.14159265f;
    *left = std::cos(angle) * 1.41421356f;
    *right = std::sin(angle) * 1.41421356f;
}

} // namespace

Mixer::Mixer()
{
    bus_gain_.fill(1.0f);
    bus_target_.fill(1.0f);
}

bool Mixer::post(const Command &command)
{
    const std::size_t head = head_.load(std::memory_order_relaxed);
    const std::size_t next = (head + 1) % kQueue;
    if (next == tail_.load(std::memory_order_acquire))
    {
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    queue_[head] = command;
    head_.store(next, std::memory_order_release);
    return true;
}

bool Mixer::play_clip(const Clip *clip, const PlayParams &params)
{
    if (clip == nullptr || clip->samples == nullptr || clip->frames == 0)
        return false;
    Command command;
    command.type = CommandType::clip;
    command.clip = clip;
    command.params = params;
    return post(command);
}

bool Mixer::play_tone(const Tone &tone, const PlayParams &params)
{
    Command command;
    command.type = CommandType::tone;
    command.tone = tone;
    command.params = params;
    return post(command);
}

bool Mixer::set_bus_gain(Bus bus, float gain)
{
    Command command;
    command.type = CommandType::bus_gain;
    command.params.bus = bus;
    command.value = gain;
    return post(command);
}

bool Mixer::set_master_gain(float gain)
{
    Command command;
    command.type = CommandType::master_gain;
    command.value = gain;
    return post(command);
}

bool Mixer::set_stream_gain(std::size_t slot, float gain, float seconds)
{
    if (slot >= kStreams)
        return false;
    Command command;
    command.type = CommandType::stream_gain;
    command.slot = slot;
    command.value = gain;
    command.seconds = seconds;
    return post(command);
}

bool Mixer::swap_stream(std::size_t slot, StreamRing *ring)
{
    if (slot >= kStreams)
        return false;
    Command command;
    command.type = CommandType::stream_swap;
    command.slot = slot;
    command.ring = ring;
    return post(command);
}

bool Mixer::stop_all()
{
    Command command;
    command.type = CommandType::stop_all;
    return post(command);
}

Mixer::Voice &Mixer::allocate_voice()
{
    Voice *oldest = &voices_[0];
    for (Voice &voice : voices_)
    {
        if (!voice.active)
            return voice;
        if (voice.age < oldest->age)
            oldest = &voice;
    }
    return *oldest; // steal the oldest voice
}

void Mixer::apply(const Command &command)
{
    switch (command.type)
    {
    case CommandType::clip:
    case CommandType::tone:
    {
        Voice &voice = allocate_voice();
        voice = Voice{};
        voice.active = true;
        voice.is_tone = command.type == CommandType::tone;
        voice.clip = command.clip;
        voice.tone = command.tone;
        voice.params = command.params;
        voice.age = ++voice_clock_;
        pan_gains(command.params.pan, &voice.left, &voice.right);
        break;
    }
    case CommandType::bus_gain:
        bus_target_[static_cast<std::size_t>(command.params.bus)] =
            std::clamp(command.value, 0.0f, 1.0f);
        break;
    case CommandType::master_gain:
        master_target_ = std::clamp(command.value, 0.0f, 1.0f);
        break;
    case CommandType::stop_all:
        for (Voice &voice : voices_)
            voice.active = false;
        break;
    case CommandType::stream_swap:
        streams_[command.slot] = command.ring;
        break;
    case CommandType::stream_gain:
    {
        const float target = std::clamp(command.value, 0.0f, 1.0f);
        stream_target_[command.slot] = target;
        const float distance = std::fabs(target - stream_gain_[command.slot]);
        stream_step_[command.slot] =
            command.seconds > 0.0f ? distance / (command.seconds * kSampleRate) : distance;
        break;
    }
    }
}

float Mixer::tone_sample(Voice &voice)
{
    const Tone &tone = voice.tone;
    const double t = voice.position;
    if (t >= tone.seconds)
    {
        voice.active = false;
        return 0.0f;
    }
    const double progress = t / std::max(1e-6f, tone.seconds);
    const double hz =
        (tone.start_hz + (tone.end_hz - tone.start_hz) * progress) * voice.params.pitch;
    voice.phase += hz / kSampleRate;
    voice.phase -= std::floor(voice.phase);
    const double p = voice.phase;
    double value = 0.0;
    switch (tone.wave)
    {
    case Wave::sine:
        value = std::sin(kTwoPi * p);
        break;
    case Wave::triangle:
        value = 4.0 * std::fabs(p - 0.5) - 1.0;
        break;
    case Wave::soft_square:
        value = std::tanh(3.0 * std::sin(kTwoPi * p)) * 0.8;
        break;
    }
    double envelope = 1.0;
    if (tone.attack > 0.0f && t < tone.attack)
        envelope = t / tone.attack;
    const double remaining = tone.seconds - t;
    if (tone.release > 0.0f && remaining < tone.release)
        envelope = std::min(envelope, remaining / tone.release);
    voice.position += 1.0 / kSampleRate;
    return static_cast<float>(value * envelope);
}

float Mixer::limit(float sample)
{
    const float magnitude = std::fabs(sample);
    if (magnitude <= kKnee)
        return sample;
    const float range = kCeiling - kKnee;
    const float shaped = kKnee + range * std::tanh((magnitude - kKnee) / range);
    return sample < 0.0f ? -shaped : shaped;
}

void Mixer::render(std::int16_t *out, int frames)
{
    // Drain commands posted since the last grain.
    std::size_t tail = tail_.load(std::memory_order_relaxed);
    const std::size_t head = head_.load(std::memory_order_acquire);
    while (tail != head)
    {
        apply(queue_[tail]);
        tail = (tail + 1) % kQueue;
    }
    tail_.store(tail, std::memory_order_release);

    // Long requests (host tests) are mixed in stream-buffer-sized chunks.
    while (frames > static_cast<int>(kMaxGrain))
    {
        render_chunk(out, static_cast<int>(kMaxGrain));
        out += kMaxGrain * 2;
        frames -= static_cast<int>(kMaxGrain);
    }
    render_chunk(out, frames);

    int active = 0;
    for (const Voice &voice : voices_)
        active += voice.active ? 1 : 0;
    active_.store(active, std::memory_order_relaxed);
}

int Mixer::tap(float *dst, int n) const // v8.86
{
    if (!dst || n <= 0) return 0;
    if (n > 4096) n = 4096;
    const std::uint32_t end = tap_pos_.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        dst[i] = tap_[(end - static_cast<std::uint32_t>(n) + static_cast<std::uint32_t>(i)) & 4095u];
    return n;
}

void Mixer::render_chunk(std::int16_t *out, int frames)
{
    // Pull this grain from each music stream; a short read plays silence.
    for (std::size_t s = 0; s < kStreams; ++s)
    {
        auto &buffer = stream_buffer_[s];
        std::size_t got = 0;
        if (streams_[s] != nullptr)
            got = streams_[s]->read(buffer.data(), static_cast<std::size_t>(frames));
        if (got < static_cast<std::size_t>(frames))
        {
            std::fill(buffer.begin() + static_cast<std::ptrdiff_t>(got * 2),
                      buffer.begin() + frames * 2, 0.0f);
            if (streams_[s] != nullptr && stream_gain_[s] > 0.0f)
                underruns_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    for (int frame = 0; frame < frames; ++frame)
    {
        for (std::size_t bus = 0; bus < bus_gain_.size(); ++bus)
            bus_gain_[bus] += (bus_target_[bus] - bus_gain_[bus]) * kGainSmoothing;
        master_gain_ += (master_target_ - master_gain_) * kGainSmoothing;

        float left = 0.0f;
        float right = 0.0f;
        for (Voice &voice : voices_)
        {
            if (!voice.active)
                continue;
            float l = 0.0f;
            float r = 0.0f;
            if (voice.is_tone)
            {
                const float s = tone_sample(voice);
                l = s;
                r = s;
            }
            else
            {
                const std::size_t index = static_cast<std::size_t>(voice.position);
                if (index + 1 >= voice.clip->frames)
                {
                    voice.active = false;
                    continue;
                }
                const float fraction =
                    static_cast<float>(voice.position - static_cast<double>(index));
                const float *a = voice.clip->samples + index * 2;
                const float *b = a + 2;
                l = a[0] + (b[0] - a[0]) * fraction;
                r = a[1] + (b[1] - a[1]) * fraction;
                voice.position += voice.params.pitch;
            }
            const float gain =
                voice.params.gain * bus_gain_[static_cast<std::size_t>(voice.params.bus)];
            left += l * gain * voice.left;
            right += r * gain * voice.right;
        }
        const float music = bus_gain_[static_cast<std::size_t>(Bus::music)];
        float ml = 0.0f, mr = 0.0f, tm = 0.0f; // v8.86: tm = music only, for the tap
        for (std::size_t s = 0; s < kStreams; ++s)
        {
            float &gain = stream_gain_[s];
            const float target = stream_target_[s];
            if (gain != target)
                gain = gain < target ? std::min(target, gain + stream_step_[s])
                                     : std::max(target, gain - stream_step_[s]);
            if (gain <= 0.0f)
                continue;
            float sl = stream_buffer_[s][static_cast<std::size_t>(frame) * 2];
            float sr = stream_buffer_[s][static_cast<std::size_t>(frame) * 2 + 1];
            if (s == 0 && karaoke_.load(std::memory_order_relaxed)) // v8.20: karaoke
            {
                const float mid = (sl + sr) * 0.5f;
                kara_lp_ += 0.0194f * (mid - kara_lp_); // ~150 Hz: keep bass and kick in the centre
                const float voice = mid - kara_lp_;
                sl -= voice * 0.92f;
                sr -= voice * 0.92f;
            }
            if (s < 2) tm += (sl + sr) * 0.5f * gain * music; // v8.86: not the screen reader (stream 2)
            ml += sl * gain * music;
            mr += sr * gain * music;
        }
        { // v8.86: music tap
            const std::uint32_t p = tap_pos_.load(std::memory_order_relaxed);
            tap_[p & 4095u] = tm;
            tap_pos_.store(p + 1u, std::memory_order_release);
        }
        if (frame == 0 && eq_pending_.exchange(false, std::memory_order_acq_rel)) // v10.02: new curve, between blocks
        {
            for (int b = 0; b < kEqBands; ++b)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const Biquad keep = eq_[b][ch];
                    eq_[b][ch] = eq_next_[b][ch];
                    eq_[b][ch].x1 = keep.x1; eq_[b][ch].x2 = keep.x2; eq_[b][ch].y1 = keep.y1; eq_[b][ch].y2 = keep.y2;
                }
            eq_pre_ = eq_pre_next_;
        }
        if (eq_preset_ > 0) // v7.1; v10.02: 10-band graphic equalizer with preamp
        {
            ml *= eq_pre_;
            mr *= eq_pre_;
            for (int b = 0; b < kEqBands; ++b)
            {
                ml = eq_[b][0].process(ml);
                mr = eq_[b][1].process(mr);
            }
        }
        left += ml;
        right += mr;
        left = limit(left * master_gain_);
        right = limit(right * master_gain_);
        out[frame * 2] = static_cast<std::int16_t>(std::lrint(left * 32767.0f));
        out[frame * 2 + 1] = static_cast<std::int16_t>(std::lrint(right * 32767.0f));
    }
}

void Mixer::set_eq(int preset)
{
    // v10.02: the old presets as 10-band curves (31 62 125 250 500 1k 2k 4k 8k 16k Hz)
    static const float kPre[4][kEqBands] = {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},           // FLAT
        {-6, -6, -4, -2, 0, 2, 4, 4, 2, -1},      // VOICE
        {5, 5, 4, 3, 1, 0, 1, 2, 3, 3},           // CINEMA
        {-10, -10, -8, -6, -3, -2, -2, -3, -4, -4}, // NIGHT
    };
    set_eq_bands(kPre[preset & 3], 0.0f);
}

void Mixer::set_eq_bands(const float *db, float preamp_db)
{
    static const float kHz[kEqBands] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    bool any = preamp_db != 0.0f;
    for (int b = 0; b < kEqBands; ++b)
    {
        const float g = std::clamp(db[b], -12.0f, 12.0f);
        any = any || g != 0.0f;
        // RBJ peaking, Q = 1.41 (one octave), at 48 kHz
        const float A = std::pow(10.0f, g / 40.0f);
        const float w = 2.0f * 3.14159265f * kHz[b] / 48000.0f;
        const float alpha = std::sin(w) / (2.0f * 1.41f);
        const float cw = std::cos(w);
        const float b0 = 1 + alpha * A, b1 = -2 * cw, b2 = 1 - alpha * A;
        const float a0 = 1 + alpha / A, a1 = -2 * cw, a2 = 1 - alpha / A;
        for (int ch = 0; ch < 2; ++ch)
        {
            Biquad &q = eq_next_[b][ch];
            q.b0 = b0 / a0;
            q.b1 = b1 / a0;
            q.b2 = b2 / a0;
            q.a1 = a1 / a0;
            q.a2 = a2 / a0;
        }
    }
    eq_pre_next_ = std::pow(10.0f, std::clamp(preamp_db, -12.0f, 12.0f) / 20.0f);
    eq_preset_ = any ? 1 : 0;
    eq_pending_.store(true, std::memory_order_release);
}

} // namespace hui::audio
