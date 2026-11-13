# v7.28: Torrent - l'interfaccia non chiama mai libtransmission
# Segnalazione: l'app si blocca ancora appena si sceglie un torrent. L'avvio e' in background
# (v7.24) e lo stack e' sistemato (v7.25/v7.27), ma a ogni frame l'interfaccia (e il WebUI)
# leggeva lo stato con tr_torrentStat, che prende il lock della sessione libtransmission: il
# thread eventi lo tiene mentre lavora (anche su operazioni bloccanti come DNS e file), e
# l'interfaccia restava in attesa.
#  - le funzioni originali diventano bt4_impl_*, chiamate SOLO dal thread "bt_poller"
#  - letture pubbliche (stato, percorsi, file, pausa) = copia aggiornata ogni 400 ms
#  - comandi pubblici (pausa, stop, selezione file) = coda eseguita dal poller, ritorno immediato
#  - nessuna funzione pubblica attende piu' lock di libtransmission
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

b = load('src/vendor/ppbt/pp_bt_download.c')
# solo il poller usa le implementazioni: lock bloccanti
b = rep(b, 'static int bt4_try(void) { return pthread_mutex_trylock(&g_mtx) == 0; }',
        'static int bt4_try(void) { pthread_mutex_lock(&g_mtx); return 1; } /* v7.28: solo il poller */')
b = rep(b, '''static int bt4_lock_brief(const char *who)
{''', '''static int bt4_lock_brief(const char *who)
{
    (void)who;
    pthread_mutex_lock(&g_mtx); /* v7.28: i comandi li esegue il poller */
    return 1;
}
static int bt4_lock_brief_unused(const char *who)
{''')
names = ['slot_status', 'slot_pause', 'slot_stop', 'slot_stream_path', 'slot_dest_dir', 'slots_active',
         'stop', 'pause', 'is_paused', 'poll', 'file_count', 'file_name', 'file_size', 'select_file', 'stream_path']
for n in names:
    # definizione -> static bt4_impl_
    pat = re.compile(r'^((?:const char \*|int |void |uint64_t ))pp_bt_dl_%s\(' % n, re.M)
    assert len(pat.findall(b)) == 1, n
    b = pat.sub(lambda m: 'static ' + m.group(1) + 'bt4_impl_%s(' % n, b)
    # chiamate interne
    b = re.sub(r'\bpp_bt_dl_%s\(' % n, 'bt4_impl_%s(' % n, b)
# lo shim legacy usa la versione pubblica (cache)
b = rep(b, '''void pp_bt_dl_poll_slot(int slot, pp_bt_dl_status *out)
{
    bt4_impl_slot_status(slot, out);
}''', '''void pp_bt_dl_poll_slot(int slot, pp_bt_dl_status *out)
{
    pp_bt_dl_slot_status(slot, out);
}''')
# il poller parte a init riuscito
b = rep(b, '''    bt4_log("INIT OK (libtransmission 3.00, port %d)", BT4_PEER_PORT);''',
        '''    bt4_log("INIT OK (libtransmission 3.00, port %d)", BT4_PEER_PORT);
    bt4_poller_start(); /* v7.28 */''')
b = rep(b, '''int pp_bt_dl_init(void)
{''', '''static void bt4_poller_start(void);
int pp_bt_dl_init(void)
{''')

