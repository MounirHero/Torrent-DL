# v8.11 (c): Skip intro / Skip credits + Night mode
# Skip: the engine now reads the file's chapters. When playback is inside a chapter named like
#   an intro, opening, recap, credits, ending or outro, a "Skip intro" / "Skip credits" pill
#   appears at the bottom right and Cross jumps to the end of that chapter (Netflix style).
#   Files without chapters behave as before.
# Night mode (Settings > Audio, new setting 56 at the end of the table): a gentle compressor on
#   the decoded audio - loud explosions come down, quiet dialogue comes up.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

v = load('src/psplay/video_engine_ps5.hpp')
# chapters
v = rep(v, '''        if (avformat_find_stream_info(fmt_, nullptr) < 0)''', '''        {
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
        if (avformat_find_stream_info(fmt_, nullptr) < 0)''')
v = rep(v, '''    AVFormatContext *fmt_ = nullptr;
''', '''    AVFormatContext *fmt_ = nullptr;

  public:
    struct Chapter { double start = 0, end = 0; std::string title; }; // v8.11
    std::vector<Chapter> chapters() const
    {
        std::lock_guard<std::mutex> lk(chap_mu_);
        return chapters_;
    }
    void set_night(bool on) { night_.store(on); } // v8.11: night mode compressor

  private:
    mutable std::mutex chap_mu_;
    std::vector<Chapter> chapters_;
    std::atomic<bool> night_{false};
    float night_env_ = 0.0f;
    // v8.11: gentle compressor on interleaved stereo s16 (audio thread only)
    void night_process(std::int16_t *p, int frames)
    {
        const float thr = 0.18f, ratio = 3.0f, makeup = 1.8f;
        for (int i = 0; i < frames; ++i)
        {
            const float l = p[2 * i] / 32768.0f, r = p[2 * i + 1] / 32768.0f;
            const float peak = std::max(std::fabs(l), std::fabs(r));
            const float a = peak > night_env_ ? 0.02f : 0.0005f; // fast attack, slow release
            night_env_ += (peak - night_env_) * a;
            float g = 1.0f;
            if (night_env_ > thr)
                g = (thr + (night_env_ - thr) / ratio) / night_env_;
            g *= makeup;
            const float ol = std::clamp(l * g, -0.98f, 0.98f), orr = std::clamp(r * g, -0.98f, 0.98f);
            p[2 * i] = static_cast<std::int16_t>(ol * 32767.0f);
            p[2 * i + 1] = static_cast<std::int16_t>(orr * 32767.0f);
        }
    }
''')
v = rep(v, '''                        if (got <= 0)
                            continue;
                        // attende spazio senza superare ~0.25 s di anticipo''', '''                        if (got <= 0)
                            continue;
                        if (night_.load()) // v8.11: night mode
                            night_process(reinterpret_cast<std::int16_t *>(abuf.data()), got);
                        // attende spazio senza superare ~0.25 s di anticipo''')
if '#include <cmath>' not in v:
    v = v.replace('#include "psplay/plog.hpp"', '#include <cmath>\n#include "psplay/plog.hpp"', 1)
save('src/psplay/video_engine_ps5.hpp', v)

s = load('src/concepts/psplay.cpp')
# --- setting 56 (control at the END of the table, label, audio group, save, load) ---
s = rep(s, '''            {T("Scene news", "Notizie della scena"), &news_row_, 0, 0, kJbNames},           // v8.10''',
        '''            {T("Scene news", "Notizie della scena"), &news_row_, 0, 0, kJbNames},           // v8.10
            {T("Night mode", "Modalità notte"), &night_mode_, 0, 1, kOnOff},                   // v8.11''')
s = rep(s, '''            {3, 4, 5, 32, 43, 44, 6, 34, 35, -1},           // audio''',
        '''            {3, 4, 5, 32, 43, 44, 56, 6, 34, 35, -1},       // audio (v8.11: + 56 night mode)''')
