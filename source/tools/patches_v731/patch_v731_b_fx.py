# v7.31: effetti video veri nel player
#  - Upscaling FSR 1 (EASU + RCAS) alla risoluzione reale dello schermo (impostazione del kit:
#    1080p/1440p/4K) al posto del filtro di nitidezza chiamato "AI Upscale"
#  - Frame generation con compensazione del movimento al posto della miscelazione; corretto
#    un difetto: la texture "precedente" riceveva il fotogramma nuovo e veniva copiata in
#    quella corrente, quindi le due erano sempre uguali e la miscelazione non faceva nulla
#  - HDR10 (PQ) e HLG convertiti correttamente in SDR (automatico)
#  - Look: Normale, HDR, Cinema, Vivido, Pellicola, Notte (Triangolo per cambiare)
#  - scelte salvate in /data/ps_play/videofx.txt
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'video_fx.hpp'), os.path.join(ROOT, 'src/psplay/video_fx.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/media_servers.hpp" // v7.30
''', '''#include "psplay/media_servers.hpp" // v7.30
#include "psplay/video_fx.hpp"       // v7.31
''')

# ---- caricamento dei fotogrammi: precedente <- corrente, corrente <- nuovo
a = s.index('''            if (video_tex_ == 0)
                glGenTextures(1, &video_tex_);
            if (fg_prev_ == 0)
                glGenTextures(1, &fg_prev_);''')
e = s.index('''        if (video_tex_ != 0)
        {''', a)
s = s[:a] + '''            // v7.31: precedente <- corrente, poi corrente <- nuovo (prima le due texture
            // ricevevano lo stesso fotogramma e la frame generation non aveva effetto)
            auto params = [] {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            };
            if (video_tex_ == 0)
                glGenTextures(1, &video_tex_);
            if (fg_prev_ == 0)
                glGenTextures(1, &fg_prev_);
            if (fg_w_ != vw || fg_h_ != vh)
            {
                for (unsigned tex : {video_tex_, fg_prev_})
                {
                    glBindTexture(GL_TEXTURE_2D, tex);
                    params();
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vw, vh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                }
                fg_w_ = vw;
                fg_h_ = vh;
            }
            else
            {
                glCopyImageSubData(video_tex_, GL_TEXTURE_2D, 0, 0, 0, 0, fg_prev_, GL_TEXTURE_2D, 0, 0, 0, 0,
                                   vw, vh, 1);
                glBindTexture(GL_TEXTURE_2D, video_tex_);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            }
            fg_new_ = true;
        }
''' + s[e:]

# ---- elaborazione: frame gen -> colore -> FSR
s = rep(s, '''            if (video_fx_ > 0 || bt > 0.0f)
            {
                if (vw > 0 && vh > 0)
                    postfx_.ubr = vopt_bright_ / 100.0f;
                    postfx_.uct = vopt_contrast_;
                    postfx_.ust = vopt_sat_;
                    shown = postfx_.run2(fg_prev_, video_tex_, vw, vh, video_fx_, bt);
            }''', '''            // v7.31: frame generation con compensazione del movimento
            if (vw > 0 && vh > 0 && framegen_on_ && fg_prev_ != 0 && playing_ && !fg_cut_)
            {
                if (fg_new_)
                {
                    vfx_.motion(fg_prev_, video_tex_, vw, vh);
                    fg_new_ = false;
                }
                if (bt > 0.0f && bt < 1.0f)
                    shown = vfx_.interpolate(fg_prev_, video_tex_, vw, vh, bt);
            }
            // v7.31: colore (HDR10/HLG -> SDR automatico, look, luminosita'/contrasto/saturazione)
            const int hdr_src = video_.hdr_transfer();
            if (vw > 0 && vh > 0 &&
                (hdr_src != 0 || vlook_ != 0 || vopt_bright_ != 0 || vopt_contrast_ != 1.0f || vopt_sat_ != 1.0f))
            {
                psplay::vfx::Grade g;
                g.source = hdr_src;
                g.look = vlook_;
                g.bright = vopt_bright_ / 100.0f;
                g.contrast = vopt_contrast_;
                g.sat = vopt_sat_;
                g.time = static_cast<float>(clock_);
                shown = vfx_.grade(shown, vw, vh, g);
            }''')
s = rep(s, '''            list.image(shown, dst, {0, 0, 1, 1}, gfx::Color::rgb(0xffffff), 0.0f);
            if (video_fx_ > 0)
                ui::text(list, fonts.semibold,
                         video_fx_ == 1   ? "AI UPSCALE"
                         : video_fx_ == 2 ? "HDR TONE"
                                          : "AI UPSCALE + HDR",
                         1824 - kMargin, 60, 20, page_accent_, gfx::Align::right, 2.0f);
            if (framegen_on_)
                ui::text(list, fonts.semibold, "FRAME GEN 60", 1824 - kMargin, 88, 20,
                         Color::rgb(0x58d68d), gfx::Align::right, 2.0f);''', '''            // v7.31: FSR 1 fino alla risoluzione reale dello schermo
            const auto &res = Settings::kResolutions[std::clamp(context_.settings.resolution, 0, Settings::kResolutionCount - 1)];
            const int pw = static_cast<int>(dst.w * res.width / gfx::kVirtualWidth + 0.5f);
            const int ph = static_cast<int>(dst.h * res.height / gfx::kVirtualHeight + 0.5f);
            bool fsr_used = false;
            if (video_fx_ == 1 && vw > 0 && vh > 0 && (pw > vw + vw / 20 || ph > vh + vh / 20))
            {
                shown = vfx_.upscale(shown, vw, vh, pw, ph, 0.4f);
                fsr_used = true;
            }
            list.image(shown, dst, {0, 0, 1, 1}, gfx::Color::rgb(0xffffff), 0.0f);
            // etichette in alto a destra (con l'interfaccia visibile)
            if (!playing_ || osd_t_ < 3.5f)
            {
                float ly = 60.0f;
                auto tag = [&](const std::string &txt, Color col) {
                    ui::text(list, fonts.semibold, txt.c_str(), 1824 - kMargin, ly, 18, col, gfx::Align::right, 1.5f);
                    ly += 26.0f;
                };
                if (fsr_used)
                    tag("FSR 1  " + std::to_string(vh) + "p \\xE2\\x86\\x92 " + std::to_string(ph) + "p", page_accent_);
                if (hdr_src)
                    tag(hdr_src == 1 ? "HDR10 \\xE2\\x86\\x92 SDR" : "HLG \\xE2\\x86\\x92 SDR", Color::rgb(0xf5c518));
                if (vlook_)
                    tag(std::string("LOOK  ") + vfx_look_name(vlook_), kWhite.with_alpha(0.8f));
                if (framegen_on_)
                    tag(T("FRAME GEN (motion)", "FRAME GEN (movimento)"), Color::rgb(0x58d68d));
                if (!vfx_.error().empty())
                    tag("SHADER ERR", Color::rgb(0xe74c3c));
            }''')

# ---- menu Opzioni: riga 0 = FSR, riga 12 = Look
s = rep(s, '''        static const char *const kFx[4] = {"Off", "AI Upscale", "HDR Tone", "Upscale+HDR"};''',
        '''        static const char *const kFx[2] = {"Off", "FSR 1"}; // v7.31''')
s = rep(s, '''        char val[12][48];
        std::snprintf(val[0], 48, "%s", kFx[video_fx_]);''', '''        char val[13][48];
        std::snprintf(val[0], 48, "%s", kFx[std::clamp(video_fx_, 0, 1)]);
        std::snprintf(val[12], 48, "%s", vfx_look_name(vlook_)); // v7.31''')
s = rep(s, '''        std::snprintf(val[1], 48, "%s", framegen_on_ ? "ON (smooth 60)" : "OFF");''',
        '''        std::snprintf(val[1], 48, "%s", framegen_on_ ? T("ON (motion)", "ON (movimento)") : "OFF");''')
s = rep(s, '''        const char *labels[12] = {T("Post-processing", "Post-processing"),''',
        '''        const char *labels[13] = {T("Upscaling", "Upscaling"),''')
s = rep(s, '''                                  T("Picture in Picture", "Picture in Picture")};''',
        '''                                  T("Picture in Picture", "Picture in Picture"),
                                  T("Look", "Look")};''')
s = rep(s, '''        float y = panel.y + 100;
        for (int i = 0; i < 12; ++i)''', '''        float y = panel.y + 100;
        for (int i = 0; i < 13; ++i)''')
s = rep(s, '''        const Rect panel{1160, 200, 640, 700};''', '''        const Rect panel{1160, 170, 640, 760}; // v7.31: una riga in piu' (Look)''')
s = rep(s, '''                    vopt_sel_ = (vopt_sel_ + 11) % 12;''', '''                    vopt_sel_ = (vopt_sel_ + 12) % 13;''')
s = rep(s, '''                    vopt_sel_ = (vopt_sel_ + 1) % 12;''', '''                    vopt_sel_ = (vopt_sel_ + 1) % 13;''')
s = rep(s, '''                    case 0:
                        video_fx_ = (video_fx_ + delta + 4) % 4;
                        break;''', '''                    case 0:
                        video_fx_ = video_fx_ ? 0 : 1; // v7.31: FSR 1 si/no
                        vfx_save();
                        break;
                    case 12:
                        vlook_ = (vlook_ + delta + psplay::vfx::kLookCount) % psplay::vfx::kLookCount;
                        vfx_save();
                        break;''')
s = rep(s, '''                    case 1:
                        framegen_on_ = !framegen_on_;
                        break;''', '''                    case 1:
                        framegen_on_ = !framegen_on_;
                        vfx_save();
                        break;''')
# Triangolo: look
s = rep(s, '''            if (input.is_pressed(Action::north))
            {
                video_fx_ = (video_fx_ + 1) % 4;
                store_note_ = video_fx_ == 0   ? T("Post-processing: off", "Post-processing: off")
                              : video_fx_ == 1 ? "AI UPSCALE (sharpen)"
                              : video_fx_ == 2 ? "HDR TONE MAP"
                                               : "AI UPSCALE + HDR";
                feedback.play(audio::Cue::focus, 0.9f);
            }''', '''            if (input.is_pressed(Action::north)) // v7.31: cambia look
            {
                vlook_ = (vlook_ + 1) % psplay::vfx::kLookCount;
                store_note_ = std::string("Look: ") + vfx_look_name(vlook_);
                vfx_save();
                feedback.play(audio::Cue::focus, 0.9f);
            }''')
# R2: frame gen salvata
s = rep(s, '''            if (input.is_pressed(Action::jump_next)) // R2: frame generation on/off
            {
                framegen_on_ = !framegen_on_;''', '''            if (input.is_pressed(Action::jump_next)) // R2: frame generation on/off
            {
                framegen_on_ = !framegen_on_;
                vfx_save(); // v7.31''')
# caricamento preferenze
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/subtitles.cfg"), "rb"))
        {
            int a = 1, b = 0, c = 0;''', '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/videofx.txt"), "rb")) // v7.31
        {
            int a = 0, b = 0, c = 0;
            if (std::fscanf(f, "%d %d %d", &a, &b, &c) == 3)
            {
                video_fx_ = std::clamp(a, 0, 1);
                vlook_ = std::clamp(b, 0, psplay::vfx::kLookCount - 1);
                framegen_on_ = c != 0;
            }
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/subtitles.cfg"), "rb"))
        {
            int a = 1, b = 0, c = 0;''')
# membri e helper
s = rep(s, '''    mutable PostFx postfx_;''', '''    mutable PostFx postfx_;
    mutable psplay::vfx::VideoFx vfx_; // v7.31
    mutable bool fg_new_ = false;
    int vlook_ = 0;
    const char *vfx_look_name(int l) const
    {
        static const char *const kEn[] = {"Normal", "HDR", "Cinema", "Vivid", "Film", "Night"};
        static const char *const kIt[] = {"Normale", "HDR", "Cinema", "Vivido", "Pellicola", "Notte"};
        const int i = std::clamp(l, 0, psplay::vfx::kLookCount - 1);
        return lang_ == 1 ? kIt[i] : kEn[i];
    }
    void vfx_save() const
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/videofx.txt"), "wb"))
        {
            std::fprintf(f, "%d %d %d\\n", video_fx_, vlook_, framegen_on_ ? 1 : 0);
            std::fclose(f);
        }
    }''')
s = rep(s, '''    int video_fx_ = 0; // v6.7: 0 off, 1 sharpen, 2 hdr, 3 entrambi''',
        '''    int video_fx_ = 1; // v7.31: 1 = upscaling FSR 1 attivo (predefinito), 0 = spento''')
save('src/concepts/psplay.cpp', s)
print('patch_v731_b_fx: ok')
