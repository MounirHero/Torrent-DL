# v7.46: TAPPA 2 del porting di Wine - caricatore di programmi Windows (PE)
# La v7.45 ha dimostrato sulla console che la memoria eseguibile funziona (ritorno 0x5AFE),
# che si riservano 1 e 4 GB, che c'e' spazio sotto i 4 GB (programmi a 32 bit) e che restano
# 8142 MB liberi. Si passa quindi al caricatore.
#  - assets/payloads/winepe.elf: carica un .exe a 64 bit, lo mappa in memoria JIT (scrivibile
#    + eseguibile), applica le rilocazioni, risolve le importazioni verso funzioni dell'ospite
#    (finta PSPLAY.DLL) e chiama il punto d'ingresso con la convenzione di chiamata Windows
#    (ponti in assembly: il compilatore della PS5 non accetta l'attributo ms_abi)
#  - assets/wine/test1.exe, test2.exe: eseguibili Windows minimi costruiti da tools/.../mkpe.py
#    (test1 restituisce 0x5AFE; test2 usa una rilocazione e un'importazione, stampa una stringa
#    tramite l'ospite e restituisce 0x1234); copiati in /data/ps_play/wine/ al primo avvio
#  - pagina Sviluppatore: L3 invia il caricatore (R3 resta la diagnosi)
# Provato sul PC con gli handle JIT simulati da memfd: entrambi i file eseguiti correttamente,
# AddressSanitizer e UBSan puliti.
import io, os, shutil, subprocess
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# eseguibili di prova e payload
subprocess.check_call(['python3', os.path.join(HERE, 'mkpe.py'), HERE])
sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
cc = os.path.join(sdk, 'bin/prospero-clang')
out = os.path.join(HERE, 'winepe.elf')
try:
    subprocess.check_call([cc, '-Wall', '-g', '-rdynamic', '-o', out, os.path.join(HERE, 'winepe_payload.c')])
except Exception as e:
    assert os.path.exists(out), 'winepe.elf mancante e compilazione non riuscita: %s' % e
    print("  (uso winepe.elf gia' compilato)")
os.makedirs(os.path.join(ROOT, 'assets/payloads'), exist_ok=True)
os.makedirs(os.path.join(ROOT, 'assets/wine'), exist_ok=True)
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/winepe.elf'))
for f in ('test1.exe', 'test2.exe'):
    shutil.copyfile(os.path.join(HERE, f), os.path.join(ROOT, 'assets/wine', f))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_pressed(Action::r3)) // v7.44: diagnosi Wine come payload (fuori dall'app)''',
        '''        if (input.is_pressed(Action::l3)) // v7.46: caricatore di programmi Windows (tappa 2)
        {
            // i due .exe di prova vanno dove il payload li cerca
            ::mkdir(psplay::dp("/data/ps_play/wine"), 0777);
            for (const char *n : {"test1.exe", "test2.exe"})
            {
                const std::string dst = std::string(psplay::dp("/data/ps_play/wine")) + "/" + n;
                if (::access(dst.c_str(), R_OK) != 0)
                {
                    psplay::gt::CopyStats cs;
                    psplay::gt::copy_file(std::string("/app0/assets/wine/") + n, dst, cs);
                }
            }
            std::string elf;
            for (const char *p : {"/app0/assets/payloads/winepe.elf", "/data/ps_play/winepe.elf",
                                  "/mnt/usb0/winepe.elf"})
                if (::access(p, R_OK) == 0)
                {
                    elf = p;
                    break;
                }
            if (elf.empty())
                diag_banner_ = T("winepe.elf not found", "winepe.elf non trovato");
            else
            {
                const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, elf.c_str());
                PPL_I("winepe", "caricatore PE %s -> elfldr :9021: %s", elf.c_str(), sent ? "inviato" : "FALLITO");
                diag_banner_ = sent ? T("PE loader sent: results in /data/ps_play/logs/winepe.log",
                                        "Caricatore PE inviato: risultati in /data/ps_play/logs/winepe.log")
                                    : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
            }
            diag_banner_t_ = 5.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::r3)) // v7.44: diagnosi Wine come payload (fuori dall'app)''')
s = rep(s, '''        if (page_ == Page::devtools) // v7.43
            add(B::right_stick, T("Wine probe", "Diagnosi Wine"));''', '''        if (page_ == Page::devtools) // v7.43 / v7.46
        {
            add(B::right_stick, T("Wine probe", "Diagnosi Wine"));
            add(B::left_stick, T("Run a Windows exe", "Esegui un .exe Windows"));
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v746_a_winepe: ok')
