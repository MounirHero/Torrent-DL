/*
 * PSPlay Torrent Engine v4 — adapter libtransmission 3.00.
 *
 * Sostituisce il motore BitTorrent artigianale (v2/v3) con un port completo
 * di libtransmission 3.00 (Transmission, licenza MIT): DHT, PEX, tracker
 * HTTP/UDP, magnet con ut_metadata (BEP 9), crittografia MSE, webseed,
 * resume di sessione, gestione file multipli.
 *
 * L'API pubblica (pp_bt_dl_*) e' IDENTICA a prima: UI, WebUI e loop non
 * cambiano. Un unico tr_session di processo ospita fino a BT2_SLOTS
 * torrent contemporanei (uno per slot).
 *
 * Streaming: ogni torrent parte in modalita' sequenziale
 * (tr_torrentSetSequentialDownload, patch PSPlay in peer-mgr.c), quindi
 * l'inizio del file video arriva per primo e il player puo' partire
 * mentre il download continua.
 */

#include "pp_bt_download.h"

#define __TRANSMISSION__ 1   /* abilita gli header interni (completion.h) */
#include "transmission.h"
#include "peer-mgr.h"  /* v8.05: riordino dei pezzi */
#include "quark.h"
#include "torrent.h"        /* tr_torrentLock + tor->completion */
#include "completion.h"     /* tr_cpGetAmountDone */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>

/* ---- configurazione motore ------------------------------------------ */
#define BT4_SLOTS        PP_BT_SLOTS          /* Torrent & DL: 5 torrents at once (was 3) */
#define BT4_PEER_PORT    51413
#define BT4_CFG_DIR      "/data/ps_play/torrents"
/* Torrent & DL: no upload cap (it was 512 KB/s): in BitTorrent the peers you send to send back, so a capped upload
 * held the download down too. More peers (was 60 per torrent, 200 in all), within what the system lets the service
 * keep open: see bt4_peer_limits(). */
#define BT4_PEER_GLOBAL  600
#define BT4_PEER_PER_TOR 200

typedef struct {
    tr_torrent *tor;         /* NULL = slot libero                        */
    int         id;          /* tr_torrentId, per dedup                   */
    char        name[256];
    char        dir[512];
    char        magnet[1500];
    int         is_magnet;
    int         has_meta;    /* metadati arrivati (magnet)                */
    int         sel_file;    /* -1 = auto (video piu' grande)             */
    int         paused;
    int         stream_ready; /* file di stream gia' creato su disco      */
    char        last_err[256];
    /* speeds measured from the bytes themselves: libtransmission's own piece-speed meter reads 0 on the console */
    long long   rate_down_b, rate_up_b;
    long long   rate_ms;
    float       rate_down_kbps, rate_up_kbps;
    int         await_pick;  /* Torrent & DL: held until the user chooses its files (paused once the files are known) */
    int         seq;         /* pieces in order (watching while it downloads), rather than the rarest first */
} bt4_slot;

static bt4_slot        g_slots[BT4_SLOTS];
/* How a new torrent starts: pieces in order (PS Play streams what it downloads: on by default), and whether it waits
 * for its files to be chosen (Torrent & DL's "Choose files first"). ptdld sets both (pp_bt_dl_set_defaults). Torrents
 * started again after a restart never wait (g_restoring). */
static int g_seq_default = 1, g_pick_default = 0, g_restoring = 0;
void pp_bt_dl_set_defaults(int seq, int pick) { g_seq_default = seq != 0; g_pick_default = pick != 0; }
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_init_mtx = PTHREAD_MUTEX_INITIALIZER; /* v7.24: solo per l'avvio */
/* v7.24: lettura di stato non bloccante (chiamata ogni frame dall'UI e dal WebUI) */
static int bt4_try(void) { pthread_mutex_lock(&g_mtx); return 1; } /* v7.28: solo il poller */
/* v7.24: comandi utente: attesa massima ~200 ms poi rinuncia */
static int bt4_lock_brief(const char *who)
{
    (void)who;
    pthread_mutex_lock(&g_mtx); /* v7.28: i comandi li esegue il poller */
    return 1;
}
static int bt4_lock_brief_unused(const char *who)
{
    int i;
    for (i = 0; i < 40; i++) {
        if (pthread_mutex_trylock(&g_mtx) == 0) return 1;
        usleep(5000);
    }
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("torrent", "bt", "%s: motore occupato, comando ignorato", who);
    return 0;
}
static tr_session     *g_session = NULL;
/* v7.38: lock della sessione libtransmission (ricorsivo; dichiarato in session.h, interno) */
void tr_sessionLock(tr_session *);
void tr_sessionUnlock(tr_session *);
static int             g_last_slot = -1;
static char            g_start_err[160] = "";   /* b47: why the last start failed (UI note) */
static int             g_inited = 0;

/* ---- log ------------------------------------------------------------- */
static void bt4_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    /* v7.24: nel log dell'app (prima solo stderr: il motore torrent era invisibile) */
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("torrent", "bt", "%s", buf);
}

#include <sys/resource.h>
/* as many peers as the files the service may keep open allow: raise its limit as far as the system lets it, keep 200
 * for everything else (downloads by link, the web panel, the disk), and share the rest out */
static void bt4_peer_limits(int *all, int *one)
{
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) != 0) return;
    if (rl.rlim_cur < rl.rlim_max) { struct rlimit up = rl; up.rlim_cur = rl.rlim_max; if (setrlimit(RLIMIT_NOFILE, &up) == 0) rl = up; }
    if (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur > 100000) return;
    {
        const int room = (int)rl.rlim_cur - 200;
        if (room < 60) { *all = 60; *one = 40; }
        else if (room < *all) { *all = room; if (*one > room) *one = room; }
        bt4_log("peers: up to %d in all, %d per torrent (open files allowed: %d)", *all, *one, (int)rl.rlim_cur);
    }
}

/* ---- piccole utility filesystem -------------------------------------- */
static void bt4_mkdir_p(const char *path)
{
    char tmp[768];
    size_t i, n;
    if (!path || !path[0]) return;
    snprintf(tmp, sizeof(tmp), "%s", path);
    n = strlen(tmp);
    while (n > 1 && tmp[n-1] == '/') tmp[--n] = 0;
    for (i = 1; i < n; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            mkdir(tmp, 0777);
            tmp[i] = '/';
        }
    }
    mkdir(tmp, 0777);
}

