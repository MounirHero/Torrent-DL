# v8.38 (a): speed with a natural voice (idea 91) + night/headphone modes fixed
#  - Mistake of mine in v8.11 and v8.19: the player's audio buffer is float (-1..1), but night mode
#    and headphone mode treated it as 16-bit integers: with either one on, video audio became noise.
#    (My PC tests used 16-bit samples, the format I assumed without checking the player.) Both now
#    work on floats.
#  - Playback speed changed the pitch (the resampler was told the audio was faster: "cartoon voice").
#    The resampler now always runs at the real rate and a WSOLA time-stretch (time_stretch.hpp)
#    changes the duration without changing the pitch. At 1x it is bypassed (sound identical).
#    Tested on the PC: 440 Hz stays 440 Hz at 0.75x, 1.25x, 1.5x and 2x, with the right duration.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'time_stretch.hpp'), os.path.join(ROOT, 'src/psplay/time_stretch.hpp'))
v = load('src/psplay/video_engine_ps5.hpp')
# filters on floats
v = rep(v, '''    void crossfeed_process(std::int16_t *p, int frames)
    {
        const float a = 0.087f; // one-pole low-pass at ~700 Hz for 48 kHz
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i] / 32768.0f, r = p[2 * i + 1] / 32768.0f;''', '''    void crossfeed_process(float *p, int frames) // v8.38: float samples (the player's format)
    {
        const float a = 0.087f; // one-pole low-pass at ~700 Hz for 48 kHz
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i], r = p[2 * i + 1];''')
v = rep(v, '''            const float ol = std::clamp(l * 0.78f + cf_r_ * 0.22f, -0.98f, 0.98f);
            const float orr = std::clamp(r * 0.78f + cf_l_ * 0.22f, -0.98f, 0.98f);
            p[2 * i] = static_cast<std::int16_t>(ol * 32767.0f);
            p[2 * i + 1] = static_cast<std::int16_t>(orr * 32767.0f);''', '''            p[2 * i] = std::clamp(l * 0.78f + cf_r_ * 0.22f, -0.98f, 0.98f);
            p[2 * i + 1] = std::clamp(r * 0.78f + cf_l_ * 0.22f, -0.98f, 0.98f);''')
v = rep(v, '''    void night_process(std::int16_t *p, int frames)
    {
        const float thr = 0.18f, ratio = 3.0f, makeup = 1.8f;
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i] / 32768.0f, r = p[2 * i + 1] / 32768.0f;''', '''    void night_process(float *p, int frames) // v8.38: float samples (the player's format)
    {
        const float thr = 0.18f, ratio = 3.0f, makeup = 1.8f;
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i], r = p[2 * i + 1];''')
v = rep(v, '''            const float ol = std::clamp(l * g, -0.98f, 0.98f), orr = std::clamp(r * g, -0.98f, 0.98f);
            p[2 * i] = static_cast<std::int16_t>(ol * 32767.0f);
            p[2 * i + 1] = static_cast<std::int16_t>(orr * 32767.0f);''', '''            p[2 * i] = std::clamp(l * g, -0.98f, 0.98f);
            p[2 * i + 1] = std::clamp(r * g, -0.98f, 0.98f);''')
# resampler at the real rate; the stretch does the tempo
v = rep(v, '''        const int in_rate = static_cast<int>(adec_->sample_rate * speed_applied_);''',
        '''        const int in_rate = adec_->sample_rate; // v8.38: pitch kept, time_stretch changes the tempo
        stretch_.reset();''')
v = rep(v, '''                        if (got <= 0)
                            continue;
                        if (night_.load()) // v8.11: night mode
                            night_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);
                        if (crossfeed_.load()) // v8.19: headphone mode
                            crossfeed_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);''', '''                        if (got <= 0)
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
                            crossfeed_process(outp, outn);''')
v = rep(v, '''                        std::size_t off = 0;
                        while (off < static_cast<std::size_t>(got) && !stop_)
                        {
                            const std::size_t w = ring_.write(abuf.data() + off * 2,
                                                              static_cast<std::size_t>(got) - off);
                            off += w;
                            if (off < static_cast<std::size_t>(got))
                                usleep(2000);
                        }''', '''                        std::size_t off = 0;
                        while (off < static_cast<std::size_t>(outn) && !stop_)
                        {
                            const std::size_t w = ring_.write(outp + off * 2,
                                                              static_cast<std::size_t>(outn) - off);
                            off += w;
                            if (off < static_cast<std::size_t>(outn))
                                usleep(2000);
                        }''')
v = rep(v, '''                        avcodec_flush_buffers(adec_);''', '''                        avcodec_flush_buffers(adec_);
                        stretch_.reset(); // v8.38''')
v = rep(v, '''    float night_env_ = 0.0f;''', '''    float night_env_ = 0.0f;
    TimeStretch stretch_;       // v8.38
    std::vector<float> sbuf_;   // v8.38: stretched output''')
v = v.replace('#include "psplay/readahead.hpp"', '#include "psplay/readahead.hpp"\n#include "psplay/time_stretch.hpp"', 1)
assert 'time_stretch.hpp' in v
save('src/psplay/video_engine_ps5.hpp', v)
print('patch_v838_a_speed_audio: ok')
