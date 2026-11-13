# v8.86 (a): a background that reacts to the music.
#  - Mixer: a tap of the music (streams 0 and 1, not the screen reader's voice on stream 2) - the last 4096 mono samples in
#    a ring written by the audio thread with one atomic index; Mixer::tap() copies the newest n for the interface (a torn
#    sample only shows on screen).
#  - Background 12 "Music": 32 Goertzel bands 40 Hz - 12 kHz on the newest 1024 samples (Hann window) each frame, fast
#    attack / slow decay; a circular 64-bar spectrum in the theme colours, a centre that pulses on the beat (energy above
#    its recent average), a faint spectrum along the bottom and particles that speed up with the music; slow breathing
#    when nothing plays. projectM is not used (a large C++ / GLSL library: new shaders are a risk on the PS5's shader
#    compiler, which was among the v8.74 crash causes).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/audio/mixer.hpp')
h = rep(h, '''    void render(std::int16_t *out, int frames);''', '''    void render(std::int16_t *out, int frames);
    // v8.86: the newest n mono samples of the music (streams 0 and 1) for visualisations; returns how many were copied
    int tap(float *dst, int n) const;''')
h = rep(h, '''    std::atomic<std::uint64_t> underruns_{0};''', '''    std::atomic<std::uint64_t> underruns_{0};
    std::array<float, 4096> tap_{};                 // v8.86: music tap, written by the audio thread
    std::atomic<std::uint32_t> tap_pos_{0};''')
save('src/audio/mixer.hpp', h)
c = load('src/audio/mixer.cpp')
c = rep(c, '''        const float music = bus_gain_[static_cast<std::size_t>(Bus::music)];
        float ml = 0.0f, mr = 0.0f;''', '''        const float music = bus_gain_[static_cast<std::size_t>(Bus::music)];
        float ml = 0.0f, mr = 0.0f, tm = 0.0f; // v8.86: tm = music only, for the tap''')
c = rep(c, '''            ml += sl * gain * music;
            mr += sr * gain * music;
        }
        if (eq_preset_ > 0)''', '''            if (s < 2) tm += (sl + sr) * 0.5f * gain * music; // v8.86: not the screen reader (stream 2)
            ml += sl * gain * music;
            mr += sr * gain * music;
        }
        { // v8.86: music tap
            const std::uint32_t p = tap_pos_.load(std::memory_order_relaxed);
            tap_[p & 4095u] = tm;
            tap_pos_.store(p + 1u, std::memory_order_release);
        }
        if (eq_preset_ > 0)''')
c = rep(c, '''void Mixer::render_chunk(std::int16_t *out, int frames)
{''', '''int Mixer::tap(float *dst, int n) const // v8.86
{
    if (!dst || n <= 0) return 0;
    if (n > 4096) n = 4096;
    const std::uint32_t end = tap_pos_.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        dst[i] = tap_[(end - static_cast<std::uint32_t>(n) + static_cast<std::uint32_t>(i)) & 4095u];
    return n;
}

void Mixer::render_chunk(std::int16_t *out, int frames)
{''')
save('src/audio/mixer.cpp', c)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 11); // v8.16: 7 = last game; v8.85: 8..11''',
           '''if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 12); // v8.16: 7 = last game; v8.85: 8..11; v8.86: 12''')
s = rep(s, '''{T("Animated background", "Sfondo animato"), &anim_bg_, 0, 11, nullptr}, // v7.90; v8.16: + last game; v8.85: + 4''',
           '''{T("Animated background", "Sfondo animato"), &anim_bg_, 0, 12, nullptr}, // v7.90; v8.16: + last game; v8.85: + 4; v8.86: + music''')
s = rep(s, '''else if (k == "anim") anim_bg_ = std::clamp(std::atoi(val.c_str()), 0, 11);''', '''else if (k == "anim") anim_bg_ = std::clamp(std::atoi(val.c_str()), 0, 12);''')
s = rep(s, '''                                                    : anim_bg_ == 11 ? "Matrix"''', '''                                                    : anim_bg_ == 11 ? "Matrix"
                                                    : anim_bg_ == 12 ? T("Music", "Musica")                 // v8.86''')
s = rep(s, '''        if (anim_bg_ == 11) // Matrix: falling glyph columns''', '''        if (anim_bg_ == 12) { draw_bg_music(list); return; } // v8.86
        if (anim_bg_ == 11) // Matrix: falling glyph columns''')
