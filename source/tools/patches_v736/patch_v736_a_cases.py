# v7.36: Emulatori - vista "custodie 3D" (coverflow)
#  - src/psplay/case3d.hpp: renderer OpenGL autonomo (prospettiva, luce, riflesso sul pavimento,
#    MSAA 4x); custodie per sistema: jewel case PS1, scatole di cartone NES/Atari 7800,
#    custodie in plastica Mega Drive/Master System, scatola Game Boy, custodia Game Gear;
#    dorso nel colore del sistema; copertine scaricate degli emulatori (o generate)
#  - lista ROM: Triangolo = lista / custodie 3D (scelta salvata in /data/ps_play/emuview.txt);
#    Sx/Dx scorrono con animazione, Croce avvia, Cerchio indietro
#  - sottotitolo aggiornato (i core sono interni: niente piu' "elfldr :9021")
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'case3d.hpp'), os.path.join(ROOT, 'src/psplay/case3d.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/game_tools.hpp"     // v7.34
''', '''#include "psplay/game_tools.hpp"     // v7.34
#include "psplay/case3d.hpp"         // v7.36
''')

# ---- input (lista ROM)
s = rep(s, '''            else
            {
                update_list_nav(input, feedback, static_cast<int>(emu_roms_.size()),
                                files_sel_, 1, 56.0f);''', '''            else
            {
                if (input.is_pressed(Action::north)) // v7.36: lista / custodie 3D
                {
                    emu_view_ = emu_view_ ? 0 : 1;
                    case_focus_ = static_cast<float>(files_sel_);
                    if (FILE *f = std::fopen(psplay::dp("/data/ps_play/emuview.txt"), "wb"))
                    {
                        std::fprintf(f, "%d\\n", emu_view_);
                        std::fclose(f);
                    }
                    feedback.play(audio::Cue::toggle, 0.8f);
                }
                if (emu_view_ == 1)
                {
                    const int n = static_cast<int>(emu_roms_.size());
                    const int d = input.nav == Direction::right || input.nav == Direction::down ? 1
                                  : input.nav == Direction::left || input.nav == Direction::up ? -1 : 0;
                    if (d != 0 && n > 0)
                    {
                        const int nf = std::clamp(files_sel_ + d, 0, n - 1);
                        if (nf != files_sel_)
                        {
                            files_sel_ = nf;
                            feedback.play(audio::Cue::focus, 0.8f);
                        }
                    }
                    case_focus_ += (static_cast<float>(files_sel_) - case_focus_) * 0.18f; // animazione
                    if (std::fabs(case_focus_ - files_sel_) < 0.002f)
                        case_focus_ = static_cast<float>(files_sel_);
                }
                else
                update_list_nav(input, feedback, static_cast<int>(emu_roms_.size()),
                                files_sel_, 1, 56.0f);''')

# ---- disegno
s = rep(s, '''            page_header(list, "Games", em.name.c_str());
            ui::text(list, fonts.regular,
                     T("X: launch core (elfldr :9021) \\xC2\\xB7 O: back",
                       "X: avvia core (elfldr :9021) \\xC2\\xB7 O: indietro"),
                     kMargin, 258, 22, kWhite.with_alpha(0.55f));''', '''            page_header(list, "Games", em.name.c_str());
            ui::text(list, fonts.regular,
                     T("X: play \\xC2\\xB7 Triangle: list / 3D cases \\xC2\\xB7 O: back",
                       "X: gioca \\xC2\\xB7 Triangolo: lista / custodie 3D \\xC2\\xB7 O: indietro"),
                     kMargin, 258, 22, kWhite.with_alpha(0.55f));
            if (emu_view_ == 1 && !emu_roms_.empty()) // v7.36
            {
                draw_emu_cases(list, em);
                return;
            }''')
s = rep(s, '''    struct Emu
    {''', '''    // v7.36: vista custodie 3D della lista ROM
    void draw_emu_cases(gfx::DrawList &list, const struct Emu &em) const;
    struct Emu
    {''')
# definizione (dopo la struct Emu, prima di emu_sys_for)
s = rep(s, '''    // ---- v6.1: core emulatori interni (vendored dal sorgente originale) ----''', '''    // ---- v6.1: core emulatori interni (vendored dal sorgente originale) ----
    static int case_style_for(const std::string &name)
    {
        namespace c3 = psplay::case3d;
        if (name == "PS1") return c3::kJewel;
        if (name == "Mega Drive" || name == "Master System") return c3::kClam;
        if (name == "Game Boy") return c3::kSmallBox;
        if (name == "Game Gear") return c3::kHandheld;
        return c3::kCartBox; // NES, Atari 7800
    }''')
s = rep(s, '''    void launch_emu_builtin(app::Feedback &feedback, const Emu &em, const std::string &rom)
    {''', '''    std::string emu_cover_path(const Emu &em, const std::string &rom_name) const
    {
        std::string base = rom_name;
        const std::size_t dot = base.rfind('.');
        if (dot != std::string::npos)
            base = base.substr(0, dot);
        return psplay::data_root() + "/covers/" + em.dir.substr(em.dir.rfind('/') + 1) + "/" + base + ".png";
    }

    void launch_emu_builtin(app::Feedback &feedback, const Emu &em, const std::string &rom)
    {''')
# implementazione fuori classe non possibile (classe locale): definisco inline dopo draw_emulators
s = rep(s, '''    void draw_emu_cases(gfx::DrawList &list, const struct Emu &em) const;
''', '')
s = rep(s, '''    void draw_emulators(gfx::DrawList &list) const
    {''', '''    void draw_emu_cases(gfx::DrawList &list, const Emu &em) const // v7.36
    {
        const ui::Fonts &fonts = context_.fonts;
        namespace c3 = psplay::case3d;
        const int n = static_cast<int>(emu_roms_.size());
        const int style = case_style_for(em.name);
        std::vector<c3::Item> items(static_cast<std::size_t>(n));
        const int lo = std::max(0, static_cast<int>(case_focus_) - 8), hi = std::min(n - 1, static_cast<int>(case_focus_) + 8);
        for (int i = 0; i < n; ++i)
        {
            c3::Item &it = items[static_cast<std::size_t>(i)];
            it.style = style;
            it.spine[0] = em.accent.r;
            it.spine[1] = em.accent.g;
            it.spine[2] = em.accent.b;
            if (i >= lo && i <= hi) // copertine solo per le custodie visibili
                it.cover = psplay::CoverCache::get().texture(emu_cover_path(em, emu_roms_[static_cast<std::size_t>(i)].first));
        }
        const auto &res = Settings::kResolutions[std::clamp(context_.settings.resolution, 0, Settings::kResolutionCount - 1)];
        const float k = std::min(2.0f, res.width / gfx::kVirtualWidth);
        const Rect area{0, 290, gfx::kVirtualWidth, 640};
        const GLuint tex = shelf_.render(items, case_focus_, static_cast<int>(area.w * k), static_cast<int>(area.h * k),
                                         static_cast<float>(clock_));
        if (tex)
            list.image(tex, area, {0.0f, 1.0f, 1.0f, -1.0f}, kWhite, 0.0f); // texture GL: prima riga in basso
        else if (!shelf_.error().empty())
            ui::text(list, fonts.regular, shelf_.error().c_str(), kMargin, 600, 18, Color::rgb(0xe74c3c));
        // titolo e posizione della custodia scelta
        const int f = std::clamp(files_sel_, 0, n - 1);
        std::string title = emu_roms_[static_cast<std::size_t>(f)].first;
        const std::size_t dot = title.rfind('.');
        if (dot != std::string::npos)
            title = title.substr(0, dot);
        ui::text(list, fonts.display, title.c_str(), gfx::kVirtualWidth * 0.5f, 980, 40, kWhite, gfx::Align::center);
        char pos[48];
        std::snprintf(pos, sizeof(pos), "%d / %d  \\xC2\\xB7  %s", f + 1, n, em.name.c_str());
        ui::text(list, fonts.regular, pos, gfx::kVirtualWidth * 0.5f, 1018, 20, em.accent, gfx::Align::center, 1.5f);
    }

    void draw_emulators(gfx::DrawList &list) const
    {''')
# stato e preferenza
s = rep(s, '''    std::vector<std::pair<std::string, std::string>> emu_roms_;''', '''    std::vector<std::pair<std::string, std::string>> emu_roms_;
    int emu_view_ = [] { // v7.36: 0 lista, 1 custodie 3D (predefinita)
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/emuview.txt"), "rb"))
        {
            int v = 1;
            const int ok = std::fscanf(f, "%d", &v);
            std::fclose(f);
            return ok == 1 ? std::clamp(v, 0, 1) : 1;
        }
        return 1;
    }();
    float case_focus_ = 0.0f;
    mutable psplay::case3d::Shelf shelf_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v736_a_cases: ok')

# entrando in un sistema lo scaffale parte dalla prima custodia (niente scorrimento dal precedente)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                        scan_emu_roms(em);
                        emu_level_ = 1;
                        files_sel_ = 0;''', '''                        scan_emu_roms(em);
                        emu_level_ = 1;
                        files_sel_ = 0;
                        case_focus_ = 0.0f; // v7.36''')
save('src/concepts/psplay.cpp', s)
print("scaffale azzerato all'ingresso: ok")
