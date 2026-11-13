// v8.38: change the speed of audio without changing its pitch (WSOLA), interleaved stereo float.
// Frames of 20 ms overlap by half; each new frame is taken from the input at the nominal position
// moved by up to +/-5 ms to the point that best continues the previous frame (cross-correlation),
// then cross-faded. Tempo 1.0 is not processed (callers bypass it).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace psplay
{
class TimeStretch
{
  public:
    static constexpr int kOverlap = 480;          // 10 ms at 48 kHz
    static constexpr int kFrame = kOverlap * 2;   // 20 ms
    static constexpr int kSeek = 240;             // +/- 5 ms search

    void reset()
    {
        in_.clear();
        out_.clear();
        tail_.assign(static_cast<std::size_t>(kOverlap) * 2, 0.0f);
        have_tail_ = false;
        pos_ = 0.0;
    }
    void set_tempo(double t) { tempo_ = std::clamp(t, 0.25, 4.0); }
    // add input; produced output is appended to out (interleaved stereo)
    void process(const float *in, int frames, std::vector<float> &out)
    {
        if (tail_.empty()) reset();
        in_.insert(in_.end(), in, in + static_cast<std::size_t>(frames) * 2);
        const int hop_out = kOverlap;
        for (;;)
        {
            const int base = static_cast<int>(pos_);
            const int avail = static_cast<int>(in_.size() / 2);
            if (base + kSeek + kFrame >= avail) break;
            int best = 0;
            if (have_tail_)
            {
                double best_c = -1e30;
                const int lo = base - kSeek < 0 ? -base : -kSeek;
                for (int k = lo; k <= kSeek; k += 2)
                {
                    const float *s = &in_[static_cast<std::size_t>(base + k) * 2];
                    double c = 0.0;
                    for (int i = 0; i < kOverlap; i += 4)
                        c += (s[i * 2] + s[i * 2 + 1]) * (tail_[static_cast<std::size_t>(i) * 2] + tail_[static_cast<std::size_t>(i) * 2 + 1]);
                    if (c > best_c) { best_c = c; best = k; }
                }
            }
            const float *seg = &in_[static_cast<std::size_t>(base + best) * 2];
            // cross-fade previous tail -> start of this segment
            for (int i = 0; i < kOverlap; ++i)
            {
                const float w = have_tail_ ? static_cast<float>(i) / kOverlap : 1.0f;
                for (int ch = 0; ch < 2; ++ch)
                    out.push_back(tail_[static_cast<std::size_t>(i) * 2 + ch] * (1.0f - w) + seg[i * 2 + ch] * w);
            }
            std::copy(seg + kOverlap * 2, seg + kFrame * 2, tail_.begin()); // next tail
            have_tail_ = true;
            pos_ += hop_out * tempo_;
            // drop consumed input, keeping room for the backward search
            const int drop = static_cast<int>(pos_) - kSeek;
            if (drop > 4096)
            {
                in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(drop) * 2);
                pos_ -= drop;
            }
        }
    }

  private:
    std::vector<float> in_, out_, tail_;
    bool have_tail_ = false;
    double pos_ = 0.0, tempo_ = 1.0;
};
} // namespace psplay
