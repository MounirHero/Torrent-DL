# v7.47: TAPPA 3 del porting di Wine - diagnosi dell'architettura
# La v7.46 ha superato la tappa 2 sulla console: i due .exe sono stati eseguiti, con
# rilocazioni, importazioni e convenzione di chiamata Windows ("ciao dal programma Windows",
# 0x5AFE e 0x1234). Ora servono le tre condizioni su cui poggia Wine vero:
#  1) TEB tramite GS: il codice Windows legge gs:[0x30]. Wine su FreeBSD usa
#     amd64_set_gsbase(), che l'SDK PS5 non esporta; c'e' pero' sysarch(), la chiamata
#     sottostante (AMD64_SET_GSBASE = 131). Senza questo nessun programma Windows vero gira.
#  2) secondo processo per wineserver: fork e sceKernelSpawn stanno solo in libkernel_sys
#     (non disponibile); posix_spawn c'e' in libSceLibcInternal: la prova dice se funziona
#     davvero, altrimenti wineserver dovra' girare come thread nello stesso processo.
#  3) protocollo client/server: socketpair con passaggio di descrittori; segnali con
#     ripristino e pila separata (Wine trasforma gli errori di memoria in eccezioni Windows);
#     TEB diverso per ogni thread.
# assets/payloads/wine3.elf; pagina Sviluppatore: Options lo invia (R3 diagnosi, L3 PE).
# Provato sul PC con sysarch tradotto in arch_prctl: tutte e cinque le prove riuscite.
import io, os, shutil, subprocess
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
cc = os.path.join(sdk, 'bin/prospero-clang')
out = os.path.join(HERE, 'wine3.elf')
try:
    subprocess.check_call([cc, '-Wall', '-g', '-rdynamic', '-o', out, os.path.join(HERE, 'wine3_payload.c')])
except Exception as e:
    assert os.path.exists(out), 'wine3.elf mancante e compilazione non riuscita: %s' % e
    print("  (uso wine3.elf gia' compilato)")
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/wine3.elf'))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_pressed(Action::l3)) // v7.46: caricatore di programmi Windows (tappa 2)''',
        '''        if (input.is_pressed(Action::menu)) // v7.47: diagnosi dell'architettura di Wine (tappa 3)
        {
            std::string elf;
            for (const char *p : {"/app0/assets/payloads/wine3.elf", "/data/ps_play/wine3.elf",
                                  "/mnt/usb0/wine3.elf"})
                if (::access(p, R_OK) == 0)
                {
                    elf = p;
                    break;
                }
            if (elf.empty())
                diag_banner_ = T("wine3.elf not found", "wine3.elf non trovato");
            else
            {
                const bool sent = psplay::tcp_send_file("127.0.0.1", 9021, elf.c_str());
                PPL_I("wine3", "diagnosi architettura %s -> elfldr :9021: %s", elf.c_str(), sent ? "inviata" : "FALLITA");
                diag_banner_ = sent ? T("Stage 3 probe sent: results in /data/ps_play/logs/wine3.log",
                                        "Diagnosi tappa 3 inviata: risultati in /data/ps_play/logs/wine3.log")
                                    : T("elfldr not listening on :9021", "elfldr non in ascolto su :9021");
            }
            diag_banner_t_ = 5.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::l3)) // v7.46: caricatore di programmi Windows (tappa 2)''')
s = rep(s, '''            add(B::left_stick, T("Run a Windows exe", "Esegui un .exe Windows"));''',
        '''            add(B::left_stick, T("Run a Windows exe", "Esegui un .exe Windows"));
            add(B::options, T("Wine stage 3 probe", "Diagnosi Wine tappa 3"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v747_a_wine3: ok')
