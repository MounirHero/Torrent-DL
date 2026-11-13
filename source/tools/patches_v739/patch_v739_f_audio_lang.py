# v7.39: player - suggerimenti nascosti, lingua audio preferita, solo fonti riproducibili
#  - la barra dei suggerimenti in basso ("Cerchio: Indietro" predefinito) compariva sopra il
#    video e sopra l'emulatore: nascosta in quelle pagine (il player ha i suoi comandi)
#  - lingua audio preferita + lingua di riserva (nuova sezione Impostazioni STREAMING):
#    all'apertura il motore sceglie la prima traccia audio che corrisponde (codici a 2/3
#    lettere o titolo della traccia), altrimenti quella predefinita del file
#  - Stremio: le fonti non riproducibili (solo torrent / link esterni) non si mostrano piu'
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# ---------------------------------------------------------------- motore video
p = 'src/psplay/video_engine_ps5.hpp'
v = load(p)
v = rep(v, '''    void set_sub_preference(const std::vector<std::string> &langs, bool any_text)
    {''', '''    // v7.39: lingue audio preferite in ordine (ogni voce: codici e nomi, es. {"ita","it","italian"})
    void set_audio_preference(const std::vector<std::vector<std::string>> &prefs)
    {
        std::lock_guard<std::mutex> lk(sub_mu_);
        audio_pref_ = prefs;
    }

    void set_sub_preference(const std::vector<std::string> &langs, bool any_text)
    {''')
v = rep(v, '''        if (vs_ >= 0)
            vdec_ = open_decoder(fmt_->streams[vs_], 0); // 0 = thread automatici di ffmpeg
        if (as >= 0)''', '''        if (vs_ >= 0)
            vdec_ = open_decoder(fmt_->streams[vs_], 0); // 0 = thread automatici di ffmpeg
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
        }
        if (as >= 0)''')
v = rep(v, '''        const int as = av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);''',
        '''        const int as_best = av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);''')
v = rep(v, '''    std::vector<std::string> sub_pref_;''', '''    std::vector<std::string> sub_pref_;
    std::vector<std::vector<std::string>> audio_pref_; // v7.39''')
if '#include <cctype>' not in v:
    v = v.replace('#include <chrono>', '#include <cctype>\n#include <chrono>', 1)
save(p, v)

# ---------------------------------------------------------------- app
s = load('src/concepts/psplay.cpp')
# suggerimenti nascosti su video ed emulatore
s = rep(s, '''        default:
            break;
        }
        add(B::circle, "Indietro");''', '''        case Page::video:
        case Page::emuplay:
            return; // v7.39: il player e l'emulatore hanno i propri comandi a schermo
        default:
            break;
        }
        add(B::circle, "Indietro");''')
# solo fonti riproducibili (niente interruttore)
s = rep(s, '''            if (dt_mode_ != 1 && input.is_pressed(Action::west)) // v7.29: filtro fonti
            {''', '''            if (false && dt_mode_ != 1 && input.is_pressed(Action::west)) // v7.39: filtro sempre attivo
            {''')
s = rep(s, '''                           : std::to_string(dt_streams_.size()) + T(" sources, ", " fonti, ") + std::to_string(direct) +
                                 T(" playable", " riproducibili") +
                                 (dt_playable_only_ ? T("  \\xC2\\xB7  Square: show all", "  \\xC2\\xB7  Quadrato: mostra tutte")
                                                    : T("  \\xC2\\xB7  Square: playable only", "  \\xC2\\xB7  Quadrato: solo riproducibili"));''',
        '''                           : direct == 0 ? T("No playable sources from the installed addons",
                                             "Nessuna fonte riproducibile dagli addon installati")
                                         : std::to_string(direct) + T(" playable sources", " fonti riproducibili"); // v7.39''')
s = rep(s, '''    bool dt_playable_only_ = [] { // v7.29: filtro fonti (predefinito: solo riproducibili)
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/sx_filter.txt"), "rb"))
        {
            int v = 1;
            const int ok = std::fscanf(f, "%d", &v);
            std::fclose(f);
            return ok != 1 || v != 0;
        }
        return true;
    }();''', '''    bool dt_playable_only_ = true; // v7.39: le fonti non riproducibili non si mostrano mai''')

# impostazioni: sezione STREAMING (righe 43-44)
s = rep(s, '''            {T("Tile background", "Sfondo dei tile"), &cust_tilebg_, 0, 2, nullptr},
        };''', '''            {T("Tile background", "Sfondo dei tile"), &cust_tilebg_, 0, 2, nullptr},
            // v7.39: STREAMING
            {T("Preferred audio language", "Lingua audio preferita"), &audio_lang1_, 0, kAudioLangN - 1, nullptr},
            {T("Fallback audio language", "Lingua audio di riserva"), &audio_lang2_, 0, kAudioLangN - 1, nullptr},
        };''')
