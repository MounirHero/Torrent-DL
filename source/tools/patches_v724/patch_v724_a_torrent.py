# v7.24: Torrent - l'app si bloccava appena si sceglieva un risultato.
# Dai log: ultima riga "start magnet ..." sul thread UI, poi silenzio totale (nemmeno il
# watchdog) fino al riavvio manuale. Alla prima partenza pp_bt_dl_start_magnet crea la
# sessione libtransmission (tr_sessionInit) sul thread UI tenendo g_mtx: tr_sessionInit
# contiene due attese senza limite (thread eventi + init nel thread eventi). Se il thread
# eventi non gira, l'UI aspetta per sempre e, siccome g_mtx resta preso, si bloccano a
# catena anche tick, pagina Download e WebUI (che leggono lo stato ogni frame).
#  - libevent: backend kqueue escluso (pipe di risveglio di libtransmission + kqueue e' il
#    punto fragile), metodo scelto scritto nei log
#  - attese di tr_sessionInit: una riga di log ogni 5 s (si vede dove si ferma)
#  - pp_bt_dl_init non tiene g_mtx durante tr_sessionInit (mutex d'avvio dedicato)
#  - letture di stato: trylock; se il motore e' occupato -> ultimo stato noto dello slot
#  - comandi (pausa/stop/selezione): attesa massima 200 ms poi rinuncia (loggata)
#  - bt4_log -> log dell'app (prima solo stderr: il motore era invisibile)
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# ---------------------------------------------------------------- trevent.c
t = load('src/vendor/transmission/libtransmission/trevent.c')
t = rep(t, '''    base = event_base_new();
''', '''    /* v7.24 (PS Play): niente kqueue - con la pipe di risveglio era il punto fragile */
    {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        struct event_config* cfg = event_config_new();
        base = NULL;
        if (cfg != NULL)
        {
            event_config_avoid_method(cfg, "kqueue");
            base = event_base_new_with_config(cfg);
            event_config_free(cfg);
        }
        if (base == NULL)
        {
            base = event_base_new();
        }
        pp_log_write("torrent", "libevent", "thread eventi: backend %s",
                     base != NULL ? event_base_get_method(base) : "NESSUNO");
    }
''')
t = rep(t, '''    /* wait until the libevent thread is running */
    while (session->events == NULL)
    {
        tr_wait_msec(100);
    }''', '''    /* wait until the libevent thread is running */
    {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        int waited = 0;
        while (session->events == NULL)
        {
            tr_wait_msec(100);
            if (++waited % 50 == 0) /* v7.24: ogni 5 s */
                pp_log_write("torrent", "tr_eventInit", "attendo l'avvio del thread eventi (%d s)", waited / 10);
        }
    }''')
save('src/vendor/transmission/libtransmission/trevent.c', t)

# ---------------------------------------------------------------- session.c
se = load('src/vendor/transmission/libtransmission/session.c')
se = rep(se, '''    tr_runInEventThread(session, tr_sessionInitImpl, &data);

    while (!data.done)
    {
        tr_wait_msec(50);
    }''', '''    tr_runInEventThread(session, tr_sessionInitImpl, &data);

    {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        int waited = 0;
        while (!data.done)
        {
            tr_wait_msec(50);
            if (++waited % 100 == 0) /* v7.24: ogni 5 s */
                pp_log_write("torrent", "tr_sessionInit", "attendo l'init nel thread eventi (%d s)", waited / 20);
        }
    }''')
save('src/vendor/transmission/libtransmission/session.c', se)

# ---------------------------------------------------------------- pp_bt_download.c
b = load('src/vendor/ppbt/pp_bt_download.c')
b = rep(b, '''static void bt4_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fprintf(stderr, "[psplay-bt] %s\\n", buf);
}''', '''static void bt4_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    /* v7.24: nel log dell'app (prima solo stderr: il motore torrent era invisibile) */
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("torrent", "bt", "%s", buf);
}''')