s = rep(s, '''        Row rows[56]; // v8.10: + send logs to phone, scene news''',
        '''        Row rows[57]; // v8.10: + send logs to phone, scene news; v8.11: + night mode''')
s = rep(s, '''        rows[55] = {T("Scene news", "Notizie della scena"), ""}; // v8.10''',
        '''        rows[56] = {T("Night mode", "Modalità notte"), ""}; // v8.11
        std::snprintf(rows[56].value, 32, "%s", night_mode_ ? T("On", "Attiva") : T("Off", "Spenta"));
        rows[55] = {T("Scene news", "Notizie della scena"), ""}; // v8.10''')
s = rep(s, '''            if (settings_sel_ == 51) // v8.02: sfondo animato''', '''            if (settings_sel_ == 56) // v8.11: night mode
            {
                video_.set_night(night_mode_ != 0);
                if (FILE *nf = std::fopen(psplay::dp("/data/ps_play/config/night.txt"), "wb"))
                {
                    std::fprintf(nf, "%d\\n", night_mode_);
                    std::fclose(nf);
                }
            }
            if (settings_sel_ == 51) // v8.02: sfondo animato''')
s = rep(s, '''    int news_row_ = 0, news_sel_ = 0;''', '''    int news_row_ = 0, news_sel_ = 0;
    int night_mode_ = 0; // v8.11''')
s = rep(s, '''        if (!psplay::g_range_ready) // v8.11: the read-ahead waits for missing torrent pieces
            psplay::g_range_ready = &PsPlay::tor_range_ready;''', '''        if (!psplay::g_range_ready) // v8.11: the read-ahead waits for missing torrent pieces
        {
            psplay::g_range_ready = &PsPlay::tor_range_ready;
            if (FILE *nf = std::fopen(psplay::dp("/data/ps_play/config/night.txt"), "rb")) // v8.11
            {
                int nv = 0;
                if (std::fscanf(nf, "%d", &nv) == 1) night_mode_ = nv ? 1 : 0;
                std::fclose(nf);
            }
            video_.set_night(night_mode_ != 0);
        }''')

# --- Skip intro / credits ---
s = rep(s, '''    void tor_stream_tick()
    {''', '''    // v8.11: anime chapter tags: exactly "op"/"ed", optionally followed by digits ("op1", "ed 2")
    static bool anime_tag(const std::string &t, const char *tag)
    {
        if (t.rfind(tag, 0) != 0) return false;
        for (std::size_t i = 2; i < t.size(); ++i)
            if (!(std::isdigit(static_cast<unsigned char>(t[i])) || t[i] == ' ')) return false;
        return true;
    }
    // v8.11: is playback inside an intro/credits chapter? (0 none, 1 intro, 2 credits)
    int skip_kind(double &end_at) const
    {
        const double pos = video_.position();
        for (const auto &c : video_.chapters())
        {
            if (pos < c.start || pos >= c.end - 1.0) continue;
            std::string t = c.title;
            for (char &ch : t) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const bool intro = t.find("intro") != std::string::npos || t.find("opening") != std::string::npos ||
                               t.find("recap") != std::string::npos || t.find("sigla") != std::string::npos ||
                               anime_tag(t, "op");
            const bool cred = t.find("credit") != std::string::npos || t.find("ending") != std::string::npos ||
                              t.find("outro") != std::string::npos || t.find("titoli") != std::string::npos ||
                              anime_tag(t, "ed");
            if (intro || cred) { end_at = c.end; return intro ? 1 : 2; }
        }
        return 0;
    }
    void tor_stream_tick()
    {''')
s = rep(s, '''        // v7.34: icona vera (prima il testo "|>"/"||")''', '''        // v7.34: icona vera (prima il testo "|>"/"||")''')
save('src/concepts/psplay.cpp', s)
print('patch_v811_c_chapters_night: ok')