s = rep(s, '''        static const int kFirst[7] = {0, 3, 7, 16, 22, 28, 36};
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ =
                (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : 6)) % 7;''', '''        static const int kFirst[8] = {0, 3, 7, 16, 22, 28, 36, 43};
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ =
                (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : 7)) % 8;''')
s = rep(s, '''        static const int kLast[7] = {2, 6, 15, 21, 27, 35, 42};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        if (settings_sel_ < first || settings_sel_ > last)''', '''        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 44};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        if (settings_sel_ < first || settings_sel_ > last)''')
s = rep(s, '''            if (settings_sel_ >= 36) // v7.32: personalizzazione
                cust_save();''', '''            if (settings_sel_ >= 36 && settings_sel_ <= 42) // v7.32: personalizzazione
                cust_save();
            if (settings_sel_ == 43 || settings_sel_ == 44) // v7.39: lingue audio
                audio_lang_apply(true);''')
s = rep(s, '''        Row rows[43];''', '''        Row rows[45];''')
s = rep(s, '''        std::snprintf(rows[42].value, 32, "%s", cust_tilebg_ == 1 ? T("Glass", "Vetro")''', '''        rows[43] = {T("Preferred audio language", "Lingua audio preferita"), ""}; // v7.39
        rows[44] = {T("Fallback audio language", "Lingua audio di riserva"), ""};
        std::snprintf(rows[43].value, 32, "%s", audio_lang_name(audio_lang1_));
        std::snprintf(rows[44].value, 32, "%s", audio_lang_name(audio_lang2_));
        std::snprintf(rows[42].value, 32, "%s", cust_tilebg_ == 1 ? T("Glass", "Vetro")''')
s = rep(s, '''        const char *const kSecNames[7] = {T("PROFILE", "PROFILO"), "AUDIO",''', '''        const char *const kSecNames[8] = {T("PROFILE", "PROFILO"), "AUDIO",''')
s = rep(s, '''                                          T("CUSTOMIZATION", "PERSONALIZZAZIONE")};
        static const int kFirst[7] = {0, 3, 7, 16, 22, 28, 36};
        static const int kLast[7] = {2, 6, 15, 21, 27, 35, 42};
        float tx = kMargin - 10;
        for (int i = 0; i < 7; ++i)''', '''                                          T("CUSTOMIZATION", "PERSONALIZZAZIONE"), "STREAMING"};
        static const int kFirst[8] = {0, 3, 7, 16, 22, 28, 36, 43};
        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 44};
        float tx = kMargin - 10;
        for (int i = 0; i < 8; ++i)''')
# stato, nomi, applicazione, caricamento
s = rep(s, '''    int font_idx_ = 0;''', '''    int font_idx_ = 0;
    // ---- v7.39: lingue audio (0 = traccia predefinita del file)
    static constexpr int kAudioLangN = 9;
    int audio_lang1_ = 0, audio_lang2_ = 0;
    const char *audio_lang_name(int i) const
    {
        static const char *const kN[kAudioLangN] = {"Original", "Italiano", "English", "Espa\\xC3\\xB1ol", "Fran\\xC3\\xA7" "ais",
                                                    "Deutsch", "Portugu\\xC3\\xAAs", "Japanese", "Russian"};
        if (i <= 0)
            return T("Original (file default)", "Originale (del file)");
        return kN[std::min(i, kAudioLangN - 1)];
    }
    void audio_lang_apply(bool save)
    {
        static const std::vector<std::string> kCodes[kAudioLangN] = {
            {}, {"ita", "it", "italian", "italiano"}, {"eng", "en", "english", "inglese"},
            {"spa", "es", "spanish", "espa\\xC3\\xB1ol", "castellano"}, {"fre", "fra", "fr", "french", "fran\\xC3\\xA7" "ais"},
            {"ger", "deu", "de", "german", "deutsch"}, {"por", "pt", "portuguese", "portugu\\xC3\\xAAs"},
            {"jpn", "ja", "japanese"}, {"rus", "ru", "russian"}};
        std::vector<std::vector<std::string>> prefs;
        for (int i : {audio_lang1_, audio_lang2_})
            if (i > 0 && i < kAudioLangN)
                prefs.push_back(kCodes[i]);
        video_.set_audio_preference(prefs);
        if (save)
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/audio_lang.txt"), "wb"))
            {
                std::fprintf(f, "%d %d\\n", audio_lang1_, audio_lang2_);
                std::fclose(f);
            }
    }''')
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/custom.txt"), "rb")) // v7.32''', '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/audio_lang.txt"), "rb")) // v7.39
        {
            int a = 0, b = 0;
            if (std::fscanf(f, "%d %d", &a, &b) == 2)
            {
                audio_lang1_ = std::clamp(a, 0, kAudioLangN - 1);
                audio_lang2_ = std::clamp(b, 0, kAudioLangN - 1);
            }
            std::fclose(f);
        }
        audio_lang_apply(false);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/custom.txt"), "rb")) // v7.32''')
save('src/concepts/psplay.cpp', s)
print('patch_v739_f_audio_lang: ok')
