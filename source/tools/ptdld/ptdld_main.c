/* ptdld - the background download service of Torrent & DL (PTDL00000), derived from PS Play's ppdl.
 * Its own port (7778), folder (/data/ptdl/ptdld) and queue: it never touches PS Play's ppdl.
 *
 * ppdl - servizio di download in background di PS Play.
 *
 * Gira come payload separato (avviato da PS Play tramite elfldr) e quindi continua anche
 * quando l'app viene chiusa. Usa lo stesso motore dell'app (pp_dl_engine.c) con una coda
 * sua (/data/ps_play/ppdl/queue.db): app e servizio non lavorano mai sugli stessi file.
 *
 * Controllo: TCP su 127.0.0.1:2126, un comando per connessione, risposta a righe.
 *   PING                                   -> PONG ptdld <versione> <build>
 *   ADD\t<url>\t<cartella>\t<nome>\t<etichetta>  -> OK <id> | ERR <motivo>
 *   LIST                                   -> una riga per download, poi "."
 *       id \t stato \t scaricati \t totale \t kB/s \t destinazione \t etichetta \t errore
 *   PAUSE|RESUME|CANCEL|REMOVE <id>        -> OK
 *   CLEAR                                  -> OK (toglie i finiti)
 *   QUIT                                   -> OK, poi il servizio si chiude
 * Una sola istanza: se la porta e' occupata, il servizio e' gia' attivo e questo esce - dopo una breve attesa, perche'
 * l'app di una build piu' nuova avvia questo servizio prima di chiedere al vecchio di chiudersi (vedi main). */
#include "pp_browser_cookie.h"
#include <ps5/kernel.h>  /* v1.004: elevate so mdbg can read the system browser */
#include "pp_dl_engine.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define PPDL_VERSION "1.0" /* v8.07: torrent engine; v8.45: browser scan (BSCAN/BSTAT/BSTOP) */
/* The build this service belongs to (tools/ptdld/build.sh stamps it, and writes the same stamp next to the blob the
 * app carries). The service stays up with the app closed, so a newer app can find an older service still running:
 * it tells them apart by this, and replaces the old one (src/concepts/torrentdl.cpp, update_service). */
#ifndef PTDLD_BUILD
#define PTDLD_BUILD "dev"
#endif
#include "pp_bt_download.h"
#include <sys/statvfs.h>
#include <pthread.h>
#include <unistd.h>
#ifndef PPDL_PORT
#define PPDL_PORT 2126
#endif
#ifndef PPDL_DIR
#define PPDL_DIR "/data/ps_play/ppdl"
#endif

void ppdl_log(const char *fmt, ...);
void ptdl_portmap_start(int port);
void ptdl_portmap_status(char *out, size_t cap);
int pp_mkdir_p(const char *path);

static void reply(int fd, const char *s)
{
    size_t n = strlen(s), off = 0;
    while (off < n)
    {
        const ssize_t w = send(fd, s + off, n - off, MSG_NOSIGNAL);
        if (w <= 0)
            return;
        off += (size_t)w;
    }
}

/* legge una riga di comando (al massimo 4 KB) */
static int read_line(int fd, char *buf, size_t cap)
{
    size_t n = 0;
    while (n + 1 < cap)
    {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 3000) <= 0)
            break;
        const ssize_t r = recv(fd, buf + n, 1, 0);
        if (r <= 0)
            break;
        if (buf[n] == '\n')
            break;
        ++n;
    }
    buf[n] = 0;
    if (n > 0 && buf[n - 1] == '\r')
        buf[n - 1] = 0;
    return (int)n;
}

