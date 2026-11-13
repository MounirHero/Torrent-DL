# v7.66: trasporto dei fotogrammi su memoria condivisa POSIX; prove sperimentali con conferma
#
# Dal log della console: QUADRATO nella pagina Ladybird (produttore dimostrativo ppfs_demo.elf)
# alle 17:39:19.558, invio riuscito alle 17:39:19.663, poi il log finisce: la console si spegne.
# La prova IPC in quella sessione NON era partita.
# Primo sospettato: il trasporto v1 usava un FILE in /data mappato MAP_SHARED, scritto 60
# volte al secondo (3,7 MB a fotogramma) e mappato anche da PS Play; il filesystem di /data
# ha gia' mostrato di non supportare operazioni normali su FreeBSD (socket locali: EOPNOTSUPP).
#  - frameshare.h v2: shm_open con nome (nessun filesystem); il localizzatore "file:" della v1
#    viene rifiutato. Provato sul PC: connessione, ~30 fotogrammi/s, cursore e clic, chiusura
#    senza residui, rifiuto del localizzatore v1; ASan/UBSan puliti.
#  - PS Play: all'apertura della pagina cancella il vecchio frames.bin e un localizzatore v1.
#  - ppfs_demo: 30 fotogrammi al secondo, chiusura pulita (shm_unlink).
#  - prova IPC v3: tolto il metodo "file in /data" mappato; log con fsync a ogni riga, cosi'
#    dopo un crash l'ultima riga scritta e' quella dell'ultimo passo eseguito.
#  - Quadrato e R2: conferma doppia (avviso, poi seconda pressione entro 5 s).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'frameshare.h'), os.path.join(ROOT, 'src/psplay/frameshare.h'))
shutil.copyfile(os.path.join(HERE, 'ppfs_demo.elf'), os.path.join(ROOT, 'assets/payloads/ppfs_demo.elf'))
shutil.copyfile(os.path.join(HERE, 'lbipc_parent.elf'), os.path.join(ROOT, 'assets/payloads/lbipc_parent.elf'))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void update_ladybird(const InputFrame &input, app::Feedback &feedback)
    {
        const float dt = fm_dt_ > 0.0f ? fm_dt_ : 1.0f / 60.0f;''', '''    // v7.66: conferma doppia per le prove sperimentali (una ha preceduto lo spegnimento della console)
    bool lb_confirmed(int which)
    {
        if (lb_arm_ == which && lb_arm_t_ > 0.0f)
        {
            lb_arm_ = 0;
            return true;
        }
        lb_arm_ = which;
        lb_arm_t_ = 5.0f;
        lb_note_ = T("Experimental test: it could restart the console. Press again within 5 s to start it",
                     "Prova sperimentale: potrebbe riavviare la console. Premi di nuovo entro 5 s per avviarla");
        return false;
    }
    void update_ladybird(const InputFrame &input, app::Feedback &feedback)
    {
        const float dt = fm_dt_ > 0.0f ? fm_dt_ : 1.0f / 60.0f;
        if (lb_arm_t_ > 0.0f && (lb_arm_t_ -= dt) <= 0.0f)
            lb_arm_ = 0;
        if (!lb_legacy_done_) // v7.66: via i file del trasporto v1 (file in /data mappato in condivisione)
        {
            lb_legacy_done_ = true;
            char loc[8] = {0};
            if (FILE *f = std::fopen(PPFS_LOCATOR, "rb"))
            {
                (void)!std::fread(loc, 1, sizeof(loc) - 1, f);
                std::fclose(f);
                if (std::strncmp(loc, "file:", 5) == 0)
                    ::unlink(PPFS_LOCATOR);
            }
            if (::unlink(PPFS_FILE) == 0)
                PPL_I("ladybird", "eliminato il vecchio %s del trasporto v1", PPFS_FILE);
        }''')
s = rep(s, '''        if (input.is_pressed(Action::jump_next) && !lb_busy_) // v7.64: prova IPC della fase 3''',
        '''        if (input.is_pressed(Action::jump_next) && !lb_busy_ && lb_confirmed(2)) // v7.64: prova IPC della fase 3''')
s = rep(s, '''        if (input.is_pressed(Action::west) && !lb_busy_)
        {
            const char *elf = "/app0/assets/payloads/ppfs_demo.elf";''', '''        if (input.is_pressed(Action::west) && !lb_busy_ && lb_confirmed(1)) // v7.66: con conferma
        {
            const char *elf = "/app0/assets/payloads/ppfs_demo.elf";''')
s = rep(s, '''    bool lb_ipc_on_ = false; // v7.64: prova IPC della fase 3''', '''    bool lb_ipc_on_ = false; // v7.64: prova IPC della fase 3
    int lb_arm_ = 0;         // v7.66: prova in attesa di conferma (1 demo, 2 IPC)
    float lb_arm_t_ = 0.0f;
    bool lb_legacy_done_ = false;''')
save('src/concepts/psplay.cpp', s)
print('patch_v766_a_safe_transport: ok')
