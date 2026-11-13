# v7.51: tile "Wine (PC)" in Tools
# Pagina dedicata a Wine: stato dell'installazione (albero in /data/ps_play/wine), stato del
# jailbreak (senza root Wine non parte), e i comandi: Croce avvia Wine (wineboot: crea il
# prefisso Windows), Quadrato apre il prompt dei comandi (cmd.exe), Triangolo mostra le ultime
# righe dei log. Il payload e' lo stesso di Sviluppatore (assets/payloads/winerun.elf).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    devtools,
    stub,''', '''    devtools,
    winepc, // v7.51
    stub,''')
# tile in Tools, dopo Browser
s = rep(s, '''            {"Browser", "Cronologia web e apertura via QR", Color::rgb(0x3498db), Page::browser,''',
        '''            {"Wine (PC)", "Programmi Windows sulla PS5", Color::rgb(0x7d3c98), Page::winepc,
             FilesMode::all,
             {{"ntdll e wineserver per PS5", S::done},
              {"moduli Windows (PE) inclusi", S::done},
              {"prima accensione: in prova", S::progress}}},
            {"Browser", "Cronologia web e apertura via QR", Color::rgb(0x3498db), Page::browser,''')
# input e disegno
s = rep(s, '''        case Page::devtools:
            update_devtools(input, feedback);
            break;''', '''        case Page::devtools:
            update_devtools(input, feedback);
            break;
        case Page::winepc: // v7.51
            update_winepc(input, feedback);
            break;''')
s = rep(s, '''            case Page::devtools:
                draw_devtools(list);
                break;''', '''            case Page::devtools:
                draw_devtools(list);
                break;
            case Page::winepc: // v7.51
                draw_winepc(list);
                break;''')
# funzioni
s = rep(s, '''    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {''', '''    // ---------------- v7.51: Wine (PC) ----------------
    std::string wine_root() const { return std::string(psplay::dp("/data/ps_play")) + "/wine"; }
    bool wine_installed() const { return ::access((wine_root() + "/lib/ntdll.so").c_str(), R_OK) == 0; }
    void wine_send(const char *exe, app::Feedback &feedback)
    {
        if (!wine_installed())
        {
            wine_note_ = T("Copy the wine folder to /data/ps_play/wine first",
                           "Copia prima la cartella wine in /data/ps_play/wine");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        if (exe && *exe)
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wine/run.txt"), "wb"))
            {
                std::fprintf(f, "%s\\n", exe);
                std::fclose(f);
            }
        std::string elf;
        for (const char *p : {"/app0/assets/payloads/winerun.elf", "/data/ps_play/winerun.elf",
                              "/mnt/usb0/winerun.elf"})
            if (::access(p, R_OK) == 0)
            {
                elf = p;
                break;
            }
        if (elf.empty())
        {
            wine_note_ = T("winerun.elf not found", "winerun.elf non trovato");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, elf.c_str());
        PPL_I("wine", "avvio %s -> elfldr :9021: %s", exe ? exe : "wineboot", sent ? "inviato" : "FALLITO");
        wine_note_ = sent ? T("Started: results in winerun.log and wine_out.log",
                              "Avviato: risultati in winerun.log e wine_out.log")
                          : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
        feedback.play(sent ? audio::Cue::open : audio::Cue::error, 0.9f);
    }
    void update_winepc(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::confirm))
            wine_send("", feedback); // wineboot: crea il prefisso
        if (input.is_pressed(Action::west))
            wine_send("cmd.exe", feedback);
        if (input.is_pressed(Action::north)) // ultime righe dei log
        {
            wine_tail_.clear();
            for (const char *p : {"/data/ps_play/logs/winerun.log", "/data/ps_play/logs/wine_out.log"})
                if (FILE *f = std::fopen(psplay::dp(p), "rb"))
                {
                    std::fseek(f, 0, SEEK_END);
                    const long sz = std::ftell(f);
                    const long want = std::min(sz, 1200L);
                    std::fseek(f, sz - want, SEEK_SET);
                    std::string body(static_cast<std::size_t>(want), '\\0');
                    body.resize(std::fread(&body[0], 1, body.size(), f));
                    std::fclose(f);
                    wine_tail_ += body;
                    wine_tail_ += "\\n";
                }
            if (wine_tail_.empty())
                wine_tail_ = T("No logs yet", "Nessun log ancora");
            feedback.play(audio::Cue::open, 0.8f);
        }
    }
    void draw_winepc(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        page_header(list, T("Tools", "Strumenti"), "Wine (PC)");
        ui::paragraph(list, fonts.regular,
                      T("Run Windows programs on the PS5. Wine's core (ntdll, wineserver) is built for this "
                        "console; wineserver runs as a thread because the PS5 cannot start a second process.",
                        "Esegue programmi Windows sulla PS5. Il cuore di Wine (ntdll, wineserver) e' compilato per "
                        "questa console; wineserver gira come thread perche' la PS5 non avvia secondi processi."),
                      kMargin, 268, 21, 1500, 30, kWhite.with_alpha(0.7f), 3);
        const bool inst = wine_installed();
        const bool root = psplay::g_root;
        float y = 380;
        auto row = [&](const char *k, const std::string &v, bool ok) {
            list.circle(kMargin + 8, y - 7, 7, ok ? Color::rgb(0x58d68d) : Color::rgb(0xe74c3c));
            ui::text(list, fonts.semibold, k, kMargin + 30, y, 22, kWhite);
            ui::text(list, fonts.regular, v.c_str(), kMargin + 420, y, 21, kWhite.with_alpha(0.75f));
            y += 42;
        };
        row(T("Installation", "Installazione"), inst ? wine_root() : std::string(T("copy the wine folder to ", "copia la cartella wine in ")) + wine_root(), inst);
        row("Jailbreak", root ? std::string("root") : std::string(T("sandbox: Wine cannot start", "sandbox: Wine non puo' partire")), root);
        row(T("Windows prefix", "Prefisso Windows"),
            ::access((wine_root() + "/prefix/drive_c").c_str(), R_OK) == 0 ? "drive_c"
                                                                           : std::string(T("not created yet (Cross)", "non ancora creato (Croce)")),
            ::access((wine_root() + "/prefix/drive_c").c_str(), R_OK) == 0);
        if (!wine_tail_.empty())
        {
            const Rect box{kMargin, 530, 1824 - kMargin, 400};
            list.rounded_rect(box, 14, Color::rgb(0x0b0e17, 0.9f));
            ui::paragraph(list, fonts.mono, wine_tail_.c_str(), box.x + 18, box.y + 32, 16, box.w - 36, 22,
                          kWhite.with_alpha(0.8f), 16);
        }
        ui::text(list, fonts.regular,
                 !wine_note_.empty() ? wine_note_.c_str()
                                     : T("Cross: start Wine (creates the prefix)  \\xC2\\xB7  Square: command prompt  \\xC2\\xB7  Triangle: show logs",
                                         "Croce: avvia Wine (crea il prefisso)  \\xC2\\xB7  Quadrato: prompt dei comandi  \\xC2\\xB7  Triangolo: mostra i log"),
                 kMargin, 1000, 20, wine_note_.empty() ? kWhite.with_alpha(0.55f) : page_accent_);
    }

    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {''')
s = rep(s, '''    int web_bm_sel_ = 0; // v7.42''', '''    int web_bm_sel_ = 0; // v7.42
    std::string wine_note_, wine_tail_; // v7.51''')
save('src/concepts/psplay.cpp', s)
print('patch_v751_b_wine_tile: ok')

# il payload ora legge run.txt: cosi' il tile puo' scegliere quale programma avviare
import shutil, subprocess
HERE = os.path.dirname(os.path.abspath(__file__))
sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
out = os.path.join(HERE, 'winerun.elf')
src = os.path.join(ROOT, 'tools/wine_ps5/winerun_payload.c')
try:
    subprocess.check_call([os.path.join(sdk, 'bin/prospero-clang'), '-Wall', '-g', '-rdynamic', '-o', out, src])
except Exception as e:
    assert os.path.exists(out), 'winerun.elf mancante: %s' % e
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/winerun.elf'))
print('payload winerun aggiornato (legge run.txt)')