static int bt4_is_video(const char *name)
{
    const char *dot;
    if (!name) return 0;
    dot = strrchr(name, '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".mp4")  || !strcasecmp(dot, ".mkv") ||
           !strcasecmp(dot, ".avi")  || !strcasecmp(dot, ".m4v") ||
           !strcasecmp(dot, ".mov")  || !strcasecmp(dot, ".wmv") ||
           !strcasecmp(dot, ".mpg")  || !strcasecmp(dot, ".mpeg")||
           !strcasecmp(dot, ".ts")   || !strcasecmp(dot, ".m2ts")||
           !strcasecmp(dot, ".webm") || !strcasecmp(dot, ".vob") ||
           !strcasecmp(dot, ".flv")  || !strcasecmp(dot, ".3gp");
}

/* ---- sessione libtransmission ----------------------------------------- */
static void bt4_poller_start(void);
/* v7.28: DHT attivato dopo l'avvio della sessione, con marcatore anti-crash */
#define BT4_DHT_MARK "/data/ps_play/torrents/dht_try.txt"
#define BT4_DHT_OFF  "/data/ps_play/torrents/dht_off.txt"
static int g_dht_pending;
static void bt4_dht_enable(void)
{
    FILE *f;
    if ((f = fopen(BT4_DHT_OFF, "rb")) != NULL) {
        char how[16] = "";
        struct stat st;
        const int got = fgets(how, sizeof how, f) != NULL;
        fclose(f);
        /* b47: "auto" (written after a crash right after enabling it) is retried after 24 h; a file the user wrote stays */
        if (got && !strncmp(how, "auto", 4) && stat(BT4_DHT_OFF, &st) == 0 && time(NULL) - st.st_mtime > 24 * 3600) {
            remove(BT4_DHT_OFF);
            bt4_log("DHT: l'esclusione automatica e' scaduta (24 h), riprovo");
        } else {
            bt4_log("DHT disattivato (dht_off.txt): i magnet usano tracker e PEX");
            return;
        }
    }
    if ((f = fopen(BT4_DHT_MARK, "rb")) != NULL) {
        fclose(f);
        remove(BT4_DHT_MARK);
        if ((f = fopen(BT4_DHT_OFF, "wb")) != NULL) { fputs("auto\n", f); fclose(f); }
        bt4_log("DHT disattivato: l'ultima attivazione aveva fatto chiudere l'app (cancella dht_off.txt per riprovare)");
        return;
    }
    if ((f = fopen(BT4_DHT_MARK, "wb")) != NULL) { fputs("1\n", f); fclose(f); }
    bt4_log("attivo il DHT...");
    tr_sessionSetDHTEnabled(g_session, true);
    __atomic_store_n(&g_dht_pending, 1, __ATOMIC_RELEASE); /* il poller toglie il marcatore se l'app e' ancora viva dopo qualche secondo */
}
int pp_bt_dl_init(void)
{
    tr_variant d;
    tr_session *sess;

    pthread_mutex_lock(&g_init_mtx); /* v7.24: g_mtx resta libero durante tr_sessionInit */
    if (g_inited) { pthread_mutex_unlock(&g_init_mtx); return 0; }
    bt4_log("INIT: avvio sessione libtransmission...");

    bt4_mkdir_p(BT4_CFG_DIR);
    bt4_mkdir_p("/data/ps_play/logs");
    bt4_mkdir_p("/data/ps_play/torrents"); /* v7.67: i torrent nella loro cartella */

    tr_variantInitDict(&d, 0);
    tr_sessionGetDefaultSettings(&d);
    int peers_all = BT4_PEER_GLOBAL, peers_one = BT4_PEER_PER_TOR;
    bt4_peer_limits(&peers_all, &peers_one);

    tr_variantDictAddStr (&d, TR_KEY_download_dir,              "/data/ps_play/torrents");
    tr_variantDictAddInt (&d, TR_KEY_peer_port,                 BT4_PEER_PORT);
    tr_variantDictAddBool(&d, TR_KEY_peer_port_random_on_start, false);
    tr_variantDictAddBool(&d, TR_KEY_dht_enabled,               false); /* v7.28: attivato dopo (bt4_dht_enable) */
    tr_variantDictAddBool(&d, TR_KEY_pex_enabled,               true);
    tr_variantDictAddBool(&d, TR_KEY_lpd_enabled,               false); /* no multicast su PS5 */
    tr_variantDictAddInt (&d, TR_KEY_encryption,                TR_ENCRYPTION_PREFERRED);
    tr_variantDictAddInt (&d, TR_KEY_peer_limit_global,         peers_all);
    tr_variantDictAddInt (&d, TR_KEY_peer_limit_per_torrent,    peers_one);
    tr_variantDictAddInt (&d, TR_KEY_upload_slots_per_torrent,  24);   /* default 14: more peers unchoked, more sent back */
    tr_variantDictAddBool(&d, TR_KEY_utp_enabled,               true);  /* Torrent & DL: uTP built in (many peers prefer it) */
    tr_variantDictAddBool(&d, TR_KEY_port_forwarding_enabled,   false); /* stub */
    tr_variantDictAddBool(&d, TR_KEY_blocklist_enabled,         false);
    tr_variantDictAddBool(&d, TR_KEY_download_queue_enabled,    false); /* gestiamo noi gli slot */
    tr_variantDictAddBool(&d, TR_KEY_queue_stalled_enabled,     false);
    tr_variantDictAddBool(&d, TR_KEY_seed_queue_enabled,        false);
    tr_variantDictAddBool(&d, TR_KEY_start_added_torrents,      true);
    tr_variantDictAddBool(&d, TR_KEY_incomplete_dir_enabled,    false); /* path finale = path stream */
    tr_variantDictAddBool(&d, TR_KEY_rename_partial_files,      false); /* niente ".part" */
    tr_variantDictAddBool(&d, TR_KEY_script_torrent_done_enabled, false);
    tr_variantDictAddBool(&d, TR_KEY_speed_limit_up_enabled,    false);
    tr_variantDictAddBool(&d, TR_KEY_ratio_limit_enabled,       false);
    tr_variantDictAddInt (&d, TR_KEY_message_level,             TR_LOG_ERROR);
    tr_variantDictAddInt (&d, TR_KEY_cache_size_mb,             64); /* fewer, bigger writes to the disk (was 32) */

    sess = tr_sessionInit(BT4_CFG_DIR, false, &d);
    tr_variantFree(&d);

    if (!sess) {
        pthread_mutex_unlock(&g_init_mtx);
        bt4_log("INIT FAIL tr_sessionInit");
        return -1;
    }
    pthread_mutex_lock(&g_mtx);
    g_session = sess;

    {
        int i;
        for (i = 0; i < BT4_SLOTS; i++) {
            memset(&g_slots[i], 0, sizeof(g_slots[i]));
            g_slots[i].sel_file = -1;
        }
    }
    __atomic_store_n(&g_inited, 1, __ATOMIC_RELEASE); /* v7.38: dopo g_session */
    pthread_mutex_unlock(&g_mtx);
    pthread_mutex_unlock(&g_init_mtx);
    bt4_log("INIT OK (libtransmission 3.00, port %d)", BT4_PEER_PORT);
    bt4_poller_start(); /* v7.28 */
    bt4_dht_enable();   /* v7.28: DHT dopo l'avvio, protetto da marcatore */
    return 0;
}

static void bt4_ensure_init(void)
{
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE)) pp_bt_dl_init();
}

/* ---- selezione file / stream ------------------------------------------ */
static int bt4_pick_file(bt4_slot *s)
{
    tr_info const *inf;
    tr_file_index_t i, best = 0;
    uint64_t bl = 0;
    int have_video = 0;

    if (!s || !s->tor) return -1;
    if (s->sel_file >= 0) return s->sel_file;   /* scelta manuale */

    inf = tr_torrentInfo(s->tor);
    if (!inf || !inf->files || inf->fileCount == 0) return -1;

    /* video piu' grande; se non ci sono video, il file piu' grande */
    for (i = 0; i < inf->fileCount; i++) {
        if (bt4_is_video(inf->files[i].name) && inf->files[i].length > bl) {
            bl = inf->files[i].length; best = i; have_video = 1;
        }
    }
    if (!have_video) {
        for (i = 0, bl = 0, best = 0; i < inf->fileCount; i++) {
            if (inf->files[i].length > bl) { bl = inf->files[i].length; best = i; }
        }
    }
    return (int)best;
}

static const char *bt4_slot_stream(bt4_slot *s, char *out, size_t cap)
{
    tr_info const *inf;
    int f;
    if (!s || !s->tor || !out || !cap) return NULL;
    if (s->is_magnet && !s->has_meta) return NULL;
    inf = tr_torrentInfo(s->tor);
    if (!inf || !inf->files) return NULL;
    f = bt4_pick_file(s);
    if (f < 0 || (tr_file_index_t)f >= inf->fileCount) return NULL;
    snprintf(out, cap, "%s/%s", tr_torrentGetDownloadDir(s->tor),
             inf->files[f].name);
    return out;
}

/* ---- start (magnet / .torrent) ---------------------------------------- */
static int bt4_slot_free(void)
{
    int i;
    for (i = 0; i < BT4_SLOTS; i++)
        if (!g_slots[i].tor) return i;
    /* b47: every slot taken. A torrent that has finished (seeding) gives its slot - before, three finished torrents
       blocked every new start ("non parte"); then a paused one. Its data stay on disk. */
    for (int pass = 0; pass < 2; pass++)
        for (i = 0; i < BT4_SLOTS; i++) {
            tr_stat const *st = g_slots[i].tor ? tr_torrentStat(g_slots[i].tor) : NULL;
            if (!st) continue;
            if ((pass == 0 && st->percentDone >= 1.0f) || (pass == 1 && g_slots[i].paused)) {
                bt4_log("slot %d freed for a new torrent (%s: %s)", i, pass == 0 ? "finished" : "paused", g_slots[i].name);
                tr_torrent *old = g_slots[i].tor;
                memset(&g_slots[i], 0, sizeof(g_slots[i]));
                g_slots[i].sel_file = -1;
                if (g_last_slot == i) g_last_slot = -1;
                tr_torrentRemove(old, false, NULL);
                return i;
            }
        }
    return -1;
}

