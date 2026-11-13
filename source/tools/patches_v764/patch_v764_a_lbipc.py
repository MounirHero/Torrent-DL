# v7.64: Ladybird fase 3 - prova di fattibilita' dell'IPC fra due payload (R2 nella pagina)
#
# Ladybird separa interfaccia, contenuto, rete e immagini in processi diversi e passa ai figli il
# canale IPC per eredita'. Sulla PS5 i servizi sarebbero payload lanciati da elfldr, che non
# ereditano nulla. Questa prova verifica sulla console, prima di scrivere le patch a Ladybird:
#  1. socket locale con percorso in /data (bind/listen/accept fra processi diversi)
#  2. che elfldr AVVII UN SECONDO PAYLOAD mentre il primo e' in esecuzione (il padre lancia il
#     figlio inviandolo a elfldr; il figlio e' incorporato nel padre)
#  3. che il figlio trovi il socket da solo (file "biglietto": elfldr non passa argomenti)
#  4. passaggio di descrittori (SCM_RIGHTS) con tre metodi di memoria condivisa:
#     shm_open(SHM_ANON) - il ramo BSD di Ladybird; memfd_create NON esiste sulla PS5 -,
#     shm_open con nome, file cancellato. Ognuno scrive meta' blocco e verifica l'altra meta'.
#  5. il verso opposto (figlio -> padre) e la velocita' del socket (32 MB)
# Provato sul PC con il figlio avviato senza ereditare il socket (fork+exec): tutto funziona
# (SHM_ANON non esiste su Linux, sulla PS5 si'); trovato e corretto un errore di confini dei
# messaggi sul socket a flusso (241 byte persi nel trasferimento: ora il figlio conferma READY).
# Pagina Ladybird: R2 avvia la prova; il riquadro mostra lbipc.log e lbipc_child.log dal vivo.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'lbipc_parent.elf'), os.path.join(ROOT, 'assets/payloads/lbipc_parent.elf'))
s = load('src/concepts/psplay.cpp')
# R2: avvio della prova
s = rep(s, '''        if (input.is_pressed(Action::west) && !lb_busy_)
        {
            const char *elf = "/app0/assets/payloads/ppfs_demo.elf";''', '''        if (input.is_pressed(Action::jump_next) && !lb_busy_) // v7.64: prova IPC della fase 3
        {
            const char *elf = "/app0/assets/payloads/lbipc_parent.elf";
            if (::access(elf, R_OK) != 0)
                lb_note_ = T("lbipc_parent.elf not found", "lbipc_parent.elf non trovato");
            else
            {
                ::unlink(psplay::dp("/data/ps_play/logs/lbipc.log"));
                ::unlink(psplay::dp("/data/ps_play/logs/lbipc_child.log"));
                lb_busy_ = true;
                lb_ipc_on_ = true;
                lb_ipc_t_ = 0.0f;
                lb_note_ = T("Phase 3 test started: results below", "Prova della fase 3 avviata: risultati qui sotto");
                if (!psplay::spawn_worker("lb_send", &PsPlay::lb_send_worker, new LbJob{this, elf}))
                    lb_busy_ = false;
            }
            feedback.play(audio::Cue::open, 0.8f);
        }
        if (lb_ipc_on_ && (lb_ipc_t_ -= dt) <= 0.0f) // risultati della prova, ogni secondo
        {
            lb_ipc_t_ = 1.0f;
            long age = -1;
            lb_ipc_log_ = wine_tail_lines("/data/ps_play/logs/lbipc.log", 14, &age);
            const std::string child = wine_tail_lines("/data/ps_play/logs/lbipc_child.log", 6, &age);
            if (!child.empty())
                lb_ipc_log_ += T("--- child ---\\n", "--- figlio ---\\n") + child;
            if (lb_ipc_log_.empty())
                lb_ipc_log_ = T("(waiting for the test log...)", "(in attesa del log della prova...)");
        }
        if (input.is_pressed(Action::west) && !lb_busy_)
        {
            const char *elf = "/app0/assets/payloads/ppfs_demo.elf";''')
# riquadro dei risultati (al posto del testo d'aiuto quando non c'e' un produttore)
s = rep(s, '''        else
            ui::paragraph(list, fonts.regular,
                          T("Not connected. Ladybird will run as a payload and send its frames here. To test the "''', '''        else if (lb_ipc_on_) // v7.64: risultati della prova IPC
        {
            ui::text(list, fonts.semibold, T("PHASE 3 TEST: IPC BETWEEN TWO PAYLOADS", "PROVA FASE 3: IPC FRA DUE PAYLOAD"),
                     200, 225, 20, page_accent_, gfx::Align::left, 1.5f);
            ui::paragraph(list, fonts.mono, lb_ipc_log_.c_str(), 200, 265, 16, 1520, 22, kWhite.with_alpha(0.88f), 34);
        }
        else
            ui::paragraph(list, fonts.regular,
                          T("Not connected. Ladybird will run as a payload and send its frames here. To test the "''')
s = rep(s, '''"Triangle: address  \\xC2\\xB7  Square: demo  \\xC2\\xB7  Options: close",''',
        '''"Triangle: address  \\xC2\\xB7  Square: demo  \\xC2\\xB7  R2: IPC test  \\xC2\\xB7  Options: close",''')
s = rep(s, '''"Triangolo: indirizzo  \\xC2\\xB7  Quadrato: demo  \\xC2\\xB7  Options: chiudi"),''',
        '''"Triangolo: indirizzo  \\xC2\\xB7  Quadrato: demo  \\xC2\\xB7  R2: prova IPC  \\xC2\\xB7  Options: chiudi"),''')
s = rep(s, '''    std::atomic<bool> lb_busy_{false};''', '''    std::atomic<bool> lb_busy_{false};
    bool lb_ipc_on_ = false; // v7.64: prova IPC della fase 3
    float lb_ipc_t_ = 0.0f;
    std::string lb_ipc_log_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v764_a_lbipc: ok')
