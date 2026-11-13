# v9.00 (b): PS2 = the ps5sx2 app, no bundled eboot.
#  - assets/ps5sx2/PPSA99203/eboot.bin (35 MB, v6.0 "1-click install" copy) is removed from the project and the package.
#  - PS2 tile: ps5sx2 installed (PPSA99203, pkg_detail::app_exists or /data/homebrew/PPSA99203/eboot.bin) -> launched
#    like a game; else an installer found (ps5sx2-aio.elf / PS5SX2Installer.elf in /data/ps_play, Downloads or USB) ->
#    sent to the ELF loader; else the installer is downloaded from the project's releases and the next press sends it.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = os.path.join(ROOT, 'assets/ps5sx2')
if os.path.isdir(p):
    shutil.rmtree(p)
s = load('src/concepts/psplay.cpp')
a = s.index('''                    if (em.name == "PS2")
                    {
                        // v7.39: installer completo ps5sx2-aio.elf, inviato a elfldr''')
b = s.index('''                        feedback.play(audio::Cue::open, 0.9f);
                    }
                    else
                    {''', a)
s = s[:a] + '''                    if (em.name == "PS2")
                    { // v9.00: the ps5sx2 app if installed, else its installer (no bundled eboot any more)
                        const bool installed = psplay::pkg_detail::app_exists("PPSA99203") == 1 || ::access("/data/homebrew/PPSA99203/eboot.bin", F_OK) == 0;
                        if (installed)
                        {
                            const bool ok = gd_launch("PPSA99203");
                            PPL_I("emu", "PS2: ps5sx2 installed, launch %s", ok ? "ok" : "failed");
                            store_note_ = ok ? T("Starting ps5sx2", "Avvio ps5sx2") : T("ps5sx2 is installed but did not start", "ps5sx2 e' installato ma non si e' avviato");
                            feedback.play(ok ? audio::Cue::open : audio::Cue::error, 0.9f);
                            return;
                        }
                        std::string inst;
                        const std::string dl = psplay::Downloader::kDir();
                        for (const std::string &p : {std::string("/data/ps_play/ps5sx2-aio.elf"), std::string("/data/ps_play/PS5SX2Installer.elf"),
                                                     dl + "/ps5sx2-aio.elf", dl + "/PS5SX2Installer.elf",
                                                     std::string("/mnt/usb0/ps5sx2-aio.elf"), std::string("/mnt/usb1/ps5sx2-aio.elf"),
                                                     std::string("/mnt/usb0/PS5SX2Installer.elf"), std::string("/mnt/usb1/PS5SX2Installer.elf")})
                            if (::access(p.c_str(), R_OK) == 0) { inst = p; break; }
                        if (!inst.empty())
                        {
                            const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, inst.c_str());
                            PPL_I("emu", "PS2: ps5sx2 installer %s -> elfldr :9021: %s", inst.c_str(), sent ? "sent" : "FAILED");
                            store_note_ = sent ? T("ps5sx2 installer started: follow the messages on screen, then press PS2 again",
                                                   "Installer di ps5sx2 avviato: segui i messaggi a schermo, poi premi di nuovo PS2")
                                               : T("The ELF loader is not listening on :9021", "L'ELF loader non e' in ascolto su :9021");
                            feedback.play(sent ? audio::Cue::open : audio::Cue::error, 0.9f);
                            return;
                        }
                        downloader_.add("PS5SX2Installer.elf", "https://github.com/Swordpdf/PS5SX2/releases/latest/download/PS5SX2Installer.elf");
                        PPL_I("emu", "PS2: ps5sx2 not installed, downloading its installer");
                        store_note_ = T("Downloading the ps5sx2 installer: press PS2 again when it has finished",
                                        "Scarico l'installer di ps5sx2: premi di nuovo PS2 quando ha finito");
''' + s[b:]
save('src/concepts/psplay.cpp', s)
print('patch_v900_b_ps5sx2: ok (bundled eboot removed: %s)' % (not os.path.isdir(p)))