static int bt4_slot_of_id(int id)
{
    int i;
    for (i = 0; i < BT4_SLOTS; i++)
        if (g_slots[i].tor && g_slots[i].id == id) return i;
    return -1;
}

static int bt4_start_common(tr_ctor *ctor, const char *download_dir,
                            const char *src_desc, int is_magnet,
                            const char *magnet_keep)
{
    int err = 0, dup_id = -1, sl;
    tr_torrent *tor;

    tr_ctorSetDownloadDir(ctor, TR_FORCE, download_dir);
    tr_ctorSetPaused(ctor, TR_FORCE, false);
    tor = tr_torrentNew(ctor, &err, &dup_id);

    if (!tor) {
        if (dup_id >= 0 && (sl = bt4_slot_of_id(dup_id)) >= 0) {
            /* gia' presente in uno slot: riavvialo e riusa lo slot */
            bt4_slot *s = &g_slots[sl];
            s->paused = 0;
            tr_torrentSetSequentialDownload(s->tor, s->seq != 0);
            tr_torrentStart(s->tor);
            g_last_slot = sl;
            bt4_log("START dup -> slot %d ripreso", sl);
            return sl;
        }
        if (dup_id >= 0) {   /* b47: in the session but in no slot: adopt it */
            tr_torrent *old = tr_torrentFindFromId(g_session, dup_id);
            if (old && (sl = bt4_slot_free()) >= 0) {
                bt4_slot *s = &g_slots[sl];
                memset(s, 0, sizeof(*s));
                s->tor = old; s->id = dup_id; s->is_magnet = is_magnet; s->sel_file = -1;
                s->has_meta = tr_torrentHasMetadata(old) ? 1 : 0;
                snprintf(s->dir, sizeof(s->dir), "%s", download_dir);
                snprintf(s->name, sizeof(s->name), "%s", tr_torrentName(old));
                if (magnet_keep) snprintf(s->magnet, sizeof(s->magnet), "%s", magnet_keep);
                s->seq = g_seq_default;
                tr_torrentSetSequentialDownload(old, s->seq != 0);
                tr_torrentStart(old);
                g_last_slot = sl;
                bt4_log("START dup (not in a slot) -> adopted in slot %d", sl);
                return sl;
            }
        }
        snprintf(g_start_err, sizeof g_start_err, dup_id >= 0 ? "already in the session, no free slot" : "the torrent could not be read (err %d)", err);
        bt4_log("START FAIL tr_torrentNew err=%d", err);
        return -1;
    }

    sl = bt4_slot_free();
    if (sl < 0) {
        tr_torrentRemove(tor, false, NULL);
        snprintf(g_start_err, sizeof g_start_err, "3 torrents are downloading: stop or pause one");
        bt4_log("START FAIL all slots busy");
        return -1;
    }

    {
        bt4_slot *s = &g_slots[sl];
        memset(s, 0, sizeof(*s));
        s->tor      = tor;
        s->id       = tr_torrentId(tor);
        s->is_magnet = is_magnet;
        s->sel_file = -1;
        s->has_meta = is_magnet ? 0 : 1;
        snprintf(s->dir, sizeof(s->dir), "%s", download_dir);
        snprintf(s->name, sizeof(s->name), "%s", tr_torrentName(tor));
        if (magnet_keep)
            snprintf(s->magnet, sizeof(s->magnet), "%s", magnet_keep);
        else
            snprintf(s->magnet, sizeof(s->magnet), "torrent:%s",
                     src_desc ? src_desc : "");
    }

    /* streaming: pezzi in ordine dall'inizio (Torrent & DL: the rarest first unless asked, see g_seq_default) */
    g_slots[sl].seq = g_seq_default;
    tr_torrentSetSequentialDownload(tor, g_slots[sl].seq != 0);
    g_slots[sl].await_pick = g_pick_default && !g_restoring;
    if (g_slots[sl].await_pick && g_slots[sl].has_meta) {
        /* a .torrent: its files are known already, so it waits for them to be chosen before anything comes down */
        tr_torrentStop(tor);
        g_slots[sl].paused = 1;
    }
    else tr_torrentStart(tor);
    g_last_slot = sl;
    bt4_log("START OK slot=%d name=%s", sl, g_slots[sl].name);
    return sl;
}

/* b47: a magnet as it is often copied from a page: "&amp;" for "&"; few or no trackers (with DHT off or slow, such a link
   never found a peer and "did not start"): well-known open trackers are added */
static void bt4_fix_magnet(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 1 < cap; ) {
        if (!strncmp(p, "&amp;", 5)) { out[o++] = '&'; p += 5; }
        else out[o++] = *p++;
    }
    out[o] = 0;
    int ntr = 0;
    for (const char *p = out; (p = strstr(p, "tr=")) != NULL; p += 3) ntr++;
    if (ntr >= 3) return;
    static const char *extra[] = {
        "udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce", "udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce",
        "udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce", "udp%3A%2F%2Fexodus.desync.com%3A6969%2Fannounce",
        "udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce", "https%3A%2F%2Ftracker.gbitt.info%3A443%2Fannounce", NULL};
    for (int i = 0; extra[i]; i++) {
        const size_t n = strlen(extra[i]);
        if (o + n + 5 >= cap) break;
        o += (size_t)snprintf(out + o, cap - o, "&tr=%s", extra[i]);
    }
}
static int bt4_start_impl_magnet(const char *magnet_in, const char *download_dir)
{
    tr_ctor *ctor;
    int sl;
    static char fixed[8192];
    g_start_err[0] = 0;
    if (!magnet_in) return -1;
    bt4_fix_magnet(magnet_in, fixed, sizeof fixed);
    const char *magnet = fixed;

    bt4_log("START_MAGNET %.60s", magnet ? magnet : "(null)");
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("torrent", __func__, "start magnet %.80s -> %s",
                   magnet ? magnet : "(null)", download_dir ? download_dir : "?"); }

    if (!magnet || !download_dir) return -1;
    if (strncmp(magnet, "magnet:?", 8) != 0) { snprintf(g_start_err, sizeof g_start_err, "not a magnet link"); return -1; }
    if (!strstr(magnet, "xt=urn:btih:") && !strstr(magnet, "xt=urn:btmh:")) { snprintf(g_start_err, sizeof g_start_err, "the magnet has no info-hash"); return -1; }
    bt4_mkdir_p(download_dir);   /* b47: a missing folder (a USB drive renamed / reformatted) stopped the start */

    bt4_ensure_init();
    pthread_mutex_lock(&g_mtx);
    if (!g_session) { pthread_mutex_unlock(&g_mtx); snprintf(g_start_err, sizeof g_start_err, "the torrent engine did not start"); return -1; }

    ctor = tr_ctorNew(g_session);
    if (!ctor) { pthread_mutex_unlock(&g_mtx); return -1; }
    if (tr_ctorSetMetainfoFromMagnetLink(ctor, magnet) != 0) {
        tr_ctorFree(ctor);
        pthread_mutex_unlock(&g_mtx);
        snprintf(g_start_err, sizeof g_start_err, "the magnet link could not be read");
        bt4_log("START_MAGNET FAIL parse");
        return -1;
    }

    sl = bt4_start_common(ctor, download_dir, magnet, 1, magnet);
    tr_ctorFree(ctor);
    pthread_mutex_unlock(&g_mtx);

    if (sl >= 0) pp_bt_dl_save_session(magnet, g_slots[sl].name);
    return sl;
}