static int handle(int fd)
{
    char line[4096];
    if (read_line(fd, line, sizeof(line)) <= 0)
        return 0;
    char out[512];
    extern int ptdl_control(int fd, const char *line, void (*reply)(int, const char *));
    if (ptdl_control(fd, line, reply)) /* ptdld: PIN, NEWPIN, SETTINGS, SET, ADD2, ADD2P, SEARCH */
        return 0;
    if (strcmp(line, "PING") == 0)
        reply(fd, "PONG ptdld " PPDL_VERSION " " PTDLD_BUILD "\n");
    else if (strcmp(line, "BSCAN") == 0) /* v8.45: scan the browser for cookies and the download link */
    {
        pp_bck_stop();
        pp_bck_start();
        reply(fd, "OK\n");
    }
    else if (strcmp(line, "BSTOP") == 0)
    {
        pp_bck_stop();
        reply(fd, "OK\n");
    }
    else if (strcmp(line, "BSTAT") == 0)
    {
        pp_bck_stats_t st;
        pp_bck_get_stats(&st);
        char link[2048] = "-";
        pp_bck_get_link(link, sizeof(link));
        char big[2200];
        snprintf(big, sizeof(big), "BSTAT %llu %d %d %s\n", (unsigned long long)st.passes, st.has_cf_clearance,
                 st.has_user_agent, link);
        reply(fd, big);
    }
    else if (strncmp(line, "ADD\t", 4) == 0)
    {
        /* v8.02: split che conserva i campi vuoti (strtok li comprimeva) */
        char *f[5] = {0};
        int k = 0;
        for (char *p = line + 4; k < 5 && p; ++k)
        {
            f[k] = p;
            char *t = strchr(p, '\t');
            if (t) { *t = 0; p = t + 1; } else p = NULL;
        }
        const int resolve = (k >= 5 && f[4] && f[4][0] == '1') ? 1 : 0;
        if (k < 2 || !f[0] || !f[1] || !*f[0] || !*f[1])
            reply(fd, "ERR argomenti\n");
        else
        {
            pp_mkdir_p(f[1]);
            const int id = pp_dl_add_ex(f[0], f[1], f[2] && *f[2] ? f[2] : NULL, f[3] ? f[3] : "", "PSPLAY", resolve);
            if (id < 0)
                reply(fd, "ERR coda piena o link non valido\n");
            else
            {
                snprintf(out, sizeof(out), "OK %d\n", id);
                reply(fd, out);
                ppdl_log("aggiunto %d: %s -> %s", id, f[0], f[1]);
            }
        }
    }
    else if (strcmp(line, "LIST") == 0)
    {
        static pp_dl_info items[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            char row[2048]; /* every field at its longest fits: a cut row lost its newline and swallowed the next one */
            /* v8.08: l'URL in fondo (serve all'app per aprire il browser sul captcha); after it, where the item came
             * from (PHONE = a link, UPLOAD = a file sent from the web panel) */
            snprintf(row, sizeof(row), "%d\t%d\t%ld\t%ld\t%.0f\t%s\t%s\t%s\t%s\t%s\t%lld\n", items[i].id, items[i].state,
                     items[i].have, items[i].total, (double)items[i].kbps, items[i].dest, items[i].label,
                     items[i].err, items[i].url, items[i].source, items[i].elapsed_s);
            reply(fd, row);
        }
        reply(fd, ".\n");
    }
    else if (strncmp(line, "PAUSE ", 6) == 0) { pp_dl_pause(atoi(line + 6)); reply(fd, "OK\n"); }
    else if (strncmp(line, "RESUME ", 7) == 0) { pp_dl_resume(atoi(line + 7)); reply(fd, "OK\n"); }
    else if (strncmp(line, "CANCEL ", 7) == 0) { pp_dl_cancel(atoi(line + 7)); reply(fd, "OK\n"); }
    else if (strncmp(line, "REMOVE ", 7) == 0) { pp_dl_remove(atoi(line + 7)); reply(fd, "OK\n"); }
    else if (strcmp(line, "CLEAR") == 0) { pp_dl_clear_finished(); reply(fd, "OK\n"); }
    /* ---- v8.07: torrent ---- */
    else if (strncmp(line, "TADD\t", 5) == 0 || strncmp(line, "TFILE\t", 6) == 0)
    {
        const int is_file = line[1] == 'F';
        char *arg = line + (is_file ? 6 : 5);
        char *tab = strchr(arg, '\t');
        const char *dir = "/data/torrent"; /* ptdld */
        if (tab) { *tab = 0; if (tab[1]) dir = tab + 1; }
        pp_mkdir_p(dir);
        const int sl = is_file ? pp_bt_dl_start_torrent_file(arg, dir)
                               : pp_bt_dl_start_magnet(arg, dir);
        snprintf(out, sizeof(out), sl >= 0 ? "OK %d\n" : "ERR %d\n", sl);
        reply(fd, out);
        ppdl_log("torrent %s -> slot %d", is_file ? "file" : "magnet", sl);
    }
    else if (strcmp(line, "TLIST") == 0)
    {
        for (int sl = 0; sl < PP_BT_SLOTS; ++sl)
        {
            pp_bt_dl_status st;
            memset(&st, 0, sizeof(st));
            if (pp_bt_dl_slot_status(sl, &st) != 0) continue;
            const char *sp = pp_bt_dl_slot_stream_path(sl);
            char row[1200];
            for (char *c = st.error_msg; *c; ++c) if (*c == '\t' || *c == '\n') *c = ' ';
            /* after the error: waiting for its files to be chosen, pieces in order (Torrent & DL) */
            snprintf(row, sizeof(row), "%d\t%d\t%d\t%d\t%d\t%.0f\t%d\t%s\t%s\t%s\t%d\t%d\n",
                     sl, st.status, st.progress, st.peers_connected, st.ready_percent,
                     (double)st.down_speed_kbps, st.paused, st.name, sp ? sp : "", st.error_msg, st.await_pick, st.seq);
            reply(fd, row);
        }
        reply(fd, ".\n");
    }
    else if (strcmp(line, "PORTMAP") == 0)
    {   /* whether the torrent port is open on the router */
        char st[160];
        ptdl_portmap_status(st, sizeof st);
        snprintf(out, sizeof(out), "%s\n", st);
        reply(fd, out);
    }
    else if (strcmp(line, "FREE") == 0)
    {   /* free space on the console storage: the app's own statvfs("/data") sees its sandbox, not the disk */
        struct statvfs vs;
        snprintf(out, sizeof(out), "%lld\n", statvfs("/data", &vs) == 0 ? (long long)vs.f_bavail * (long long)(vs.f_frsize ? vs.f_frsize : vs.f_bsize) : -1LL);
        reply(fd, out);
    }
    else if (strncmp(line, "TINFO ", 6) == 0)
    {   /* a torrent's detail panel: S sizes/rates, M the piece map, P the fastest peers, F the files, then "." */
        pp_bt_dl_detail d;
        if (pp_bt_dl_slot_detail(atoi(line + 6), &d) == 0)
        {
            char row[1400];
            snprintf(row, sizeof(row), "S\t%lld\t%lld\t%.0f\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", d.size, d.have, (double)d.up_kbps,
                     d.ratio_x100, d.eta_s, d.peers_conn, d.peers_send, d.has_meta, d.pieces, d.piece_kb, d.files_total, d.elapsed_s);
            reply(fd, row);
            d.map[PP_BT_MAP_CELLS] = 0;
            snprintf(row, sizeof(row), "M\t%s\n", d.map);
            reply(fd, row);
            for (int i = 0; i < d.npeers && i < PP_BT_DET_PEERS; ++i)
            {
                for (char *c = d.peer[i].client; *c; ++c) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
                snprintf(row, sizeof(row), "P\t%s\t%s\t%.0f\t%d\n", d.peer[i].addr, d.peer[i].client, (double)d.peer[i].kbps, d.peer[i].pct);
                reply(fd, row);
            }
            for (int i = 0; i < d.nfiles && i < PP_BT_DET_FILES; ++i)
            {
                for (char *c = d.file[i].name; *c; ++c) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
                snprintf(row, sizeof(row), "F\t%d\t%lld\t%d\t%s\n", d.file[i].wanted, d.file[i].size, d.file[i].pct, d.file[i].name);
                reply(fd, row);
            }
        }
        reply(fd, ".\n");
    }
    else if (strncmp(line, "TPAUSE ", 7) == 0)
    { int a = 0, b = 0; sscanf(line + 7, "%d %d", &a, &b); pp_bt_dl_slot_pause(a, b); reply(fd, "OK\n"); }
    else if (strncmp(line, "TSTOP ", 6) == 0)
    { pp_bt_dl_slot_stop(atoi(line + 6)); reply(fd, "OK\n"); }
    else if (strncmp(line, "TPOS ", 5) == 0)
    { int a = 0; long long b = 0; sscanf(line + 5, "%d %lld", &a, &b); pp_bt_dl_set_stream_pos(a, b * 1048576LL); reply(fd, "OK\n"); }
    else if (strncmp(line, "TREADY ", 7) == 0) /* v8.11: is this range downloaded? */
    {
        int a = 0; long long o = 0, l = 0;
        sscanf(line + 7, "%d %lld %lld", &a, &o, &l);
        reply(fd, pp_bt_dl_range_ready(a, o, l) ? "1\n" : "0\n");
    }
    else if (strncmp(line, "TFILES ", 7) == 0)
    {   /* every file of a torrent, to choose them: index \t wanted \t priority \t size \t pct \t name, then "." */
        static pp_bt_dl_file fl[600];
        const int n = pp_bt_dl_slot_files(atoi(line + 7), fl, 600);
        for (int i = 0; i < n; ++i)
        {
            for (char *c = fl[i].name; *c; ++c) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
            char row[400];
            snprintf(row, sizeof(row), "%d\t%d\t%d\t%lld\t%d\t%s\n", fl[i].index, fl[i].wanted, fl[i].priority, fl[i].size, fl[i].pct, fl[i].name);
            reply(fd, row);
        }
        reply(fd, ".\n");
    }
    else if (strncmp(line, "TFSET ", 6) == 0)
    {   /* TFSET <slot> <file index, -1 = all> <mode: 0 skip, 1 low, 2 normal, 3 high> */
        int a = 0, b = -1, m = 2; sscanf(line + 6, "%d %d %d", &a, &b, &m);
        pp_bt_dl_slot_file_set(a, b, m); reply(fd, "OK\n");
    }
    else if (strncmp(line, "TSEQ ", 5) == 0)
    { int a = 0, b = 0; sscanf(line + 5, "%d %d", &a, &b); pp_bt_dl_slot_seq(a, b); reply(fd, "OK\n"); }
    else if (strncmp(line, "TSEED ", 6) == 0)
    { pp_bt_dl_seed_pause(atoi(line + 6)); reply(fd, "OK\n"); }
    else if (strcmp(line, "QUIT") == 0) { reply(fd, "OK\n"); return 1; }
    else
        reply(fd, "ERR comando sconosciuto\n");
    return 0;
}

