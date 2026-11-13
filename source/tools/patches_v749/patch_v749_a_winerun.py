# v7.49: avvio di Wine dalla pagina Sviluppatore (tappa 3, prima accensione)
# Costruito in questa sessione, per la PS5: ntdll.so (parte Unix di Wine, con lo strato
# PS5), wineserver.so (il server come libreria, per girare in un thread: la PS5 non avvia
# secondi processi), il caricatore wine, e i moduli Windows veri in formato PE (ntdll.dll,
# kernel32.dll, kernelbase.dll, wineboot.exe, cmd.exe) compilati con clang.
# assets/payloads/winerun.elf carica ntdll.so e chiama il punto d'ingresso di Wine chiedendo
# di eseguire wineboot.exe (crea il prefisso Windows). Prepara prefisso e variabili e scrive
# /data/ps_play/logs/winerun.log (passi) e wine_out.log (messaggi di Wine).
# Nella pagina Sviluppatore: Croce invia il payload (R3 diagnosi, L3 caricatore PE,
# Options diagnosi tappa 3). Serve l'albero in /data/ps_play/wine (vedi LEGGIMI).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'winerun.elf'), os.path.join(ROOT, 'assets/payloads/winerun.elf'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_pressed(Action::menu)) // v7.47: diagnosi dell'architettura di Wine (tappa 3)''',
        '''        if (input.is_pressed(Action::confirm)) // v7.49: avvio di Wine
        {
            std::string elf;
            for (const char *p : {"/app0/assets/payloads/winerun.elf", "/data/ps_play/winerun.elf",
                                  "/mnt/usb0/winerun.elf"})
                if (::access(p, R_OK) == 0)
                {
                    elf = p;
                    break;
                }
            if (::access(psplay::dp("/data/ps_play/wine/lib/ntdll.so"), R_OK) != 0)
                diag_banner_ = T("Copy the wine folder to /data/ps_play/wine first",
                                 "Copia prima la cartella wine in /data/ps_play/wine");
            else if (elf.empty())
                diag_banner_ = T("winerun.elf not found", "winerun.elf non trovato");
            else
            {
                const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, elf.c_str());
                PPL_I("wine", "avvio di Wine %s -> elfldr :9021: %s", elf.c_str(), sent ? "inviato" : "FALLITO");
                diag_banner_ = sent ? T("Wine starting: see winerun.log and wine_out.log",
                                        "Wine in avvio: vedi winerun.log e wine_out.log")
                                    : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
            }
            diag_banner_t_ = 6.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::menu)) // v7.47: diagnosi dell'architettura di Wine (tappa 3)''')
s = rep(s, '''            add(B::options, T("Wine stage 3 probe", "Diagnosi Wine tappa 3"));''',
        '''            add(B::options, T("Wine stage 3 probe", "Diagnosi Wine tappa 3"));
            add(B::cross, T("Start Wine", "Avvia Wine"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v749_a_winerun: ok')