static int bt4_start_impl_torrent_file(const char *torrent_path, const char *download_dir)
{
    tr_ctor *ctor;
    int sl;

    bt4_log("START_TORRENT %s", torrent_path ? torrent_path : "(null)");
    g_start_err[0] = 0;
    if (!torrent_path || !download_dir) return -1;
    bt4_mkdir_p(download_dir);   /* b47 */

    bt4_ensure_init();
    pthread_mutex_lock(&g_mtx);
    if (!g_session) { pthread_mutex_unlock(&g_mtx); return -1; }

    ctor = tr_ctorNew(g_session);
    if (!ctor) { pthread_mutex_unlock(&g_mtx); return -1; }
    if (tr_ctorSetMetainfoFromFile(ctor, torrent_path) != 0) {
        tr_ctorFree(ctor);
        pthread_mutex_unlock(&g_mtx);
        snprintf(g_start_err, sizeof g_start_err, "the .torrent file could not be read");
        bt4_log("START_TORRENT FAIL parse");
        return -1;
    }

    sl = bt4_start_common(ctor, download_dir, torrent_path, 0, NULL);
    tr_ctorFree(ctor);
    pthread_mutex_unlock(&g_mtx);

    /* come il motore v2/v3: la sessione ripristinabile si salva solo per i magnet */
    return sl;
}

/* ---- status ------------------------------------------------------------ */
/* Download and upload speed from what arrived and left since the last look (the poller looks every 400 ms; a figure
 * every second at least, half of it carried over so it does not jump). On the console libtransmission's own
 * piece-speed meter stays at 0 while the pieces come in at megabytes a second, so the app showed no speed at all. */
static void bt4_measure_rates(bt4_slot *s, tr_stat const *tr)
{
    struct timespec ts;
    long long now, down = (long long)(tr->haveValid + tr->haveUnchecked), up = (long long)tr->uploadedEver;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    if (s->paused || tr->activity == TR_STATUS_STOPPED) { s->rate_down_kbps = s->rate_up_kbps = 0.0f; }
    if (s->rate_ms == 0 || down < s->rate_down_b || up < s->rate_up_b) { s->rate_ms = now; s->rate_down_b = down; s->rate_up_b = up; return; }
    if (now - s->rate_ms < 1000) return;
    {
        const float dt = (float)(now - s->rate_ms) / 1000.0f;
        const float d = (float)(down - s->rate_down_b) / 1024.0f / dt, u = (float)(up - s->rate_up_b) / 1024.0f / dt;
        s->rate_down_kbps = s->rate_down_kbps > 0.0f ? 0.5f * s->rate_down_kbps + 0.5f * d : d;
        s->rate_up_kbps = s->rate_up_kbps > 0.0f ? 0.5f * s->rate_up_kbps + 0.5f * u : u;
        if (s->rate_down_kbps < 0.5f) s->rate_down_kbps = 0.0f;
        if (s->rate_up_kbps < 0.5f) s->rate_up_kbps = 0.0f;
    }
    s->rate_ms = now; s->rate_down_b = down; s->rate_up_b = up;
}
static void bt4_fill_status(bt4_slot *s, pp_bt_dl_status *st)
{
    tr_stat const *tr;
    char sp[768];

    memset(st, 0, sizeof(*st));
    if (!s || !s->tor) return;

    tr = tr_torrentStat(s->tor);
    if (!tr) return;

    /* nome: aggiorna quando arrivano i metadati (magnet) */
    if (s->is_magnet && !s->has_meta && tr->metadataPercentComplete >= 1.0f) {
        s->has_meta = 1;
        snprintf(s->name, sizeof(s->name), "%s", tr_torrentName(s->tor));
        if (s->await_pick && !s->paused) {
            /* a magnet that waits for its files to be chosen: it runs only until it knows them */
            tr_torrentStop(s->tor);
            s->paused = 1;
            bt4_log("files known, waiting for them to be chosen: %s", s->name);
        }
    }

    snprintf(st->name, sizeof(st->name), "%s", s->name);
    st->progress     = (int)(tr->percentDone * 100.0f);
    st->peers_connected = tr->peersConnected;
    bt4_measure_rates(s, tr);
    st->down_speed_kbps = tr->pieceDownloadSpeed_KBps;   /* KB/s (come prima) */
    if (!(st->down_speed_kbps >= 0.0f && st->down_speed_kbps < 1e7f)) st->down_speed_kbps = 0.0f; /* v9.65: nan / inf */
    if (st->down_speed_kbps <= 0.0f) st->down_speed_kbps = s->rate_down_kbps; /* the meter reads 0 on the console */
    st->paused       = s->paused;
    st->await_pick   = s->await_pick;
    st->seq          = s->seq;

    /* pezzi (stima per UI) */
    {
        tr_info const *inf = tr_torrentInfo(s->tor);
        if (inf && inf->pieceCount) {
            st->pieces_total = (int)inf->pieceCount;
            st->pieces_done  = (int)(tr->percentDone * inf->pieceCount);
        }
    }

    /* ready_percent: pezzi contigui dall'inizio (streaming) */
    st->ready_percent = 0;
    if (tr->percentDone >= 1.0f) {
        st->ready_percent = 100;
    } else if (s->has_meta) {
        tr_info const *inf = tr_torrentInfo(s->tor);
        if (inf && inf->pieceCount > 0) {
            tr_piece_index_t i, n = inf->pieceCount;
            float *tab = tr_new(float, n);
            if (tab) {
                tr_torrentLock(s->tor);
                tr_cpGetAmountDone(&s->tor->completion, tab, (int)n);
                tr_torrentUnlock(s->tor);
                for (i = 0; i < n && tab[i] >= 1.0f; i++) { }
                st->ready_percent = (int)((uint64_t)i * 100 / n);
                tr_free(tab);
            }
        }
    }

    /* stato */
    switch (tr->activity) {
    case TR_STATUS_CHECK_WAIT:
    case TR_STATUS_CHECK:
    case TR_STATUS_DOWNLOAD_WAIT:
    case TR_STATUS_DOWNLOAD:
    case TR_STATUS_SEED_WAIT:
    case TR_STATUS_SEED:
        st->status = (tr->activity == TR_STATUS_SEED ||
                      tr->percentDone >= 1.0f) ? 4 : 1;
        break;
    case TR_STATUS_STOPPED:
        st->status = (tr->percentDone >= 1.0f) ? 4 : 1;   /* in pausa */
        break;
    default:
        st->status = 1;
        break;
    }

    if (tr->error == TR_STAT_LOCAL_ERROR) {
        st->status = 5;
        snprintf(st->error_msg, sizeof(st->error_msg), "%s", tr->errorString);
        snprintf(s->last_err, sizeof(s->last_err), "%s", tr->errorString);
    }

    /* stream path */
    if (bt4_slot_stream(s, sp, sizeof(sp)))
        snprintf(st->stream_path, sizeof(st->stream_path), "%s", sp);

    /* riga diagnostica live */
    if (!s->has_meta && s->is_magnet) {
        snprintf(st->last_log, sizeof(st->last_log),
                 "metadati %d%% · %d peer",
                 (int)(tr->metadataPercentComplete * 100.0f),
                 tr->peersConnected);
    } else {
        snprintf(st->last_log, sizeof(st->last_log),
                 "%d%% · %d peer · %.0f KB/s · pronto %d%%",
                 st->progress, tr->peersConnected,
                 tr->pieceDownloadSpeed_KBps, st->ready_percent);
    }
}