impl = r'''    // ================= v8.86: the music background =================
    mutable std::array<float, 32> viz_lv_{};
    mutable float viz_rms_ = 0.0f, viz_avg_ = 0.0f, viz_beat_ = 0.0f, viz_phase_ = 0.0f;
    mutable double viz_t_ = -1.0;
    void viz_update() const
    {
        if (viz_t_ == clock_) return;
        const float dt = viz_t_ < 0.0 ? 0.016f : std::clamp(static_cast<float>(clock_ - viz_t_), 0.0f, 0.1f);
        viz_t_ = clock_;
        static float buf[1024], win[1024];
        static bool win_ready = false;
        if (!win_ready) { for (int i = 0; i < 1024; ++i) win[i] = 0.5f - 0.5f * std::cos(6.2831853f * i / 1023.0f); win_ready = true; }
        const int n = context_.mixer ? context_.mixer->tap(buf, 1024) : 0;
        float rms = 0.0f;
        if (n == 1024)
        {
            for (int i = 0; i < 1024; ++i) rms += buf[i] * buf[i];
            rms = std::sqrt(rms / 1024.0f);
            for (int b = 0; b < 32; ++b) // Goertzel on 32 log-spaced bands
            {
                const float f = 40.0f * std::pow(300.0f, b / 31.0f);
                const float coeff = 2.0f * std::cos(6.2831853f * f / 48000.0f);
                float s1 = 0.0f, s2 = 0.0f;
                for (int i = 0; i < 1024; ++i) { const float s0 = buf[i] * win[i] + coeff * s1 - s2; s2 = s1; s1 = s0; }
                const float power = std::max(0.0f, s1 * s1 + s2 * s2 - coeff * s1 * s2);
                const float db = 20.0f * std::log10(std::sqrt(power) / 512.0f + 1e-7f);
                const float v = std::clamp((db + 70.0f) / 55.0f, 0.0f, 1.0f);
                viz_lv_[static_cast<std::size_t>(b)] = std::max(v, viz_lv_[static_cast<std::size_t>(b)] * 0.86f); // fast attack, slow decay
            }
        }
        else
            for (float &l : viz_lv_) l *= 0.86f;
        viz_rms_ = rms;
        viz_avg_ = viz_avg_ * 0.97f + rms * 0.03f;
        viz_beat_ = std::max(viz_beat_ * 0.9f, (rms > viz_avg_ * 1.4f && rms > 0.02f) ? 1.0f : 0.0f);
        viz_phase_ += dt * (1.0f + std::min(rms * 8.0f, 6.0f)); // particles speed up with the music
    }
    void draw_bg_music(gfx::DrawList &list) const
    {
        viz_update();
        const float W = 1920.0f, H = 1080.0f, cx = W * 0.5f, cy = H * 0.5f;
        const float t = static_cast<float>(clock_);
        list.gradient_rect({0, 0, W, H}, 0, palette_[0].value(), Color::rgb(0x02030a));
        const Color acc = palette_[1].value();
        auto hash = [](unsigned x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; };
        auto rnd = [&](unsigned i, unsigned k) { return static_cast<float>(hash(i * 2654435761U + k * 97U + 13U) & 0xFFFFFFu) / 16777216.0f; };
        for (unsigned i = 0; i < 90; ++i) // particles, faster with the music
        {
            const float sp = 12.0f + rnd(i, 2) * 28.0f;
            const float y = H + 30.0f - std::fmod(rnd(i, 3) * 1200.0f + viz_phase_ * sp, H + 60.0f);
            const float x = rnd(i, 1) * W + std::sin(t * 0.3f + i) * 20.0f, r = 1.5f + rnd(i, 4) * 3.0f;
            const float a = 0.2f + 0.4f * (0.5f + 0.5f * std::sin(t * 1.3f + i * 1.7f));
            list.circle(x, y, r, ((i % 3 == 0) ? acc : kWhite).with_alpha(a));
        }
        for (int b = 0; b < 32; ++b) // faint spectrum along the bottom
        {
            const float bw = W / 32.0f, hgt = 6.0f + viz_lv_[static_cast<std::size_t>(b)] * 220.0f;
            list.gradient_rect({b * bw + 3.0f, H - hgt, bw - 6.0f, hgt}, 4.0f, acc.with_alpha(0.0f), acc.with_alpha(0.28f));
        }
        const float idle = viz_rms_ < 0.004f ? std::sin(t * 0.8f) * 8.0f : 0.0f; // breathing when nothing plays
        const float r0 = 190.0f + viz_beat_ * 28.0f + idle;
        list.circle(cx, cy, r0 + 70.0f, acc.with_alpha(0.05f + 0.10f * viz_beat_));
        list.circle(cx, cy, r0 - 24.0f, Color::rgb(0x000000, 0.35f));
        list.ring(cx, cy, r0 - 10.0f, 3.0f, kWhite.with_alpha(0.35f + 0.3f * viz_beat_));
        for (int i = 0; i < 64; ++i) // circular spectrum, mirrored
        {
            const int b = i < 32 ? i : 63 - i;
            const float lv = viz_lv_[static_cast<std::size_t>(b)];
            const float a = (i / 64.0f) * 6.2831853f + 1.5707963f + t * 0.05f; // bass at the bottom
            const float len = 16.0f + lv * 300.0f;
            const float ca = std::cos(a), sa = std::sin(a);
            const float mixw = std::clamp(lv * 1.2f, 0.0f, 1.0f);
            const Color c2 = Color{acc.r + (1.0f - acc.r) * mixw, acc.g + (1.0f - acc.g) * mixw, acc.b + (1.0f - acc.b) * mixw, 0.85f};
            list.line(cx + ca * r0, cy + sa * r0, cx + ca * (r0 + len), cy + sa * (r0 + len), 9.0f, c2);
        }
    }
'''
s = rep(s, '    // ================= v8.85: switches and new animated backgrounds =================', impl + '    // ================= v8.85: switches and new animated backgrounds =================')
save('src/concepts/psplay.cpp', s)
print('patch_v886_a_music_bg: ok')
