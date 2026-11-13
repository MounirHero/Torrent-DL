# v7.38: torrent - crash all'avvio di un download (sincronizzazione con libtransmission)
# Quando arrivano i metadati di un magnet (pochi secondi dopo l'avvio), il thread eventi di
# libtransmission sostituisce le informazioni del torrent con una copia di struttura NON atomica
# (tor->info = info: nome, numero di file, elenco dei file) tenendo il lock della SESSIONE.
# Il nostro poller (ogni 400 ms) leggeva elenco e dimensioni dei file (tr_torrentInfo,
# inf->files[i]) e lo stato (tr_torrentStat, che non prende lock) con il solo mutex nostro:
# a meta' copia poteva vedere il nuovo numero di file con il vecchio elenco nullo -> crash.
#  - poller: comandi e lettura dello stato sotto tr_sessionLock (pochi decimi di ms)
#  - avvio (magnet / .torrent): lock della sessione PRIMA del mutex nostro, stesso ordine del
#    poller (sessione -> g_mtx): nessun deadlock. Il lock della sessione e' ricorsivo.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

p = 'src/vendor/ppbt/pp_bt_download.c'
s = load(p)
s = rep(s, '''static tr_session     *g_session = NULL;''', '''static tr_session     *g_session = NULL;
/* v7.38: lock della sessione libtransmission (ricorsivo; dichiarato in session.h, interno) */
void tr_sessionLock(tr_session *);
void tr_sessionUnlock(tr_session *);''')
# poller: comandi + lettura sotto il lock della sessione
s = rep(s, '''        pthread_mutex_lock(&g_cache_mtx);
        n = g_ncmd;
        memcpy(cmds, g_cmds, sizeof(bt4_cmd) * (size_t)n);
        g_ncmd = 0;
        pthread_mutex_unlock(&g_cache_mtx);
        for (i = 0; i < n; i++) {''', '''        pthread_mutex_lock(&g_cache_mtx);
        n = g_ncmd;
        memcpy(cmds, g_cmds, sizeof(bt4_cmd) * (size_t)n);
        g_ncmd = 0;
        pthread_mutex_unlock(&g_cache_mtx);
        if (g_session) tr_sessionLock(g_session); /* v7.38: ordine sessione -> g_mtx */
        for (i = 0; i < n; i++) {''')
s = rep(s, '''        bt4_refresh();
        if (g_dht_pending && ++g_dht_pending > 15) {''', '''        bt4_refresh();
        if (g_session) tr_sessionUnlock(g_session);
        if (g_dht_pending && ++g_dht_pending > 15) {''')
# avvio: sessione prima di g_mtx
for fn in ('pp_bt_dl_start_magnet(const char *magnet, const char *download_dir)',
           'pp_bt_dl_start_torrent_file(const char *torrent_path, const char *download_dir)'):
    impl = fn.replace('pp_bt_dl_start_', 'bt4_start_impl_')
    s = rep(s, 'int ' + fn + '\n{', 'static int ' + impl + '\n{')
    name = fn.split('(')[0]
    args = 'magnet, download_dir' if 'magnet' in fn else 'torrent_path, download_dir'
    s += '''
/* v7.38: avvio con il lock della sessione preso PRIMA del mutex nostro (come il poller) */
int %s
{
    tr_session *sess;
    int r;
    bt4_ensure_init();
    sess = g_session;
    if (sess) tr_sessionLock(sess);
    r = %s(%s);
    if (sess) tr_sessionUnlock(sess);
    return r;
}
''' % (fn, impl.split('(')[0], args)
save(p, s)
print('patch_v738_a_torrent_lock: ok')

# flag del DHT letto/scritto da due thread: accessi atomici
s = load(p)
s = rep(s, '''    tr_sessionSetDHTEnabled(g_session, true);
    g_dht_pending = 1;''', '''    tr_sessionSetDHTEnabled(g_session, true);
    __atomic_store_n(&g_dht_pending, 1, __ATOMIC_RELEASE);''')
s = rep(s, '''        if (g_dht_pending && ++g_dht_pending > 15) { /* ~6 s dopo l'attivazione: tutto bene */
            g_dht_pending = 0;''', '''        if (__atomic_load_n(&g_dht_pending, __ATOMIC_ACQUIRE) &&
            __atomic_add_fetch(&g_dht_pending, 1, __ATOMIC_ACQ_REL) > 15) { /* ~6 s dopo: tutto bene */
            __atomic_store_n(&g_dht_pending, 0, __ATOMIC_RELEASE);''')
save(p, s)
print('flag DHT atomico: ok')

# avvio contemporaneo di due download: g_inited/g_session pubblicati con barriera
s = load(p)
s = rep(s, '''    g_inited = 1;
    pthread_mutex_unlock(&g_mtx);
    pthread_mutex_unlock(&g_init_mtx);''', '''    __atomic_store_n(&g_inited, 1, __ATOMIC_RELEASE); /* v7.38: dopo g_session */
    pthread_mutex_unlock(&g_mtx);
    pthread_mutex_unlock(&g_init_mtx);''')
s = rep(s, '''    if (!g_inited) pp_bt_dl_init();''', '''    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE)) pp_bt_dl_init();''')
assert s.count('''    bt4_ensure_init();
    sess = g_session;''') == 2
s = s.replace('''    bt4_ensure_init();
    sess = g_session;''', '''    bt4_ensure_init();
    sess = __atomic_load_n(&g_session, __ATOMIC_ACQUIRE);''')
save(p, s)
print('init pubblicato con barriera: ok')

# log: momento in cui arrivano i metadati (numero di file)
s = load(p)
s = rep(s, '''    g_tmp.fcount = bt4_impl_file_count();''', '''    g_tmp.fcount = bt4_impl_file_count();
    {
        static int last_fc = -1; /* v7.38: diagnosi - metadati arrivati */
        if (g_tmp.fcount != last_fc) {
            bt4_log("file del torrent: %d%s", g_tmp.fcount, g_tmp.fcount > 0 && last_fc <= 0 ? " (metadati pronti)" : "");
            last_fc = g_tmp.fcount;
        }
    }''')
save(p, s)
print('log metadati: ok')