/* Torrent & DL's detail panel: sizes, upload, ratio, the piece map, the fastest peers, the files (g_mtx held) */
static int bt4_is_pad(const char *name)
{   /* the padding files of hybrid v1/v2 torrents: ".pad/<n>", at the top or inside the torrent's folder */
    return name && (!strncmp(name, ".pad/", 5) || strstr(name, "/.pad/") != NULL);
}
static void bt4_fill_detail(bt4_slot *s, pp_bt_dl_detail *d)
{
    tr_stat const *tr;
    tr_info const *inf;
    memset(d, 0, sizeof(*d));
    d->ratio_x100 = -1; d->eta_s = -1;
    if (!s || !s->tor) return;
    tr = tr_torrentStat(s->tor);
    if (!tr) return;
    inf = tr_torrentInfo(s->tor);
    d->size = (long long)tr->sizeWhenDone;
    d->have = (long long)(tr->haveValid + tr->haveUnchecked);
    d->up_kbps = tr->pieceUploadSpeed_KBps;
    if (!(d->up_kbps >= 0.0f && d->up_kbps < 1e7f)) d->up_kbps = 0.0f;
    if (d->up_kbps <= 0.0f) d->up_kbps = s->rate_up_kbps; /* measured: see bt4_measure_rates */
    d->ratio_x100 = tr->ratio >= 0.0f && tr->ratio < 1e5f ? (int)(tr->ratio * 100.0f) : -1;
    d->eta_s = tr->eta >= 0 ? tr->eta : -1;
    d->peers_conn = tr->peersConnected;
    d->peers_send = tr->peersSendingToUs;
    d->elapsed_s = tr->secondsDownloading > 0 ? tr->secondsDownloading : 0;
    d->has_meta = inf && inf->pieceCount > 0 && tr->metadataPercentComplete >= 1.0f;
    if (d->has_meta) {
        int cells = inf->pieceCount < PP_BT_MAP_CELLS ? (int)inf->pieceCount : PP_BT_MAP_CELLS, i;
        float tab[PP_BT_MAP_CELLS];
        tr_file_index_t nf = 0, k;
        tr_file_stat *fs;
        d->pieces = (int)inf->pieceCount;
        d->piece_kb = (int)(inf->pieceSize / 1024);
        tr_torrentAmountFinished(s->tor, tab, cells);
        for (i = 0; i < cells; i++) d->map[i] = tab[i] >= 1.0f ? '2' : tab[i] > 0.0f ? '1' : '0';
        d->map[cells] = 0;
        fs = tr_torrentFiles(s->tor, &nf);
        for (k = 0; fs && k < nf && k < inf->fileCount; k++) {
            const char *name = inf->files[k].name;
            size_t rl = strlen(inf->name);
            if (bt4_is_pad(name)) continue;
            d->files_total++;
            if (d->nfiles >= PP_BT_DET_FILES) continue;
            if (inf->fileCount > 1 && !strncmp(name, inf->name, rl) && name[rl] == '/') name += rl + 1; /* inside the torrent's own folder */
            snprintf(d->file[d->nfiles].name, sizeof d->file[d->nfiles].name, "%s", name);
            d->file[d->nfiles].size = (long long)inf->files[k].length;
            d->file[d->nfiles].pct = (int)(fs[k].progress * 100.0f);
            d->file[d->nfiles].wanted = !inf->files[k].dnd;
            d->nfiles++;
        }
        if (fs) tr_torrentFilesFree(fs, nf);
    }
    {   /* the fastest peers, fastest first */
        int np = 0, i, j;
        tr_peer_stat *ps = tr_torrentPeers(s->tor, &np);
        for (i = 0; ps && i < np; i++) {
            /* a peer's speed: libtransmission's meter (it reads 0 on the console, see bt4_measure_rates), else the
             * blocks of 16 KiB it sent in the last minute (counted by the second, which works) */
            float r = (float)ps[i].rateToClient_KBps;
            if (!(r > 0.0f)) r = (float)ps[i].blocksToClient * 16.0f / 60.0f;
            for (j = d->npeers; j > 0 && d->peer[j - 1].kbps < r; j--)
                if (j < PP_BT_DET_PEERS) d->peer[j] = d->peer[j - 1];
            if (j >= PP_BT_DET_PEERS) continue;
            snprintf(d->peer[j].addr, sizeof d->peer[j].addr, "%s", ps[i].addr);
            snprintf(d->peer[j].client, sizeof d->peer[j].client, "%s", ps[i].client[0] ? ps[i].client : "?");
            d->peer[j].kbps = r >= 0.0f && r < 1e7f ? r : 0.0f;
            d->peer[j].pct = (int)(ps[i].progress * 100.0f);
            if (d->npeers < PP_BT_DET_PEERS) d->npeers++;
        }
        if (ps) tr_torrentPeersFree(ps, np);
    }
}

static pp_bt_dl_status g_last_st[BT4_SLOTS]; /* v7.24: ultimo stato noto */
static int g_last_rc[BT4_SLOTS] = {-1, -1, -1};
static int bt4_impl_slot_status(int slot, pp_bt_dl_status *st)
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
}

static int bt4_impl_slot_detail(int slot, pp_bt_dl_detail *d)
{
    int rc = 0;
    if (!d || slot < 0 || slot >= BT4_SLOTS) return -1;
    bt4_try();
    if (!g_slots[slot].tor) { memset(d, 0, sizeof(*d)); rc = -1; }
    else bt4_fill_detail(&g_slots[slot], d);
    pthread_mutex_unlock(&g_mtx);
    return rc;
}

/* ---- pause / stop ------------------------------------------------------- */
static void bt4_impl_slot_pause(int slot, int on)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    if (!bt4_lock_brief("pausa")) return;
    if (g_slots[slot].tor) {
        g_slots[slot].paused = on ? 1 : 0;
        if (!on) g_slots[slot].await_pick = 0; /* started: the choice of files is made */
        if (on) tr_torrentStop(g_slots[slot].tor);
        else    tr_torrentStart(g_slots[slot].tor);
    }
    pthread_mutex_unlock(&g_mtx);
    bt4_log("PAUSE slot=%d on=%d", slot, on ? 1 : 0);
}

static void bt4_impl_slot_stop(int slot)
{
    tr_torrent *tor = NULL;
    if (slot < 0 || slot >= BT4_SLOTS) return;

    if (!bt4_lock_brief("stop")) return;
    tor = g_slots[slot].tor;
    if (tor) {
        int was_last = (g_last_slot == slot);
        memset(&g_slots[slot], 0, sizeof(g_slots[slot]));
        g_slots[slot].sel_file = -1;
        tr_torrentRemove(tor, false, NULL);   /* conserva i dati su disco */
        if (was_last) g_last_slot = -1;
    }
    pthread_mutex_unlock(&g_mtx);
    bt4_log("STOP slot=%d", slot);
}

static const char *bt4_impl_slot_stream_path(int slot)
{
    static char p[768];
    const char *r = NULL;
    if (slot < 0 || slot >= BT4_SLOTS) return NULL;
    if (!bt4_try()) return NULL;
    r = bt4_slot_stream(&g_slots[slot], p, sizeof(p));
    pthread_mutex_unlock(&g_mtx);
    return r;
}

static int bt4_impl_slot_dest_dir(int slot, char *out, size_t cap)
{
    int rc = -1;
    if (slot < 0 || slot >= BT4_SLOTS || !out || !cap) return -1;
    if (!bt4_try()) return -1;
    if (g_slots[slot].tor) {
        snprintf(out, cap, "%s", g_slots[slot].dir);
        rc = 0;
    }
    pthread_mutex_unlock(&g_mtx);
    return rc;
}

static int bt4_impl_slots_active(void)
{
    int i, n = 0;
    if (!bt4_try()) {
        for (i = 0; i < BT4_SLOTS; i++) if (g_last_rc[i] == 0) n++;
        return n;
    }
    for (i = 0; i < BT4_SLOTS; i++)
        if (g_slots[i].tor) n++;
    pthread_mutex_unlock(&g_mtx);
    return n;
}

/* ---- wrapper slot-less = "ultimo slot attivo" (compatibilita') -------- */
static int bt4_slot_newest(void)
{
    int i;
    if (g_last_slot >= 0 && g_last_slot < BT4_SLOTS &&
        g_slots[g_last_slot].tor)
        return g_last_slot;
    for (i = BT4_SLOTS - 1; i >= 0; i--)
        if (g_slots[i].tor) return i;
    return -1;
}

static void bt4_impl_stop(void)
{
    int sl;
    pthread_mutex_lock(&g_mtx);
    sl = bt4_slot_newest();
    pthread_mutex_unlock(&g_mtx);
    bt4_log("STOP (slot %d)", sl);
    if (sl < 0) return;
    bt4_impl_slot_stop(sl);
    pp_bt_dl_clear_saved_session();
}

static void bt4_impl_pause(int on)
{
    int sl;
    pthread_mutex_lock(&g_mtx);
    sl = bt4_slot_newest();
    pthread_mutex_unlock(&g_mtx);
    if (sl >= 0) bt4_impl_slot_pause(sl, on);
    bt4_log("PAUSE %d (slot %d)", on ? 1 : 0, sl);
}

