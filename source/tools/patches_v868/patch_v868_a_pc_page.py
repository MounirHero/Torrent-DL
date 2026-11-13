# v8.68 (a): a "PC" page that gathers Wine, Moonlight and Remote desktop, and RetroAchievements on the Emulators page.
#  - The Wine (PC) tile becomes "PC" (same icon). Three tabs at the top - Wine, Moonlight, Remote desktop - chosen with
#    Left/Right; Cross on Moonlight opens your PCs, on Remote desktop the connection form; Wine keeps its keys (Cross start,
#    Square command prompt, Triangle live logs). The live logs also show wine_out.log (Wine's own output and fatal errors).
#  - The bundled Wine launcher payload (assets/payloads/winerun.elf) is replaced with Kimi's "tappa 4" build (same log
#    files and run.txt protocol; it must go with the wine folder of the same delivery in /data/ps_play/wine).
#  - Emulators: R2 on the console choice opens the RetroAchievements sign-in; the sign-in state is shown top right.
#  Moonlight and Remote desktop also stay reachable from Settings > Network > PC.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'winerun.elf'), os.path.join(ROOT, 'assets/payloads/winerun.elf'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {"Wine (PC)", "Windows programs on PS5", Color::rgb(0x7d3c98), Page::winepc,''',
        '''            {"PC", "Wine, Moonlight and Remote desktop", Color::rgb(0x7d3c98), Page::winepc, // v8.68''')
s = rep(s, '''        tm.tiles.push_back({"Wine (PC)", "Windows programs on PS5", Color::rgb(0x7d3c98),''',
        '''        tm.tiles.push_back({"PC", "Wine, Moonlight and Remote desktop", Color::rgb(0x7d3c98), // v8.68''')
s = rep(s, '''            "PKG Install", "Settings", "Wine (PC)", "Ladybird", "Jailbreak News"};''',
        '''            "PKG Install", "Settings", "PC", "Ladybird", "Jailbreak News"}; // v8.68: Wine (PC) -> PC''')
s = rep(s, '''        page_header(list, T("Tools", "Strumenti"), "Wine (PC)");''', '''        page_header(list, T("Tools", "Strumenti"), "PC");
        draw_pc_tabs(list); // v8.68
        if (pc_tab_ == 1 || pc_tab_ == 2) { draw_pc_other(list); return; }''')
# Wine content moves below the tabs
s = rep(s, '''                      kMargin, 268, 21, 1500, 30, kWhite.with_alpha(0.7f), 3);
        const bool inst = wine_installed();''', '''                      kMargin, 448, 21, 1500, 30, kWhite.with_alpha(0.7f), 2); // v8.68: under the tabs
        const bool inst = wine_installed();''')
s = rep(s, '''        float y = 380;
        auto row = [&](const char *k, const std::string &v, bool ok) {''', '''        float y = 540; // v8.68
        auto row = [&](const char *k, const std::string &v, bool ok) {''')
s = rep(s, '''            box(520, 285, T("STEPS INSIDE WINE (wine_trace.log)", "PASSI DENTRO WINE (wine_trace.log)"), wine_trace_age_,
                wine_trace_, 12);
            box(815, 175, T("PAYLOAD (winerun.log)", "PAYLOAD (winerun.log)"), wine_run_age_, wine_tail_, 6);''', '''            box(676, 150, T("STEPS INSIDE WINE (wine_trace.log)", "PASSI DENTRO WINE (wine_trace.log)"), wine_trace_age_,
                wine_trace_, 5);                                                                                       // v8.68: smaller
            box(834, 76, T("PAYLOAD (winerun.log)", "PAYLOAD (winerun.log)"), wine_run_age_, wine_tail_, 1);
            box(918, 74, T("WINE OUTPUT (wine_out.log)", "OUTPUT DI WINE (wine_out.log)"), -1, wine_out_, 1);            // v8.68: Kimi's new log''')