# mutex d'avvio dedicato + helper di lock
b = rep(b, '''static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;''',
        '''static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_init_mtx = PTHREAD_MUTEX_INITIALIZER; /* v7.24: solo per l'avvio */
/* v7.24: lettura di stato non bloccante (chiamata ogni frame dall'UI e dal WebUI) */
static int bt4_try(void) { return pthread_mutex_trylock(&g_mtx) == 0; }
/* v7.24: comandi utente: attesa massima ~200 ms poi rinuncia */
static int bt4_lock_brief(const char *who)
{
    int i;
    for (i = 0; i < 40; i++) {
        if (pthread_mutex_trylock(&g_mtx) == 0) return 1;
        usleep(5000);
    }
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("torrent", "bt", "%s: motore occupato, comando ignorato", who);
    return 0;
}''')

# pp_bt_dl_init: tr_sessionInit fuori da g_mtx
b = rep(b, '''int pp_bt_dl_init(void)
{
    tr_variant d;

    pthread_mutex_lock(&g_mtx);
    if (g_inited) { pthread_mutex_unlock(&g_mtx); return 0; }
''', '''int pp_bt_dl_init(void)
{
    tr_variant d;
    tr_session *sess;

    pthread_mutex_lock(&g_init_mtx); /* v7.24: g_mtx resta libero durante tr_sessionInit */
    if (g_inited) { pthread_mutex_unlock(&g_init_mtx); return 0; }
    bt4_log("INIT: avvio sessione libtransmission...");
''')
b = rep(b, '''    g_session = tr_sessionInit(BT4_CFG_DIR, false, &d);
    tr_variantFree(&d);

    if (!g_session) {
        pthread_mutex_unlock(&g_mtx);
        bt4_log("INIT FAIL tr_sessionInit");
        return -1;
    }
''', '''    sess = tr_sessionInit(BT4_CFG_DIR, false, &d);
    tr_variantFree(&d);

    if (!sess) {
        pthread_mutex_unlock(&g_init_mtx);
        bt4_log("INIT FAIL tr_sessionInit");
        return -1;
    }
    pthread_mutex_lock(&g_mtx);
    g_session = sess;
''')
b = rep(b, '''    g_inited = 1;
    pthread_mutex_unlock(&g_mtx);
    bt4_log("INIT OK (libtransmission 3.00, port %d)", BT4_PEER_PORT);''',
        '''    g_inited = 1;
    pthread_mutex_unlock(&g_mtx);
    pthread_mutex_unlock(&g_init_mtx);
    bt4_log("INIT OK (libtransmission 3.00, port %d)", BT4_PEER_PORT);''')

# stato per slot: ultimo valore noto
b = rep(b, '''int pp_bt_dl_slot_status(int slot, pp_bt_dl_status *st)
{
    int rc = 0;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    if (slot < 0 || slot >= BT4_SLOTS) return -1;

    pthread_mutex_lock(&g_mtx);
    if (!g_slots[slot].tor) rc = -1;
    else bt4_fill_status(&g_slots[slot], st);
    pthread_mutex_unlock(&g_mtx);
    return rc;
}''', '''static pp_bt_dl_status g_last_st[BT4_SLOTS]; /* v7.24: ultimo stato noto */
static int g_last_rc[BT4_SLOTS] = {-1, -1, -1};
int pp_bt_dl_slot_status(int slot, pp_bt_dl_status *st)
{
    int rc = 0;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    if (slot < 0 || slot >= BT4_SLOTS) return -1;

    if (!bt4_try()) { /* motore occupato: niente attesa sul thread UI */
        *st = g_last_st[slot];
        return g_last_rc[slot];
    }
    if (!g_slots[slot].tor) rc = -1;
    else bt4_fill_status(&g_slots[slot], st);
    g_last_st[slot] = *st;
    g_last_rc[slot] = rc;
    pthread_mutex_unlock(&g_mtx);
    return rc;
}''')