static int bt4_impl_is_paused(void)
{
    int sl, p = 0;
    if (!bt4_try()) return 0;
    sl = bt4_slot_newest();
    if (sl >= 0) p = g_slots[sl].paused;
    pthread_mutex_unlock(&g_mtx);
    return p;
}

static void bt4_impl_poll(pp_bt_dl_status *st)
{
    int sl;
    memset(st, 0, sizeof(*st));
    if (!bt4_try()) return;
    sl = bt4_slot_newest();
    if (sl >= 0) bt4_fill_status(&g_slots[sl], st);
    pthread_mutex_unlock(&g_mtx);
}

static int bt4_impl_file_count(void)
{
    int sl, n = 0;
    if (!bt4_try()) return 0;
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor && g_slots[sl].has_meta) {
        tr_info const *inf = tr_torrentInfo(g_slots[sl].tor);
        if (inf) n = (int)inf->fileCount;
    }
    pthread_mutex_unlock(&g_mtx);
    return n;
}

static void bt4_impl_file_name(int index, char *out, size_t cap)
{
    int sl;
    if (!out || !cap) return;
    out[0] = 0;
    if (!bt4_try()) return;
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor && g_slots[sl].has_meta) {
        tr_info const *inf = tr_torrentInfo(g_slots[sl].tor);
        if (inf && index >= 0 && (tr_file_index_t)index < inf->fileCount)
            snprintf(out, cap, "%s", inf->files[index].name);
    }
    pthread_mutex_unlock(&g_mtx);
}

static uint64_t bt4_impl_file_size(int index)
{
    int sl;
    uint64_t sz = 0;
    if (!bt4_try()) return 0;
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor && g_slots[sl].has_meta) {
        tr_info const *inf = tr_torrentInfo(g_slots[sl].tor);
        if (inf && index >= 0 && (tr_file_index_t)index < inf->fileCount)
            sz = inf->files[index].length;
    }
    pthread_mutex_unlock(&g_mtx);
    return sz;
}

static int bt4_impl_select_file(int index)
{
    int sl, rc = -1;
    if (!bt4_lock_brief("selezione file")) return -1;
    sl = bt4_slot_newest();
    if (sl >= 0 && g_slots[sl].tor) {
        if (index == -1) {
            g_slots[sl].sel_file = -1;      /* auto */
            g_slots[sl].stream_ready = 0;
            rc = 0;
        } else {
            tr_info const *inf = tr_torrentInfo(g_slots[sl].tor);
            if (inf && index >= 0 && (tr_file_index_t)index < inf->fileCount) {
                g_slots[sl].sel_file = index;
                g_slots[sl].stream_ready = 0;
                rc = 0;
            }
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return rc;
}

static const char *bt4_impl_stream_path(void)
{
    static char p[768];
    const char *r = NULL;
    int sl;
    if (!bt4_try()) return NULL;
    sl = bt4_slot_newest();
    if (sl >= 0) r = bt4_slot_stream(&g_slots[sl], p, sizeof(p));
    pthread_mutex_unlock(&g_mtx);
    return r;
}

/* ---- sessione persistente (INVARIATA rispetto al motore v2/v3) -------- */
void pp_bt_dl_save_session(const char *magnet, const char *name)
{
    FILE *f = fopen("/data/ps_play/logs/torrent.session", "w");
    if (!f) f = fopen("/mnt/usb0/ps_play/logs/torrent.session", "w");
    if (!f) return;
    fprintf(f, "%s\n%s\n", magnet ? magnet : "", name ? name : "");
    fclose(f);
}

int pp_bt_dl_saved_session(char *magnet, size_t magnet_cap,
                           char *name, size_t name_cap)
{
    FILE *f = fopen("/data/ps_play/logs/torrent.session", "r");
    if (!f) f = fopen("/mnt/usb0/ps_play/logs/torrent.session", "r");
    if (!f) return -1;
    if (!fgets(magnet, magnet_cap, f)) { fclose(f); return -1; }
    magnet[strcspn(magnet, "\r\n")] = 0;
    if (!fgets(name, name_cap, f)) name[0] = 0;
    name[strcspn(name, "\r\n")] = 0;
    fclose(f);
    return 0;
}

void pp_bt_dl_clear_saved_session(void)
{
    remove("/data/ps_play/logs/torrent.session");
    remove("/mnt/usb0/ps_play/logs/torrent.session");
}

/* ---- shim API slot legacy per la UI ------------------------------------ */
int pp_bt_dl_max_slots(void) { return BT4_SLOTS; }
int pp_bt_dl_last_slot(void) { return g_last_slot; }
void pp_bt_dl_poll_slot(int slot, pp_bt_dl_status *out)
{
    pp_bt_dl_slot_status(slot, out);
}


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
    pp_bt_dl_detail det[BT4_SLOTS]; /* Torrent & DL: the detail panel */
    int det_rc[BT4_SLOTS];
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

enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT, BT4C_STREAM_POS,
       BT4C_SEED_PAUSE, BT4C_FILE, BT4C_SEQ };
static void bt4_impl_file(int slot, int idx, int mode);
static void bt4_impl_seq(int slot, int on);
static void bt4_impl_stream_pos(int slot, int mb);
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
        g_tmp.det_rc[i] = bt4_impl_slot_detail(i, &g_tmp.det[i]);
    }
    g_tmp.active = bt4_impl_slots_active();
    g_tmp.paused = bt4_impl_is_paused();
    bt4_impl_poll(&g_tmp.poll);
    g_tmp.fcount = bt4_impl_file_count();
    {
        static int last_fc = -1; /* v7.38: diagnosi - metadati arrivati */
        if (g_tmp.fcount != last_fc) {
            bt4_log("file del torrent: %d%s", g_tmp.fcount, g_tmp.fcount > 0 && last_fc <= 0 ? " (metadati pronti)" : "");
            last_fc = g_tmp.fcount;
        }
    }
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

#include "../../ppcore/pp_prio.h"
/* ---- Torrent & DL: the torrents come back by themselves ---------------------------------------------------------
 * The service used to forget its torrents when it stopped (the console switched off, the service restarted or replaced
 * by a new build of the app): the data and libtransmission's progress (resume/<hash>.resume) stayed on disk, but
 * nothing started them again. Now the poller writes down the unfinished ones (info hash, paused, folder, the magnet
 * if there is one) whenever that changes, and pp_bt_dl_restore() starts them again when the service starts: from
 * libtransmission's own copy of the .torrent (torrents/<hash>.torrent), or from the magnet; libtransmission picks up
 * the progress from its resume file. Finished ones are not written down: their files stay where they are. */
#define BT4_LIST_FILE BT4_CFG_DIR "/ptdl-torrents.list"
static volatile int g_persist_on;   /* 0 until the restore has run: an empty list must not replace the saved one */
static char g_persist_sig[8192];
static int g_persist_tick;

static void bt4_persist_tick(void)   /* the poller, with the session lock */
{
    static char buf[8192];
    size_t o = 0;
    int i;
    if (!__atomic_load_n(&g_persist_on, __ATOMIC_ACQUIRE)) return;
    if (++g_persist_tick % 8) return;   /* every ~3 s */
    buf[0] = 0;
    bt4_try();
    for (i = 0; i < BT4_SLOTS; i++) {
        bt4_slot *s = &g_slots[i];
        tr_info const *inf;
        tr_stat const *st;
        int n;
        if (!s->tor) continue;
        inf = tr_torrentInfo(s->tor);
        st = tr_torrentStat(s->tor);
        if (!inf || !st || !inf->hashString[0]) continue;
        if (st->percentDone >= 1.0f && tr_torrentHasMetadata(s->tor)) continue;   /* finished */
        n = snprintf(buf + o, sizeof buf - o, "%s|%ds%d|%s|%s\n", inf->hashString, s->paused ? 1 : 0, s->seq ? 1 : 0, s->dir,
                     strncmp(s->magnet, "magnet:", 7) == 0 ? s->magnet : "");
        if (n < 0 || (size_t)n >= sizeof buf - o) break;
        o += (size_t)n;
    }
    pthread_mutex_unlock(&g_mtx);
    if (!strcmp(buf, g_persist_sig)) return;
    {
        FILE *f = fopen(BT4_LIST_FILE ".tmp", "w");
        if (!f) return;
        fputs(buf, f);
        fflush(f); fsync(fileno(f));
        fclose(f);
        if (rename(BT4_LIST_FILE ".tmp", BT4_LIST_FILE) != 0) return;
    }
    snprintf(g_persist_sig, sizeof g_persist_sig, "%s", buf);
}