s = rep(s, '''        wine_tail_ = wine_tail_lines("/data/ps_play/logs/winerun.log", 8, &wine_run_age_);''', '''        wine_tail_ = wine_tail_lines("/data/ps_play/logs/winerun.log", 8, &wine_run_age_);
        { long age_out = -1; wine_out_ = wine_tail_lines("/data/ps_play/logs/wine_out.log", 3, &age_out); } // v8.68''')
s = rep(s, '''        wine_poll_result(); // v7.59
        if (input.is_pressed(Action::confirm))
            wine_send("", feedback); // wineboot: crea il prefisso''', '''        wine_poll_result(); // v7.59
        if (input.nav == Direction::left || input.nav == Direction::right) // v8.68: Wine / Moonlight / Remote desktop
        {
            pc_tab_ = (pc_tab_ + (input.nav == Direction::right ? 1 : 2)) % 3;
            feedback.play(audio::Cue::tab, 0.85f);
        }
        if (pc_tab_ == 1) { if (input.is_pressed(Action::confirm)) ml_open(feedback); return; }
        if (pc_tab_ == 2) { if (input.is_pressed(Action::confirm)) vncform_open(feedback); return; }
        if (input.is_pressed(Action::confirm))
            wine_send("", feedback); // wineboot: crea il prefisso''')