/* ---- v8.13: rest mode when every download is done ---- */
/* ptdld: rest mode, loaded at run time (the payload SDK has no stub library for it) */
extern int sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, void *, int *);
extern int sceKernelDlsym(int, const char *, void **);
static int sceSystemStateMgrEnterStandby(void)
{
    static int (*fn)(void) = NULL;
    if (!fn)
    {
        const int h = sceKernelLoadStartModule("/system/common/lib/libSceSystemStateMgr.sprx", 0, NULL, 0, NULL, NULL);
        if (h >= 0) sceKernelDlsym(h, "sceSystemStateMgrEnterStandby", (void **)&fn);
    }
    return fn ? fn() : -1;
}
static void *standby_watch(void *arg)
{
    (void)arg;
    int seen_work = 0, idle_ticks = 0;
    for (;;)
    {
        sleep(20);
        if (access(PPDL_DIR "/standby_after.txt", F_OK) != 0) { seen_work = 0; idle_ticks = 0; continue; }
        int busy = 0;
        static pp_dl_info items[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
            if (items[i].state == PP_DL_QUEUED || items[i].state == PP_DL_ACTIVE ||
                (items[i].state == PP_DL_PAUSED && strstr(items[i].err, "download hours")))
                busy = 1;
        for (int sl = 0; sl < PP_BT_SLOTS && !busy; ++sl)
        {
            pp_bt_dl_status st;
            memset(&st, 0, sizeof(st));
            if (pp_bt_dl_slot_status(sl, &st) == 0 && st.status >= 1 && st.status <= 3 && st.progress < 100)
                busy = 1;
        }
        if (busy) { seen_work = 1; idle_ticks = 0; continue; }
        if (!seen_work) continue;          /* nothing was downloading: do not sleep right away */
        if (++idle_ticks < 3) continue;    /* about a minute of quiet */
        remove(PPDL_DIR "/standby_after.txt");
        ppdl_log("downloads finished: rest mode");
        sceSystemStateMgrEnterStandby();
        seen_work = 0; idle_ticks = 0;
    }
    return NULL;
}

/* the torrents this service had when it stopped start again (pp_bt_dl_restore); the downloads by link come back with
 * the queue (pp_dl_engine_init). On a thread: libtransmission takes a few seconds to start. */
static void *restore_torrents(void *arg)
{
    (void)arg;
    const int n = pp_bt_dl_restore();
    if (n > 0) ppdl_log("%d torrent(s) started again", n);
    return NULL;
}

int main(void)
{
    pp_mkdir_p(PPDL_DIR);
    pp_mkdir_p("/data/ps_play/logs");
    /* v1.004 (log #71: "WebKit memory not readable: a payload's privileges are needed"). The browser scan reads another
     * process's memory with mdbg; that needs full capabilities and uid 0, like the PiP daemon. Without this the sysctl
     * map read and mdbg_copyout on the system browser fail and the Cloudflare cookie is never found. */
    {
        uint8_t caps[16];
        memset(caps, 0xFF, sizeof caps);
        /* v1.005: the DEBUG AUTHID is what mdbg checks (same fix as bckscan) - uid 0 alone was not enough. */
        kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
        kernel_set_ucred_caps(getpid(), caps);
        kernel_set_ucred_uid(getpid(), 0);
        intptr_t root = kernel_get_root_vnode();
        if (root) kernel_set_proc_rootdir(getpid(), root); /* reach /system paths too */
        ppdl_log("elevated for the browser scan: uid=%d authid=0x%llx", (int)getuid(),
                 (unsigned long long)kernel_get_ucred_authid(getpid()));
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(PPDL_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* solo dalla console stessa */
    /* An app of a newer build starts this service FIRST and asks the old one to leave only then, so that the old one
     * is never stopped for a replacement that did not start (src/concepts/torrentdl.cpp, update_service). The old one
     * lets go of the port at once: wait for it. A service that is simply already running keeps the port, and this one
     * gives up after the wait (20 s) - one service at a time, as before. */
    int ls = -1, bind_errno = 0;
    for (int i = 0; ls < 0 && i <= 80; ++i)
    {
        if (i)
            usleep(250 * 1000);
        const int s = socket(AF_INET, SOCK_STREAM, 0); /* a new socket for each try: nothing is assumed about a refused one */
        if (s < 0)
        {
            bind_errno = errno;
            break;
        }
        /* dopo una chiusura la porta resta qualche secondo in TIME_WAIT: senza questo il servizio
         * riavviato si credeva gia' attivo. Non permette comunque due servizi in ascolto insieme. */
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(s, (struct sockaddr *)&a, sizeof(a)) == 0)
            ls = s;
        else
        {
            bind_errno = errno;
            close(s);
        }
    }
    if (ls < 0)
    {
        ppdl_log("porta %d occupata (errno %d): servizio gia' attivo, esco", PPDL_PORT, bind_errno);
        return 0;
    }
    /* The one before closes this port first and puts its queue away after: the queue is read only when it has gone.
     * Nobody is answered meanwhile (the port does not listen yet), so the app goes on asking until this one is ready. */
    extern void ptdl_web_wait_port(void);
    ptdl_web_wait_port();
    if (listen(ls, 8) != 0)
    {
        ppdl_log("porta %d: listen fallita (errno %d), esco", PPDL_PORT, errno);
        return 0;
    }
    /* its own queue file (it used PS Play's /data/ps_play/logs/queue.db, compiled in with the app's flags): what the one
     * before left there that is ours (added from the panel or the app) is taken over once */
    pp_dl_set_queue_file(PPDL_DIR "/queue.db", "/data/ps_play/logs/queue.db");
    pp_dl_engine_init(); /* ricarica la coda e riprende i download interrotti */
    extern void ptdl_web_start(void);
    ptdl_web_start(); /* ptdld: the web panel (7777), the PIN, the settings, the torrent guard */
    { pthread_t sw; if (pthread_create(&sw, NULL, standby_watch, NULL) == 0) pthread_detach(sw); } /* v8.13 */
    { pthread_t rs; if (pthread_create(&rs, NULL, restore_torrents, NULL) == 0) pthread_detach(rs); } /* the torrents of the service before */
    ptdl_portmap_start(51413); /* the torrent port opened on the router (UPnP / NAT-PMP), see ptdld_portmap.c */
#ifdef PPDL_TEST_CAP
    pp_dl_set_speed_cap(PPDL_TEST_CAP); /* solo per le prove sul PC: download lenti */
#endif
    ppdl_log("servizio avviato (versione %s, porta %d)", PPDL_VERSION, PPDL_PORT);
    for (;;)
    {
        const int c = accept(ls, NULL, NULL);
        if (c < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        const int quit = handle(c);
        close(c);
        if (quit)
            break;
    }
    close(ls); /* prima la porta: un servizio riavviato non deve credere che questo sia ancora attivo */
    pp_dl_engine_shutdown(); /* puo' attendere la fine del thread di download */
    ppdl_log("servizio chiuso");
    return 0;
}
