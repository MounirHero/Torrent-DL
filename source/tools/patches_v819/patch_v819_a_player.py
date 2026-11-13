# v8.19 (a): player - subtitle delay and headphone mode
#  - Subtitle delay (Options menu, under Subtitle track): Left/Right move the subtitles earlier or
#    later by 0.25 s, up to 10 s each way, for subtitles out of sync with the audio. Resets for
#    each new video. Automatic translation follows the same delay.
#  - Headphone mode (Options menu, under Audio track): a crossfeed that blends a little of each
#    channel into the other through a low-pass filter, as speakers do in a room - less fatigue
#    and a more natural stereo image in headphones. Saved across videos.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static constexpr int kVoptN = 19, kVoptVis = 12;
    static constexpr int kVoptOrder[kVoptN] = {0, 13, 1, 12, 14, 7, 8, 9, 10, 2, 15, 3, 16, 5, 6, 4, 17, 18, 11};''',
        '''    static constexpr int kVoptN = 21, kVoptVis = 12; // v8.19: + subtitle delay, headphone mode
    static constexpr int kVoptOrder[kVoptN] = {0, 13, 1, 12, 14, 7, 8, 9, 10, 2, 15, 20, 3, 16, 19, 5, 6, 4, 17, 18, 11};
    double sub_delay_ = 0.0;   // v8.19: seconds, + = subtitles later
    int headphone_ = 0;        // v8.19: crossfeed''')
s = rep(s, '''                                  T("Skip intro", "Salta intro"),
                                  T("Resume playback", "Riprendi riproduzione")};''',
        '''                                  T("Skip intro", "Salta intro"),
                                  T("Resume playback", "Riprendi riproduzione"),
                                  T("Subtitle delay", "Ritardo sottotitoli"),
                                  T("Headphone mode", "Modalità cuffie")};''')
s = rep(s, '''            std::snprintf(val[18], 48, "%s", resume_pb_ ? "ON" : "OFF");''',
        '''            std::snprintf(val[18], 48, "%s", resume_pb_ ? "ON" : "OFF");
            std::snprintf(val[19], 48, "%+.2f s", sub_delay_); // v8.19
            std::snprintf(val[20], 48, "%s", headphone_ ? "ON" : "OFF");''')
s = rep(s, '''                    switch (vopt_sel_)
                    {
                    case 0:
                        video_fx_ = video_fx_ ? 0 : 1; // v7.31: FSR 1 si/no''', '''                    switch (vopt_sel_)
                    {
                    case 19: // v8.19: subtitle delay
                        sub_delay_ = std::clamp(sub_delay_ + delta * 0.25, -10.0, 10.0);
                        break;
                    case 20: // v8.19: headphone mode
                        headphone_ = headphone_ ? 0 : 1;
                        video_.set_crossfeed(headphone_ != 0);
                        if (FILE *hf = std::fopen(psplay::dp("/data/ps_play/config/headphone.txt"), "wb"))
                        { std::fprintf(hf, "%d\\n", headphone_); std::fclose(hf); }
                        break;
                    case 0:
                        video_fx_ = video_fx_ ? 0 : 1; // v7.31: FSR 1 si/no''')
s = rep(s, '''            video_.subtitle_at(video_.position(), text);''',
        '''            video_.subtitle_at(video_.position() - sub_delay_, text); // v8.19: subtitle delay''')
s = rep(s, '''                for (const std::string &t : video_.upcoming_subtitles(video_.position(), 25.0))''',
        '''                for (const std::string &t : video_.upcoming_subtitles(video_.position() - sub_delay_, 25.0))''')
# reset the delay for each new video (resume check runs once per opened video)
s = rep(s, '''        if (page_ == Page::video && playing_ && !resume_checked_)
        {
            resume_checked_ = true;''', '''        if (page_ == Page::video && playing_ && !resume_checked_)
        {
            resume_checked_ = true;
            sub_delay_ = 0.0; // v8.19: a new video starts in sync''')
# load headphone mode once
s = rep(s, '''            video_.set_night(night_mode_ != 0);
            if (FILE *uf = std::fopen(psplay::dp("/data/ps_play/config/dl_schedule_ui.txt"), "rb")) // v8.13''', '''            video_.set_night(night_mode_ != 0);
            if (FILE *hf = std::fopen(psplay::dp("/data/ps_play/config/headphone.txt"), "rb")) // v8.19
            { int hv = 0; if (std::fscanf(hf, "%d", &hv) == 1) headphone_ = hv ? 1 : 0; std::fclose(hf); }
            video_.set_crossfeed(headphone_ != 0);
            if (FILE *uf = std::fopen(psplay::dp("/data/ps_play/config/dl_schedule_ui.txt"), "rb")) // v8.13''')
save('src/concepts/psplay.cpp', s)

v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''    void set_night(bool on) { night_.store(on); } // v8.11: night mode compressor''',
        '''    void set_night(bool on) { night_.store(on); } // v8.11: night mode compressor
    void set_crossfeed(bool on) { crossfeed_.store(on); } // v8.19: headphone mode''')
v = rep(v, '''    std::atomic<bool> night_{false};''', '''    std::atomic<bool> night_{false};
    std::atomic<bool> crossfeed_{false};
    float cf_l_ = 0.0f, cf_r_ = 0.0f;
    // v8.19: headphone crossfeed - each ear also hears the other channel, low-passed (~700 Hz)
    // and quieter, like speakers in a room. Interleaved stereo s16, audio thread only.
    void crossfeed_process(std::int16_t *p, int frames)
    {
        const float a = 0.087f; // one-pole low-pass at ~700 Hz for 48 kHz
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i] / 32768.0f, r = p[2 * i + 1] / 32768.0f;
            cf_l_ += a * (l - cf_l_);
            cf_r_ += a * (r - cf_r_);
            const float ol = std::clamp(l * 0.78f + cf_r_ * 0.22f, -0.98f, 0.98f);
            const float orr = std::clamp(r * 0.78f + cf_l_ * 0.22f, -0.98f, 0.98f);
            p[2 * i] = static_cast<std::int16_t>(ol * 32767.0f);
            p[2 * i + 1] = static_cast<std::int16_t>(orr * 32767.0f);
        }
    }''')
v = rep(v, '''                        if (night_.load()) // v8.11: night mode
                            night_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);''',
        '''                        if (night_.load()) // v8.11: night mode
                            night_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);
                        if (crossfeed_.load()) // v8.19: headphone mode
                            crossfeed_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);''')
save('src/psplay/video_engine_ps5.hpp', v)
print('patch_v819_a_player: ok')