impl = r'''    // ================= v8.68: PC page (Wine, Moonlight, Remote desktop) =================
    int pc_tab_ = 0;
    std::string wine_out_;
    void draw_pc_tabs(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const char *names[3] = {"Wine", "Moonlight", T("Remote desktop", "Desktop remoto")};
        const char *descs[3] = {T("Windows programs on the PS5", "Programmi Windows sulla PS5"),
                                T("Play your PC games (Sunshine)", "Giochi del PC (Sunshine)"),
                                T("See and use your PC (VNC)", "Vedi e usa il PC (VNC)")};
        for (int i = 0; i < 3; ++i)
        {
            const Rect r{kMargin - 10 + i * 590.0f, 272, 570, 140};
            const bool sel = i == pc_tab_;
            if (sel) list.glow(r, 20, 26, page_accent_.with_alpha(0.4f));
            list.rounded_rect(r, 20, sel ? gfx::mix(Color::rgb(0x0d1220), page_accent_, 0.45f) : kWhite.with_alpha(0.06f));
            ui::text(list, fonts.semibold, names[i], r.x + 32, r.y + 60, 32, sel ? kWhite : kWhite.with_alpha(0.75f));
            ui::text(list, fonts.regular, descs[i], r.x + 32, r.y + 104, 20, kWhite.with_alpha(sel ? 0.75f : 0.45f));
            if (sel) list.bordered_rect(r, 20, Color::rgb(0x000000, 0.0f), 3, page_accent_);
        }
        ui::text(list, fonts.regular, T("Left / Right: choose", "Sinistra / Destra: scegli"), 1834, 250, 18, kWhite.with_alpha(0.4f), gfx::Align::right);
    }
    void draw_pc_other(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Rect c{kMargin - 10, 440, 1750, 470};
        list.rounded_rect(c, 22, Color::rgb(0x0b0e17, 0.9f));
        if (pc_tab_ == 1)
        {
            const auto hosts = ml_hosts();
            int paired = 0;
            for (const auto &h : hosts) if (pp_gs_is_paired_file(h.c_str())) ++paired;
            ui::text(list, fonts.display, "Moonlight", c.x + 50, c.y + 80, 40, kWhite);
            ui::paragraph(list, fonts.regular, T("Stream games from your PC at 1080p 60 fps with sound and your pad. Install Sunshine on the PC (free; "
                                                 "GeForce Experience also works), pair it once with a PIN, then pick a game.",
                                                 "Gioca ai giochi del PC a 1080p 60 fps con audio e pad. Installa Sunshine sul PC (gratis; va bene anche "
                                                 "GeForce Experience), abbinalo una volta con un PIN, poi scegli un gioco."),
                          c.x + 50, c.y + 140, 23, c.w - 100, 34, kWhite.with_alpha(0.7f), 3);
            const std::string st = std::to_string(hosts.size()) + T(" PC(s) saved  \xC2\xB7  ", " PC salvati  \xC2\xB7  ") + std::to_string(paired) + T(" paired", " abbinati");
            ui::text(list, fonts.semibold, st.c_str(), c.x + 50, c.y + 290, 24, page_accent_);
            ui::text(list, fonts.regular, T("X: your PCs, pairing and games  \xC2\xB7  in a game hold L1 + R1 + Options to leave",
                                            "X: i tuoi PC, abbinamento e giochi  \xC2\xB7  in gioco tieni L1 + R1 + Options per uscire"),
                     c.x + 50, c.y + 400, 22, kWhite.with_alpha(0.6f));
        }
        else
        {
            std::string last;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/vnc.txt"), "rb"))
            {
                char ln[256] = "";
                if (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; last = ln; }
                std::fclose(f);
            }
            ui::text(list, fonts.display, T("Remote desktop", "Desktop remoto"), c.x + 50, c.y + 80, 40, kWhite);
            ui::paragraph(list, fonts.regular, T("See your PC's screen on the TV and control it with the pad. The PC needs a VNC server "
                                                 "(TightVNC, RealVNC, UltraVNC - free versions are fine).",
                                                 "Vedi lo schermo del PC sulla TV e comandalo col pad. Sul PC serve un server VNC "
                                                 "(TightVNC, RealVNC, UltraVNC - vanno bene le versioni gratuite)."),
                          c.x + 50, c.y + 140, 23, c.w - 100, 34, kWhite.with_alpha(0.7f), 3);
            ui::text(list, fonts.semibold, last.empty() ? T("No PC used yet", "Nessun PC usato finora") : (std::string(T("Last PC: ", "Ultimo PC: ")) + last).c_str(),
                     c.x + 50, c.y + 290, 24, page_accent_);
            ui::text(list, fonts.regular, T("X: connect  \xC2\xB7  Options twice: disconnect", "X: connetti  \xC2\xB7  Options due volte: disconnetti"),
                     c.x + 50, c.y + 400, 22, kWhite.with_alpha(0.6f));
        }
    }
'''
s = rep(s, '    // ================= v8.67: Jailbreak News =================', impl + '    // ================= v8.67: Jailbreak News =================')
# RetroAchievements on the Emulators page
s = rep(s, '''            if (input.is_pressed(Action::menu) && !emus_.empty() && !hh_open_)
            {
                const Emu &em = emus_[static_cast<std::size_t>(std::clamp(grid_sel_, 0, static_cast<int>(emus_.size()) - 1))];''', '''            if (emu_level_ == 0 && input.is_pressed(Action::jump_next) && !hh_open_) // v8.68: RetroAchievements here
            {
                ra_account(feedback);
                break;
            }
            if (input.is_pressed(Action::menu) && !emus_.empty() && !hh_open_)
            {
                const Emu &em = emus_[static_cast<std::size_t>(std::clamp(grid_sel_, 0, static_cast<int>(emus_.size()) - 1))];''')
s = rep(s, '''        page_header(list, "Games", "Emulators");''', '''        page_header(list, "Games", "Emulators");
        if (emu_level_ == 0) // v8.68: RetroAchievements sign-in state
            ui::text(list, fonts.semibold, ra_user_.empty() ? T("RetroAchievements: not signed in  \xC2\xB7  R2", "RetroAchievements: non collegato  \xC2\xB7  R2")
                                                            : (std::string("RetroAchievements: ") + ra_user_ + "  \xC2\xB7  R2").c_str(),
                     1824, 258, 20, ra_user_.empty() ? kWhite.with_alpha(0.5f) : Color::rgb(0xf1c40f), gfx::Align::right);''')
save('src/concepts/psplay.cpp', s)
print('patch_v868_a_pc_page: ok')
