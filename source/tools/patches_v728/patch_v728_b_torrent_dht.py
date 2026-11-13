# v7.28: Torrent - crash all'avvio della sessione (log v7.27)
# Log v7.27: l'avvio arriva a "passo: statistiche" e muore dentro tr_sessionSet, nel thread
# eventi (1 MB di stack), con una chiamata a indirizzo 0 (page fault in esecuzione, err 0x14),
# primo argomento 18 (un descrittore), secondo 1. Sul PC lo stesso codice funziona.
# LPD, uTP e port forwarding erano gia' spenti; l'unico sottosistema di rete che parte proprio
# dentro tr_sessionSet e' il DHT (socket UDP, bootstrap, timer).
#  - la sessione parte SENZA DHT (i magnet usano i tracker del link e il PEX)
#  - il DHT si attiva subito dopo, protetto da un marcatore: se l'attivazione facesse chiudere
#    l'app, al riavvio resta spento in automatico (log: "DHT disattivato")
#  - una riga di log per ogni sotto-passo di tr_sessionSet (se il crash dipendesse da altro)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

se = load('src/vendor/transmission/libtransmission/session.c')
marks = [
 ('''    if (tr_variantDictFindBool(settings, TR_KEY_dht_enabled, &boolVal))
    {
        tr_sessionSetDHTEnabled(session, boolVal);
    }
''', 'set: DHT'),
 ('''    if (tr_variantDictFindBool(settings, TR_KEY_utp_enabled, &boolVal))
    {
        tr_sessionSetUTPEnabled(session, boolVal);
    }
''', 'set: uTP'),
 ('''    if (tr_variantDictFindBool(settings, TR_KEY_lpd_enabled, &boolVal))
    {
        tr_sessionSetLPDEnabled(session, boolVal);
    }
''', 'set: LPD'),
 ('''    if (tr_variantDictFindStr(settings, TR_KEY_download_dir, &str, NULL))
    {
        tr_sessionSetDownloadDir(session, str);
    }
''', 'set: cartella download'),
 ('''    setPeerPort(session, boolVal ? getRandomPort(session) : i);
''', 'set: porta peer aperta'),
]
for old, label in marks:
    se = rep(se, old, '    PP_TR_STEP("%s (inizio)");\n' % label + old + '    PP_TR_STEP("%s (fatto)");\n' % label)
# la macro e' definita prima di tr_sessionInitImpl: serve anche qui (sessionSetImpl viene prima)
se = rep(se, '''static void sessionSetImpl(void* vdata)
{''', '''#ifndef PP_TR_STEP
#define PP_TR_STEP(x) do { extern void pp_log_write(const char*, const char*, const char*, ...); \\
    pp_log_write("torrent", "init", "passo: %s", x); } while (0)
#endif
static void sessionSetImpl(void* vdata)
{''')
se = rep(se, '''/* v7.25 (PS Play): un passo per riga nel log, per localizzare i crash dell'avvio */
#define PP_TR_STEP(x)''', '''/* v7.25 (PS Play): un passo per riga nel log, per localizzare i crash dell'avvio */
#undef PP_TR_STEP
#define PP_TR_STEP(x)''')
save('src/vendor/transmission/libtransmission/session.c', se)

b = load('src/vendor/ppbt/pp_bt_download.c')
b = rep(b, '''    tr_variantDictAddBool(&d, TR_KEY_dht_enabled,               true);''',
        '''    tr_variantDictAddBool(&d, TR_KEY_dht_enabled,               false); /* v7.28: attivato dopo (bt4_dht_enable) */''')
b = rep(b, '''    bt4_poller_start(); /* v7.28 */''', '''    bt4_poller_start(); /* v7.28 */
    bt4_dht_enable();   /* v7.28: DHT dopo l'avvio, protetto da marcatore */''')
b = rep(b, '''static void bt4_poller_start(void);
int pp_bt_dl_init(void)
{''', '''static void bt4_poller_start(void);
/* v7.28: DHT attivato dopo l'avvio della sessione, con marcatore anti-crash */
#define BT4_DHT_MARK "/data/ps_play/torrents/dht_try.txt"
#define BT4_DHT_OFF  "/data/ps_play/torrents/dht_off.txt"
static int g_dht_pending;
static void bt4_dht_enable(void)
{
    FILE *f;
    if ((f = fopen(BT4_DHT_OFF, "rb")) != NULL) {
        fclose(f);
        bt4_log("DHT disattivato (dht_off.txt): i magnet usano tracker e PEX");
        return;
    }
    if ((f = fopen(BT4_DHT_MARK, "rb")) != NULL) {
        fclose(f);
        remove(BT4_DHT_MARK);
        if ((f = fopen(BT4_DHT_OFF, "wb")) != NULL) { fputs("auto\\n", f); fclose(f); }
        bt4_log("DHT disattivato: l'ultima attivazione aveva fatto chiudere l'app (cancella dht_off.txt per riprovare)");
        return;
    }
    if ((f = fopen(BT4_DHT_MARK, "wb")) != NULL) { fputs("1\\n", f); fclose(f); }
    bt4_log("attivo il DHT...");
    tr_sessionSetDHTEnabled(g_session, true);
    g_dht_pending = 1; /* il poller toglie il marcatore se l'app e' ancora viva dopo qualche secondo */
}
int pp_bt_dl_init(void)
{''')
b = rep(b, '''        bt4_refresh();
        pthread_mutex_lock(&g_cache_mtx);''', '''        bt4_refresh();
        if (g_dht_pending && ++g_dht_pending > 15) { /* ~6 s dopo l'attivazione: tutto bene */
            g_dht_pending = 0;
            remove(BT4_DHT_MARK);
            bt4_log("DHT attivo");
        }
        pthread_mutex_lock(&g_cache_mtx);''')
save('src/vendor/ppbt/pp_bt_download.c', b)
print('patch_v728_b_torrent_dht: ok')