static int bt4_restore_one(const char *hash, int paused, const char *dir, const char *magnet, int seq)
{
    char tp[600];
    struct stat st;
    int sl = -1;
    if (!hash || !hash[0] || !dir || !dir[0]) return 0;
    snprintf(tp, sizeof tp, BT4_CFG_DIR "/torrents/%s.torrent", hash);
    if (stat(tp, &st) == 0 && st.st_size > 0) sl = pp_bt_dl_start_torrent_file(tp, dir);
    if (sl < 0 && magnet && !strncmp(magnet, "magnet:", 7)) sl = pp_bt_dl_start_magnet(magnet, dir);
    if (sl < 0) { bt4_log("RESTORE %s: could not start it again", hash); return 0; }
    if (paused) pp_bt_dl_slot_pause(sl, 1);
    if (seq >= 0) pp_bt_dl_slot_seq(sl, seq);
    bt4_log("RESTORE %s -> slot %d%s (%s)", hash, sl, paused ? ", paused" : "", dir);
    return 1;
}

/* the folder a resume file says the torrent was in ("11:destination<n>:<path>"), "" if it says none */
static void bt4_resume_dir(const char *path, char *out, size_t cap)
{
    static char b[65536];
    size_t n;
    char *p;
    FILE *f = fopen(path, "rb");
    out[0] = 0;
    if (!f) return;
    n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    for (p = b; p + 14 < b + n; p++) {
        if (memcmp(p, "11:destination", 14)) continue;
        {
            char *q = p + 14, *e;
            long len = strtol(q, &e, 10);
            if (e == q || *e != ':' || len <= 0 || (size_t)len >= cap || e + 1 + len > b + n) return;
            memcpy(out, e + 1, (size_t)len);
            out[len] = 0;
        }
        return;
    }
}

int pp_bt_dl_restore(void)
{
    char line[2600];
    int n = 0;
    g_restoring = 1;
    FILE *f = fopen(BT4_LIST_FILE, "r");
    if (f) {
        while (fgets(line, sizeof line, f) && n < BT4_SLOTS) {
            char *hash = line, *pa, *dir, *mag, *nl;
            if ((nl = strchr(line, '\n'))) *nl = 0;
            if (!(pa = strchr(hash, '|'))) continue;
            *pa++ = 0;
            if (!(dir = strchr(pa, '|'))) continue;
            *dir++ = 0;
            if (!(mag = strchr(dir, '|'))) continue;
            *mag++ = 0;
            n += bt4_restore_one(hash, atoi(pa), dir, mag, strchr(pa, 's') ? atoi(strchr(pa, 's') + 1) : -1);
        }
        fclose(f);
    } else {
        /* the first start of a service that keeps a list: the one before kept none. The torrents it had last are
         * the ones whose progress libtransmission saved in the last two days: those start again (unpaused). */
        DIR *d = opendir(BT4_CFG_DIR "/resume");
        struct dirent *e;
        const time_t now = time(NULL);
        while (d && (e = readdir(d)) != NULL && n < BT4_SLOTS) {
            char rp[600], hash[64], dir[512];
            struct stat st;
            const size_t L = strlen(e->d_name);
            if (L != 40 + 7 || strcmp(e->d_name + 40, ".resume")) continue;
            snprintf(rp, sizeof rp, BT4_CFG_DIR "/resume/%s", e->d_name);
            if (stat(rp, &st) != 0 || now - st.st_mtime > 2 * 86400) continue;
            memcpy(hash, e->d_name, 40); hash[40] = 0;
            bt4_resume_dir(rp, dir, sizeof dir);
            n += bt4_restore_one(hash, 0, dir[0] ? dir : "/data/torrent", NULL, -1);
        }
        if (d) closedir(d);
    }
    __atomic_store_n(&g_persist_on, 1, __ATOMIC_RELEASE);
    g_restoring = 0;
    bt4_log("RESTORE: %d torrent(s) started again", n);
    return n;
}

