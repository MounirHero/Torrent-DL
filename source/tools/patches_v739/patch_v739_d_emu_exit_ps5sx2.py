# v7.39: emulatori - uscita con L3+R3, installer PS5SX2 tramite ELF (ps5sx2-aio.elf)
#  - L3+R3 premuti insieme durante il gioco: esce (come "Esci" del menu: core fermato,
#    ritorno alla lista ROM); avviso "L3+R3: esci" nei primi 3 secondi
#  - scheda "PS5SX2 Installer": se trova ps5sx2-aio.elf (/data/ps_play, pacchetto dell'app,
#    radice delle chiavette USB) lo invia a elfldr (127.0.0.1:9021); altrimenti il metodo di
#    prima (cartella inclusa nel pacchetto o download dell'installer)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void update_emuplay(const InputFrame &input, app::Feedback &feedback)
    {
        std::uint32_t b = 0;''', '''    void update_emuplay(const InputFrame &input, app::Feedback &feedback)
    {
        // v7.39: L3+R3 insieme = esci dal gioco, in qualsiasi momento
        if (input.is_held(Action::l3) && input.is_held(Action::r3) &&
            (input.is_pressed(Action::l3) || input.is_pressed(Action::r3)))
        {
            PPL_I("emulatori", "uscita con L3+R3");
            emu_menu_ = false;
            emu_stop();
            page_ = Page::emulators;
            emu_level_ = 1;
            apply_palette(false);
            feedback.play(audio::Cue::back, 0.8f);
            return;
        }
        std::uint32_t b = 0;''')
s = rep(s, '''        const Rect dst{0, 0, 1920, 1080}; // v7.39: il buffer e' gia' 1920x1080 impaginato
        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);''', '''        const Rect dst{0, 0, 1920, 1080}; // v7.39: il buffer e' gia' 1920x1080 impaginato
        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);
        if (emu_diag_frames_ < 180 && !emu_menu_) // v7.39: promemoria uscita
        {
            const Rect pill{1920 - 360, 36, 320, 48};
            list.rounded_rect(pill, 24, Color::rgb(0x000000, 0.65f));
            ui::text(list, context_.fonts.semibold, T("L3 + R3: exit", "L3 + R3: esci"), pill.cx(), pill.cy() + 7, 20,
                     kWhite, gfx::Align::center);
        }''')
s = rep(s, '''                    if (em.name == "PS2")
                    {
                        if (::access("/data/homebrew/PPSA99203/eboot.bin", F_OK) == 0)''', '''                    if (em.name == "PS2")
                    {
                        // v7.39: installer completo ps5sx2-aio.elf, inviato a elfldr
                        std::string aio;
                        for (const char *p : {"/data/ps_play/ps5sx2-aio.elf", "/app0/assets/ps5sx2/ps5sx2-aio.elf",
                                              "/mnt/usb0/ps5sx2-aio.elf", "/mnt/usb1/ps5sx2-aio.elf"})
                            if (::access(p, R_OK) == 0)
                            {
                                aio = p;
                                break;
                            }
                        if (!aio.empty())
                        {
                            const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, aio.c_str());
                            PPL_I("emu", "PS5SX2 installer %s -> elfldr :9021: %s", aio.c_str(), sent ? "inviato" : "FALLITO");
                            store_note_ = sent ? T("PS5SX2 installer started: follow the on-screen messages",
                                                   "Installer PS5SX2 avviato: segui i messaggi a schermo")
                                               : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
                            feedback.play(sent ? audio::Cue::open : audio::Cue::error, 0.9f);
                        }
                        else if (::access("/data/homebrew/PPSA99203/eboot.bin", F_OK) == 0)''')
s = rep(s, '''                              inst ? T("Installed: start it from the PS5 home screen", "Installato: avvialo dalla home della PS5")
                                   : T("Cross: install the PS2 emulator (PS5SX2)", "Croce: installa l'emulatore PS2 (PS5SX2)"),''',
        '''                              inst ? T("Installed: start it from the PS5 home screen (Cross: run the installer again)",
                                       "Installato: avvialo dalla home della PS5 (Croce: riesegui l'installer)")
                                   : T("Cross: run the PS5SX2 installer (ps5sx2-aio.elf)", "Croce: avvia l'installer PS5SX2 (ps5sx2-aio.elf)"),''')
save('src/concepts/psplay.cpp', s)
print('patch_v739_d_emu_exit_ps5sx2: ok')