b += r'''

/* ===================================================================== v7.28
 * Stato in copia + coda comandi: l'interfaccia (e il WebUI) non chiamano mai libtransmission.
 * ===================================================================== */
#define BT4_MAX_FILES 64
typedef struct {
    int valid;
    pp_bt_dl_status st[BT4_SLOTS];
    int rc[BT4_SLOTS];
    char spath[BT4_SLOTS][768];
    int spath_ok[BT4_SLOTS];
    char ddir[BT4_SLOTS][512];
    int ddir_rc[BT4_SLOTS];
    int active, paused;
    pp_bt_dl_status poll;
    int fcount;
    char fname[BT4_MAX_FILES][256];
    uint64_t fsize[BT4_MAX_FILES];
    char stream[768];
    int stream_ok;
} bt4_cache;
static bt4_cache g_cache, g_tmp;
static pthread_mutex_t g_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cache_cv = PTHREAD_COND_INITIALIZER;

enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT };
typedef struct { int op, a, b; } bt4_cmd;
static bt4_cmd g_cmds[32];
static int g_ncmd;
static int g_poller_on;

static void bt4_refresh(void)
{
    int i;
    memset(&g_tmp, 0, sizeof g_tmp);
    for (i = 0; i < BT4_SLOTS; i++) {
        const char *p;
        g_tmp.rc[i] = bt4_impl_slot_status(i, &g_tmp.st[i]);
        p = bt4_impl_slot_stream_path(i);
        if (p) { snprintf(g_tmp.spath[i], sizeof g_tmp.spath[i], "%s", p); g_tmp.spath_ok[i] = 1; }
        g_tmp.ddir_rc[i] = bt4_impl_slot_dest_dir(i, g_tmp.ddir[i], sizeof g_tmp.ddir[i]);
    }
    g_tmp.active = bt4_impl_slots_active();
    g_tmp.paused = bt4_impl_is_paused();
    bt4_impl_poll(&g_tmp.poll);
    g_tmp.fcount = bt4_impl_file_count();
    for (i = 0; i < g_tmp.fcount && i < BT4_MAX_FILES; i++) {
        bt4_impl_file_name(i, g_tmp.fname[i], sizeof g_tmp.fname[i]);
        g_tmp.fsize[i] = bt4_impl_file_size(i);
    }
    {
        const char *p = bt4_impl_stream_path();
        if (p) { snprintf(g_tmp.stream, sizeof g_tmp.stream, "%s", p); g_tmp.stream_ok = 1; }
    }
    g_tmp.valid = 1;
    pthread_mutex_lock(&g_cache_mtx);
    memcpy(&g_cache, &g_tmp, sizeof g_cache);
    pthread_mutex_unlock(&g_cache_mtx);
}

static void *bt4_poller_main(void *arg)
{
    (void)arg;
    bt4_log("poller avviato: stato torrent in copia ogni 400 ms");
    for (;;) {
        bt4_cmd cmds[32];
        int n, i;
        pthread_mutex_lock(&g_cache_mtx);
        n = g_ncmd;
        memcpy(cmds, g_cmds, sizeof(bt4_cmd) * (size_t)n);
        g_ncmd = 0;
        pthread_mutex_unlock(&g_cache_mtx);
        for (i = 0; i < n; i++) {
            switch (cmds[i].op) {
            case BT4C_PAUSE_SLOT: bt4_impl_slot_pause(cmds[i].a, cmds[i].b); break;
            case BT4C_STOP_SLOT: bt4_impl_slot_stop(cmds[i].a); break;
            case BT4C_PAUSE_ALL: bt4_impl_pause(cmds[i].a); break;
            case BT4C_STOP_ALL: bt4_impl_stop(); break;
            case BT4C_SELECT: bt4_impl_select_file(cmds[i].a); break;
            }
        }
        bt4_refresh();
        pthread_mutex_lock(&g_cache_mtx);
        if (g_ncmd == 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 400 * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&g_cache_cv, &g_cache_mtx, &ts);
        }
        pthread_mutex_unlock(&g_cache_mtx);
    }
    return NULL;
}

static void bt4_poller_start(void)
{
    pthread_t t;
    pthread_attr_t at;
    if (g_poller_on) return;
    g_poller_on = 1;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, bt4_poller_main, NULL) != 0) {
        g_poller_on = 0;
        bt4_log("poller NON avviato");
    }
    pthread_attr_destroy(&at);
}

static void bt4_push(int op, int a, int b)
{
    pthread_mutex_lock(&g_cache_mtx);
    if (g_ncmd < 32) { g_cmds[g_ncmd].op = op; g_cmds[g_ncmd].a = a; g_cmds[g_ncmd].b = b; g_ncmd++; }
    pthread_cond_signal(&g_cache_cv);
    pthread_mutex_unlock(&g_cache_mtx);
}

/* ---- API pubblica: solo copia e coda, mai lock di libtransmission ---- */
int pp_bt_dl_slot_status(int slot, pp_bt_dl_status *st)
{
    int rc;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    if (slot < 0 || slot >= BT4_SLOTS) return -1;
    pthread_mutex_lock(&g_cache_mtx);
    rc = g_cache.valid ? g_cache.rc[slot] : -1;
    if (rc == 0) *st = g_cache.st[slot];
    pthread_mutex_unlock(&g_cache_mtx);
    return rc;
}
void pp_bt_dl_slot_pause(int slot, int on)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    pthread_mutex_lock(&g_cache_mtx);
    g_cache.st[slot].paused = on ? 1 : 0; /* riscontro immediato in UI */
    pthread_mutex_unlock(&g_cache_mtx);
    bt4_push(BT4C_PAUSE_SLOT, slot, on);
}
void pp_bt_dl_slot_stop(int slot)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    pthread_mutex_lock(&g_cache_mtx);
    g_cache.rc[slot] = -1; /* sparisce subito dalla lista */
    pthread_mutex_unlock(&g_cache_mtx);
    bt4_push(BT4C_STOP_SLOT, slot, 0);
}
const char *pp_bt_dl_slot_stream_path(int slot)
{
    static __thread char out[768];
    int ok = 0;
    if (slot < 0 || slot >= BT4_SLOTS) return NULL;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && g_cache.spath_ok[slot]) { snprintf(out, sizeof out, "%s", g_cache.spath[slot]); ok = 1; }
    pthread_mutex_unlock(&g_cache_mtx);
    return ok ? out : NULL;
}
int pp_bt_dl_slot_dest_dir(int slot, char *out, size_t cap)
{
    int rc = -1;
    if (slot < 0 || slot >= BT4_SLOTS || !out || !cap) return -1;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && g_cache.ddir_rc[slot] == 0) { snprintf(out, cap, "%s", g_cache.ddir[slot]); rc = 0; }
    pthread_mutex_unlock(&g_cache_mtx);
    return rc;
}
int pp_bt_dl_slots_active(void)
{
    int n;
    pthread_mutex_lock(&g_cache_mtx);
    n = g_cache.valid ? g_cache.active : 0;
    pthread_mutex_unlock(&g_cache_mtx);
    return n;
}
void pp_bt_dl_stop(void) { bt4_push(BT4C_STOP_ALL, 0, 0); }
void pp_bt_dl_pause(int on)
{
    pthread_mutex_lock(&g_cache_mtx);
    g_cache.paused = on ? 1 : 0;
    pthread_mutex_unlock(&g_cache_mtx);
    bt4_push(BT4C_PAUSE_ALL, on, 0);
}
int pp_bt_dl_is_paused(void)
{
    int p;
    pthread_mutex_lock(&g_cache_mtx);
    p = g_cache.paused;
    pthread_mutex_unlock(&g_cache_mtx);
    return p;
}
void pp_bt_dl_poll(pp_bt_dl_status *st)
{
    if (!st) return;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid) *st = g_cache.poll; else memset(st, 0, sizeof(*st));
    pthread_mutex_unlock(&g_cache_mtx);
}
int pp_bt_dl_file_count(void)
{
    int n;
    pthread_mutex_lock(&g_cache_mtx);
    n = g_cache.valid ? g_cache.fcount : 0;
    if (n > BT4_MAX_FILES) n = BT4_MAX_FILES;
    pthread_mutex_unlock(&g_cache_mtx);
    return n;
}
void pp_bt_dl_file_name(int index, char *out, size_t cap)
{
    if (!out || !cap) return;
    out[0] = 0;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && index >= 0 && index < g_cache.fcount && index < BT4_MAX_FILES)
        snprintf(out, cap, "%s", g_cache.fname[index]);
    pthread_mutex_unlock(&g_cache_mtx);
}
uint64_t pp_bt_dl_file_size(int index)
{
    uint64_t s = 0;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && index >= 0 && index < g_cache.fcount && index < BT4_MAX_FILES)
        s = g_cache.fsize[index];
    pthread_mutex_unlock(&g_cache_mtx);
    return s;
}
int pp_bt_dl_select_file(int index)
{
    bt4_push(BT4C_SELECT, index, 0);
    return 0;
}
const char *pp_bt_dl_stream_path(void)
{
    static __thread char out[768];
    int ok = 0;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && g_cache.stream_ok) { snprintf(out, sizeof out, "%s", g_cache.stream); ok = 1; }
    pthread_mutex_unlock(&g_cache_mtx);
    return ok ? out : NULL;
}
'''
if '#include <time.h>' not in b:
    b = b.replace('#include <string.h>', '#include <string.h>\n#include <time.h>', 1)
save('src/vendor/ppbt/pp_bt_download.c', b)
print('patch_v728_a_torrent_async: ok')