# altre letture: trylock con default
reads = [
 ('''    if (slot < 0 || slot >= BT4_SLOTS) return NULL;
    pthread_mutex_lock(&g_mtx);
    r = bt4_slot_stream(&g_slots[slot], p, sizeof(p));''',
  '''    if (slot < 0 || slot >= BT4_SLOTS) return NULL;
    if (!bt4_try()) return NULL;
    r = bt4_slot_stream(&g_slots[slot], p, sizeof(p));'''),
 ('''    if (slot < 0 || slot >= BT4_SLOTS || !out || !cap) return -1;
    pthread_mutex_lock(&g_mtx);''',
  '''    if (slot < 0 || slot >= BT4_SLOTS || !out || !cap) return -1;
    if (!bt4_try()) return -1;'''),
 ('''    int i, n = 0;
    pthread_mutex_lock(&g_mtx);
    for (i = 0; i < BT4_SLOTS; i++)
        if (g_slots[i].tor) n++;''',
  '''    int i, n = 0;
    if (!bt4_try()) {
        for (i = 0; i < BT4_SLOTS; i++) if (g_last_rc[i] == 0) n++;
        return n;
    }
    for (i = 0; i < BT4_SLOTS; i++)
        if (g_slots[i].tor) n++;'''),
 ('''    int sl, p = 0;
    pthread_mutex_lock(&g_mtx);''',
  '''    int sl, p = 0;
    if (!bt4_try()) return 0;'''),
 ('''    int sl;
    memset(st, 0, sizeof(*st));
    pthread_mutex_lock(&g_mtx);''',
  '''    int sl;
    memset(st, 0, sizeof(*st));
    if (!bt4_try()) return;'''),
 ('''    int sl, n = 0;
    pthread_mutex_lock(&g_mtx);''',
  '''    int sl, n = 0;
    if (!bt4_try()) return 0;'''),
 ('''    out[0] = 0;
    pthread_mutex_lock(&g_mtx);''',
  '''    out[0] = 0;
    if (!bt4_try()) return;'''),
 ('''    uint64_t sz = 0;
    pthread_mutex_lock(&g_mtx);''',
  '''    uint64_t sz = 0;
    if (!bt4_try()) return 0;'''),
 ('''    const char *r = NULL;
    int sl;
    pthread_mutex_lock(&g_mtx);''',
  '''    const char *r = NULL;
    int sl;
    if (!bt4_try()) return NULL;'''),
]
for o, n in reads:
    b = rep(b, o, n)

# comandi: attesa breve
b = rep(b, '''    if (slot < 0 || slot >= BT4_SLOTS) return;
    pthread_mutex_lock(&g_mtx);
    if (g_slots[slot].tor) {
        g_slots[slot].paused = on ? 1 : 0;''', '''    if (slot < 0 || slot >= BT4_SLOTS) return;
    if (!bt4_lock_brief("pausa")) return;
    if (g_slots[slot].tor) {
        g_slots[slot].paused = on ? 1 : 0;''')
b = rep(b, '''    if (slot < 0 || slot >= BT4_SLOTS) return;

    pthread_mutex_lock(&g_mtx);
    tor = g_slots[slot].tor;''', '''    if (slot < 0 || slot >= BT4_SLOTS) return;

    if (!bt4_lock_brief("stop")) return;
    tor = g_slots[slot].tor;''')
b = rep(b, '''    int sl, rc = -1;
    pthread_mutex_lock(&g_mtx);
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor) {
        if (index == -1) {''', '''    int sl, rc = -1;
    if (!bt4_lock_brief("selezione file")) return -1;
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor) {
        if (index == -1) {''')
if '#include <unistd.h>' not in b:
    b = b.replace('#include <string.h>', '#include <string.h>\n#include <unistd.h>', 1)
save('src/vendor/ppbt/pp_bt_download.c', b)

