# v7.44: diagnosi Wine come payload separato (dai risultati della v7.43 sulla console)
# Dalla v7.43 sappiamo:
#  - sceKernelDlsym sull'handle di libkernel (0x2001) NON risolve i simboli (tutti 0);
#  - mmap(PROT_READ|WRITE|EXEC) riesce ma la pagina NON e' eseguibile: saltarci sopra da'
#    SIGSEGV "permesso negato" (il sistema separa scrittura ed esecuzione). E' la prova che
#    ha bloccato l'app.
# Quindi: niente prove di esecuzione dentro l'app. Il payload assets/winecheck.elf (compilato
# con il payload SDK, importa direttamente le funzioni JIT) viene inviato a elfldr su :9021 e
# gira fuori dall'app: se salta, muore solo lui. Scrive /data/ps_play/logs/winecheck.log.
# Prove: API JIT (alias RW/RX, scrive ED ESEGUE), alias via shm_open, riserve 1/4 GB, memoria
# sotto i 4 GB, memoria disponibile, dlopen/dlsym veri.
import io, os, shutil, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# payload nel pacchetto (ricompilato se c'e' l'SDK, altrimenti si usa quello degli script)
sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
cc = os.path.join(sdk, 'bin/prospero-clang')
out = os.path.join(HERE, 'winecheck.elf')
try:  # ricompila se l'SDK dei payload e' utilizzabile, altrimenti usa l'ELF degli script
    subprocess.check_call([cc, '-Wall', '-g', '-rdynamic', '-o', out, os.path.join(HERE, 'winecheck_payload.c')])
except Exception as e:
    assert os.path.exists(out), 'winecheck.elf mancante e compilazione non riuscita: %s' % e
    print('  (uso winecheck.elf gia\' compilato)')
os.makedirs(os.path.join(ROOT, 'assets/payloads'), exist_ok=True)
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/winecheck.elf'))

s = load('src/concepts/psplay.cpp')
# niente piu' prove di esecuzione dentro l'app
s = rep(s, '''        if (input.is_pressed(Action::r3)) // v7.43: diagnosi "Wine su PS5"
        {
            psplay::spawn_worker("winecheck", &PsPlay::winecheck_worker, nullptr);
            diag_banner_ = T("Wine probe running: see the log ([winecheck])",
                             "Diagnosi Wine in corso: vedi il log ([winecheck])");
            diag_banner_t_ = 4.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }''', '''        if (input.is_pressed(Action::r3)) // v7.44: diagnosi Wine come payload (fuori dall'app)
        {
            std::string elf;
            for (const char *p : {"/app0/assets/payloads/winecheck.elf",
                                  "/data/ps_play/winecheck.elf", "/mnt/usb0/winecheck.elf"})
                if (::access(p, R_OK) == 0)
                {
                    elf = p;
                    break;
                }
            if (elf.empty())
                diag_banner_ = T("winecheck.elf not found", "winecheck.elf non trovato");
            else
            {
                const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, elf.c_str());
                PPL_I("winecheck", "payload %s -> elfldr :9021: %s", elf.c_str(), sent ? "inviato" : "FALLITO");
                diag_banner_ = sent ? T("Wine probe sent: results in /data/ps_play/logs/winecheck.log",
                                        "Diagnosi Wine inviata: risultati in /data/ps_play/logs/winecheck.log")
                                    : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
            }
            diag_banner_t_ = 5.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }''')
s = rep(s, '''    static void *winecheck_worker(void *) // v7.43
    {
        pp_winecheck_run();
        return nullptr;
    }

''', '')
s = rep(s, '''extern "C" void pp_winecheck_run(void);                  // v7.43
''', '')
save('src/concepts/psplay.cpp', s)

# il modulo in-app non serve piu' (le prove di esecuzione stanno nel payload)
src = os.path.join(ROOT, 'src/ppcore/pp_winecheck.c')
if os.path.exists(src):
    os.remove(src)
print('patch_v744_a_payload: ok')