static void *bt4_poller_main(void *arg)
{
    (void)arg;
    pp_thread_background(); /* v8.05 */
    bt4_log("poller avviato: stato torrent in copia ogni 400 ms");
    for (;;) {
        bt4_cmd cmds[32];
        int n, i;
        pthread_mutex_lock(&g_cache_mtx);
        n = g_ncmd;
        memcpy(cmds, g_cmds, sizeof(bt4_cmd) * (size_t)n);
        g_ncmd = 0;
        pthread_mutex_unlock(&g_cache_mtx);
        if (g_session) tr_sessionLock(g_session); /* v7.38: ordine sessione -> g_mtx */
        for (i = 0; i < n; i++) {
            switch (cmds[i].op) {
            case BT4C_PAUSE_SLOT: bt4_impl_slot_pause(cmds[i].a, cmds[i].b); break;
            case BT4C_STOP_SLOT: bt4_impl_slot_stop(cmds[i].a); break;
            case BT4C_PAUSE_ALL: bt4_impl_pause(cmds[i].a); break;
            case BT4C_STOP_ALL: bt4_impl_stop(); break;
            case BT4C_SELECT: bt4_impl_select_file(cmds[i].a); break;
            case BT4C_STREAM_POS: bt4_impl_stream_pos(cmds[i].a, cmds[i].b); break;
            case BT4C_FILE: bt4_impl_file(cmds[i].a & 0xff, cmds[i].b, cmds[i].a >> 8); break;
            case BT4C_SEQ: bt4_impl_seq(cmds[i].a, cmds[i].b); break;
            case BT4C_SEED_PAUSE: /* v8.06 */
                if (g_session) {
                    /* paused seeding: 1 KB/s up; otherwise no cap (Torrent & DL: it was 512 KB/s) */
                    tr_sessionLimitSpeed(g_session, TR_UP, cmds[i].a != 0);
                    if (cmds[i].a) tr_sessionSetSpeedLimit_KBps(g_session, TR_UP, 1u);
                }
                break;
            }
        }
        bt4_refresh();
        bt4_persist_tick();
        if (g_session) tr_sessionUnlock(g_session);
        if (__atomic_load_n(&g_dht_pending, __ATOMIC_ACQUIRE) &&
            __atomic_add_fetch(&g_dht_pending, 1, __ATOMIC_ACQ_REL) > 15) { /* ~6 s dopo: tutto bene */
            __atomic_store_n(&g_dht_pending, 0, __ATOMIC_RELEASE);
            remove(BT4_DHT_MARK);
            bt4_log("DHT attivo");
        }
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
int pp_bt_dl_slot_detail(int slot, pp_bt_dl_detail *d)
{
    int rc = -1;
    if (!d) return -1;
    memset(d, 0, sizeof(*d));
    if (slot < 0 || slot >= BT4_SLOTS) return -1;
    pthread_mutex_lock(&g_cache_mtx);
    if (g_cache.valid && g_cache.det_rc[slot] == 0) { *d = g_cache.det[slot]; rc = 0; }
    pthread_mutex_unlock(&g_cache_mtx);
    return rc;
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

/* v7.38: avvio con il lock della sessione preso PRIMA del mutex nostro (come il poller) */
int pp_bt_dl_start_magnet(const char *magnet, const char *download_dir)
{
    tr_session *sess;
    int r;
    bt4_ensure_init();
    sess = __atomic_load_n(&g_session, __ATOMIC_ACQUIRE);
    if (sess) tr_sessionLock(sess);
    r = bt4_start_impl_magnet(magnet, download_dir);
    if (sess) tr_sessionUnlock(sess);
    return r;
}

/* v7.38: avvio con il lock della sessione preso PRIMA del mutex nostro (come il poller) */
int pp_bt_dl_start_torrent_file(const char *torrent_path, const char *download_dir)
{
    tr_session *sess;
    int r;
    bt4_ensure_init();
    sess = __atomic_load_n(&g_session, __ATOMIC_ACQUIRE);
    if (sess) tr_sessionLock(sess);
    r = bt4_start_impl_torrent_file(torrent_path, download_dir);
    if (sess) tr_sessionUnlock(sess);
    return r;
}


/* ---- v8.05: finestra di streaming ------------------------------------------------ */
/* eseguito nel ciclo dei comandi (sessione gia' bloccata) */
static void bt4_impl_stream_pos(int slot, int mb)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    bt4_slot *s = &g_slots[slot];
    tr_torrent *tor = s->tor;
    if (!tor || !tr_torrentHasMetadata(tor)) return;
    const tr_info *inf = tr_torrentInfo(tor);
    if (!inf || inf->pieceSize == 0 || inf->fileCount == 0) return;
    int fi = bt4_pick_file(s);
    if (fi < 0 || fi >= (int)inf->fileCount) fi = 0;
    const tr_file *f = &inf->files[fi];
    uint64_t abs = f->offset + (uint64_t)(mb < 0 ? 0 : mb) * 1048576ULL;
    if (abs >= f->offset + f->length && f->length > 0) abs = f->offset + f->length - 1;
    int first = (int)(f->offset / inf->pieceSize);
    int lastp = (int)((f->offset + (f->length ? f->length - 1 : 0)) / inf->pieceSize);
    int play = (int)(abs / inf->pieceSize);
    if (tor->streamFirstPiece == first && tor->streamLastPiece == lastp &&
        play >= tor->streamPlayPiece && play - tor->streamPlayPiece < 4)
        return; /* nessun cambio rilevante: non riordinare */
    tor->streamFirstPiece = first;
    tor->streamLastPiece = lastp;
    tor->streamPlayPiece = play;
    tr_torrentSetSequentialDownload(tor, true);
    tr_peerMgrRebuildRequests(tor);
}

void pp_bt_dl_set_stream_pos(int slot, long long byte_pos)
{
    if (slot < 0 || slot >= BT4_SLOTS || byte_pos < 0) return;
    bt4_push(BT4C_STREAM_POS, slot, (int)(byte_pos / 1048576LL));
}

/* v8.06: ferma (quasi) l'upload mentre si guarda uno stream */
void pp_bt_dl_seed_pause(int on) { bt4_push(BT4C_SEED_PAUSE, on ? 1 : 0, 0); }

/* v8.11: is [off, off+len) of the streamed file fully downloaded? Never blocks: if the engine
 * lock is busy it answers "not yet" and the caller retries. */
int pp_bt_dl_range_ready(int slot, long long off, long long len)
{
    if (slot < 0 || slot >= BT4_SLOTS || off < 0 || len <= 0) return 0;
    if (pthread_mutex_trylock(&g_mtx) != 0) return 0;
    int ok = 0;
    bt4_slot *s = &g_slots[slot];
    tr_torrent *tor = s->tor;
    if (tor && tr_torrentHasMetadata(tor))
    {
        const tr_info *inf = tr_torrentInfo(tor);
        if (inf && inf->pieceSize > 0 && inf->fileCount > 0)
        {
            int fi = bt4_pick_file(s);
            if (fi < 0 || fi >= (int)inf->fileCount) fi = 0;
            const tr_file *f = &inf->files[fi];
            if ((uint64_t)off >= f->length) ok = 1; /* past the end: nothing to wait for */
            else
            {
                uint64_t a = f->offset + (uint64_t)off;
                uint64_t e = a + (uint64_t)len;
                if (e > f->offset + f->length) e = f->offset + f->length;
                ok = 1;
                for (uint64_t p = a / inf->pieceSize; p <= (e - 1) / inf->pieceSize; ++p)
                    if (!tr_torrentPieceIsComplete(tor, (tr_piece_index_t)p)) { ok = 0; break; }
            }
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return ok;
}

/* b47: why the last start failed ("" if it did not) */
void pp_bt_dl_last_error(char *out, size_t cap)
{
    if (out && cap) snprintf(out, cap, "%s", g_start_err);
}

/* ---- Torrent & DL: choosing the files, their priority, pieces in order ------------------------------------------- */
/* run by the poller (session locked): mode 0 = skip the file, 1 low, 2 normal, 3 high; idx -1 = every file */
static void bt4_impl_file(int slot, int idx, int mode)
{
    tr_info const *inf;
    tr_file_index_t i, n;
    tr_file_index_t *list;
    if (slot < 0 || slot >= BT4_SLOTS || !g_slots[slot].tor) return;
    inf = tr_torrentInfo(g_slots[slot].tor);
    if (!inf || !inf->fileCount) return;
    n = idx < 0 ? inf->fileCount : 1;
    list = tr_new(tr_file_index_t, n);
    if (!list) return;
    if (idx < 0) for (i = 0; i < n; i++) list[i] = i;
    else if ((tr_file_index_t)idx < inf->fileCount) list[0] = (tr_file_index_t)idx;
    else { tr_free(list); return; }
    tr_torrentSetFileDLs(g_slots[slot].tor, list, n, mode != 0);
    if (mode) tr_torrentSetFilePriorities(g_slots[slot].tor, list, n, mode == 1 ? TR_PRI_LOW : mode == 3 ? TR_PRI_HIGH : TR_PRI_NORMAL);
    tr_free(list);
    bt4_log("FILES slot=%d file=%d mode=%d", slot, idx, mode);
}
static void bt4_impl_seq(int slot, int on)
{
    if (slot < 0 || slot >= BT4_SLOTS || !g_slots[slot].tor) return;
    g_slots[slot].seq = on ? 1 : 0;
    tr_torrentSetSequentialDownload(g_slots[slot].tor, on != 0);
    bt4_log("IN ORDER slot=%d on=%d", slot, on ? 1 : 0);
}
void pp_bt_dl_slot_file_set(int slot, int idx, int mode)
{
    if (slot < 0 || slot >= BT4_SLOTS || mode < 0 || mode > 3) return;
    bt4_push(BT4C_FILE, slot | (mode << 8), idx);
}
void pp_bt_dl_slot_seq(int slot, int on)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    pthread_mutex_lock(&g_cache_mtx);
    g_cache.st[slot].seq = on ? 1 : 0; /* seen at once */
    pthread_mutex_unlock(&g_cache_mtx);
    bt4_push(BT4C_SEQ, slot, on ? 1 : 0);
}
/* every file of a torrent, for choosing them (read here, with the session's lock: not every 400 ms in the copy) */
int pp_bt_dl_slot_files(int slot, pp_bt_dl_file *out, int max)
{
    tr_session *sess;
    int n = 0;
    if (slot < 0 || slot >= BT4_SLOTS || !out || max <= 0) return -1;
    sess = __atomic_load_n(&g_session, __ATOMIC_ACQUIRE);
    if (!sess) return -1;
    tr_sessionLock(sess);
    pthread_mutex_lock(&g_mtx);
    if (g_slots[slot].tor && tr_torrentHasMetadata(g_slots[slot].tor)) {
        tr_info const *inf = tr_torrentInfo(g_slots[slot].tor);
        tr_file_index_t nf = 0, k;
        tr_file_stat *fs = tr_torrentFiles(g_slots[slot].tor, &nf);
        size_t rl = inf ? strlen(inf->name) : 0;
        for (k = 0; inf && fs && k < nf && k < inf->fileCount && n < max; k++) {
            const char *name = inf->files[k].name;
            if (bt4_is_pad(name)) continue;
            if (inf->fileCount > 1 && !strncmp(name, inf->name, rl) && name[rl] == '/') name += rl + 1;
            out[n].index = (int)k;
            snprintf(out[n].name, sizeof out[n].name, "%s", name);
            out[n].size = (long long)inf->files[k].length;
            out[n].pct = (int)(fs[k].progress * 100.0f);
            out[n].wanted = !inf->files[k].dnd;
            out[n].priority = inf->files[k].priority;
            n++;
        }
        if (fs) tr_torrentFilesFree(fs, nf);
    } else n = g_slots[slot].tor ? 0 : -1;
    pthread_mutex_unlock(&g_mtx);
    tr_sessionUnlock(sess);
    return n;
}