# ---------------------------------------------------------------- UI: avvio in background
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::Downloader::kDir());
        tr_note_ = sl >= 0 ? "Torrent avviato: prima i metadati, poi il download in ordine (si puo' guardare presto)"
                           : "Non avviato: 3 torrent gia' attivi o magnet non valido";
        tr_dirty_ = dl_dirty_ = true;
        feedback.play(sl >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
    }''', '''        // v7.24: avvio in un thread a parte (la prima volta crea la sessione libtransmission,
        // che sul thread UI poteva bloccare l'app per sempre)
        if (tr_starting_.load())
        {
            tr_note_ = "Avvio di un torrent gia' in corso, attendi...";
            feedback.play(audio::Cue::error, 0.7f, 0.0f, 0.7f);
            return;
        }
        tr_starting_ = true;
        tr_start_rc_ = kTrPending;
        tr_note_ = "Avvio del torrent in corso...";
        tr_dirty_ = dl_dirty_ = true;
        feedback.play(audio::Cue::open, 0.9f);
        std::thread([this, m] {
            const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::Downloader::kDir());
            tr_start_rc_ = sl;
            tr_starting_ = false;
        }).detach();
    }
    // v7.24: esito dell'avvio in background (chiamato a ogni frame)
    void tr_start_tick()
    {
        const int rc = tr_start_rc_.exchange(kTrIdle);
        if (rc == kTrIdle || rc == kTrPending)
        {
            if (rc == kTrPending)
                tr_start_rc_ = kTrPending;
            return;
        }
        tr_note_ = rc >= 0 ? "Torrent avviato: prima i metadati, poi il download in ordine (si puo' guardare presto)"
                           : "Non avviato: 3 torrent gia' attivi o magnet non valido";
        tr_dirty_ = dl_dirty_ = true;
    }''')
s = rep(s, '''            const int sl = pp_bt_dl_start_torrent_file(torrent_files_[static_cast<std::size_t>(tag - 2000)].c_str(),''',
        '''            const int sl = pp_bt_dl_start_torrent_file(torrent_files_[static_cast<std::size_t>(tag - 2000)].c_str(),''')
s = rep(s, '''        dlres_tick(feedback); // v7.22: risolutore assistito dal telefono''',
        '''        dlres_tick(feedback); // v7.22: risolutore assistito dal telefono
        tr_start_tick();      // v7.24: esito avvio torrent in background''')
s = rep(s, '''    int dlres_id_ = 0;                // v7.22: voce in sblocco dal telefono''',
        '''    static constexpr int kTrIdle = -1000, kTrPending = -1001; // v7.24
    std::atomic<int> tr_start_rc_{kTrIdle};
    std::atomic<bool> tr_starting_{false};
    int dlres_id_ = 0;                // v7.22: voce in sblocco dal telefono''')
save('src/concepts/psplay.cpp', s)
print('patch_v724_a_torrent: ok')

# avvio da file .torrent: stesso percorso in background
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            const int sl = pp_bt_dl_start_torrent_file(torrent_files_[static_cast<std::size_t>(tag - 2000)].c_str(),
                                                       psplay::Downloader::kDir());
            tr_note_ = sl >= 0 ? "Torrent avviato" : "Non avviato: 3 torrent gia' attivi o file non valido";
            tr_dirty_ = true;
            feedback.play(sl >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);''',
        '''            if (!tr_starting_.load()) // v7.24: in background come i magnet
            {
                tr_starting_ = true;
                tr_start_rc_ = kTrPending;
                tr_note_ = "Avvio del torrent in corso...";
                tr_dirty_ = true;
                feedback.play(audio::Cue::open, 0.9f);
                const std::string tf = torrent_files_[static_cast<std::size_t>(tag - 2000)];
                std::thread([this, tf] {
                    tr_start_rc_ = pp_bt_dl_start_torrent_file(tf.c_str(), psplay::Downloader::kDir());
                    tr_starting_ = false;
                }).detach();
            }''')
if '#include <thread>' not in s:
    s = rep(s, '#include <atomic>\n', '#include <atomic>\n#include <thread>\n')
save('src/concepts/psplay.cpp', s)
print('torrent file start: ok')
