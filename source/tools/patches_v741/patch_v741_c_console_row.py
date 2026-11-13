# v7.41: Emulatori - console 3D in una riga
# La pagina dei sistemi mostra le console come modelli 3D stilizzati (src/psplay/console3d.hpp:
# parallelepipedi e cilindri colorati, nessun logo): la scelta al centro, piu' grande, in
# rotazione lenta; le altre ai lati; riflesso sul pavimento. Sx/Dx scorrono con animazione.
# Sotto: nome, ROM trovate, stato del BIOS (PS2: stato dell'installer PS5SX2).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'console3d.hpp'), os.path.join(ROOT, 'src/psplay/console3d.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/hhub.hpp"           // v7.40
''', '''#include "psplay/hhub.hpp"           // v7.40
#include "psplay/console3d.hpp"      // v7.41
''')
# input: una riga (Sx/Dx), animazione
s = rep(s, '''            if (emu_level_ == 0)
            {
                update_list_nav(input, feedback, static_cast<int>(emus_.size()), grid_sel_, 3);''', '''            if (emu_level_ == 0)
            {
                // v7.41: console in una riga (Sx/Dx), scorrimento animato
                update_list_nav(input, feedback, static_cast<int>(emus_.size()), grid_sel_,
                                std::max(1, static_cast<int>(emus_.size())));
                emu_row_focus_ += (static_cast<float>(grid_sel_) - emu_row_focus_) * 0.16f;''')
# disegno
s = rep(s, '''        constexpr float cw = 560.0f, chh = 220.0f, gap = 28.0f;
        const float top = 300.0f;
        for (int i = 0; i < static_cast<int>(emus_.size()); ++i)
        {''', '''        if (emu_level_ == 0) // v7.41: console 3D in una riga
            draw_emu_row(list);
        constexpr float cw = 560.0f, chh = 220.0f, gap = 28.0f;
        const float top = 300.0f;
        for (int i = 0; emu_level_ != 0 && i < static_cast<int>(emus_.size()); ++i)
        {''')
s = rep(s, '''    void draw_emulators(gfx::DrawList &list) const
    {''', '''    void draw_emu_row(gfx::DrawList &list) const // v7.41
    {
        const ui::Fonts &fonts = context_.fonts;
        if (emus_.empty())
            return;
        std::vector<std::string> models;
        for (const Emu &e : emus_)
            models.push_back(e.dir.substr(e.dir.rfind('/') + 1));
        const auto &res = Settings::kResolutions[std::clamp(context_.settings.resolution, 0, Settings::kResolutionCount - 1)];
        const float k = std::min(2.0f, res.width / gfx::kVirtualWidth);
        const Rect area{0, 280, gfx::kVirtualWidth, 560};
        const GLuint tex = console_row_.render(models, emu_row_focus_, static_cast<int>(area.w * k), static_cast<int>(area.h * k),
                                               static_cast<float>(clock_));
        if (tex)
            list.image(tex, area, {0.0f, 1.0f, 1.0f, -1.0f}, kWhite, 0.0f);
        else if (!console_row_.error().empty())
            ui::text(list, fonts.regular, console_row_.error().c_str(), kMargin, 600, 18, Color::rgb(0xe74c3c));
        const Emu &e = emus_[static_cast<std::size_t>(std::clamp(grid_sel_, 0, static_cast<int>(emus_.size()) - 1))];
        const float cx = gfx::kVirtualWidth * 0.5f;
        const bool ps2 = e.name == "PS2";
        ui::text(list, fonts.display, ps2 ? "PS5SX2 Installer" : e.name.c_str(), cx, 880, 46, kWhite, gfx::Align::center);
        if (ps2)
        {
            const bool inst = ::access("/data/homebrew/PPSA99203/eboot.bin", F_OK) == 0;
            ui::text(list, fonts.regular,
                     inst ? T("Installed: start it from the PS5 home screen (Cross: run the installer again)",
                              "Installato: avvialo dalla home della PS5 (Croce: riesegui l'installer)")
                          : T("Cross: run the PS5SX2 installer (ps5sx2-aio.elf)", "Croce: avvia l'installer PS5SX2 (ps5sx2-aio.elf)"),
                     cx, 924, 20, inst ? Color::rgb(0x58d68d) : kWhite.with_alpha(0.75f), gfx::Align::center);
        }
        else
        {
            char roms[64];
            std::snprintf(roms, sizeof(roms), T("%d ROMs found", "%d ROM trovate"), e.roms);
            ui::text(list, fonts.semibold, roms, cx, 924, 22, e.accent, gfx::Align::center, 1.5f);
            bool bok = false;
            const std::string bmsg = emu_bios_msg(e.name, bok);
            ui::text(list, fonts.regular, bmsg.c_str(), cx, 956, 18, bok ? Color::rgb(0x58d68d) : kWhite.with_alpha(0.55f),
                     gfx::Align::center);
        }
        // indicatori di posizione
        const int n = static_cast<int>(emus_.size());
        for (int i = 0; i < n; ++i)
            list.circle(cx + (i - (n - 1) * 0.5f) * 22.0f, 992, i == grid_sel_ ? 5.0f : 3.5f,
                        i == grid_sel_ ? e.accent : kWhite.with_alpha(0.3f));
    }

    void draw_emulators(gfx::DrawList &list) const
    {''')
s = rep(s, '''    // v7.41: comandi degli emulatori
    std::map<std::string, std::vector<std::uint32_t>> ec_map_;''', '''    // v7.41: riga di console 3D
    mutable psplay::console3d::Row console_row_;
    float emu_row_focus_ = 0.0f;
    // v7.41: comandi degli emulatori
    std::map<std::string, std::vector<std::uint32_t>> ec_map_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v741_c_console_row: ok')
