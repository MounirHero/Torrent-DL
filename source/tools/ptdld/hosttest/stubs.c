/* Host test stubs: what the PS5 build of ptdld takes from the SDK, mbedTLS, libtransmission and PS Play's glue.
 * Only what a PC needs to run the service's own code (control port, web panel, engine over plain http). */
#include "pp_autoextract.h"
#include "pp_browser_cookie.h"
#include "pp_bt_download.h"
#include "pp_resolver.h"
#include <mbedtls/ssl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef PPDL_LOG
#define PPDL_LOG "/data/ptdl/ptdld/ptdld.log"
#endif
#ifndef PTDLD_BUILD
#define PTDLD_BUILD "old"
#endif

void ppdl_log(const char *fmt, ...)
{
    char msg[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    FILE *f = fopen(PPDL_LOG, "a");
    if (f) { fprintf(f, "[%s %d] %s\n", PTDLD_BUILD, (int)getpid(), msg); fclose(f); }
}
int pp_mkdir_p(const char *path)
{
    char buf[1024]; snprintf(buf, sizeof buf, "%s", path ? path : "");
    for (char *p = buf + 1; *p; ++p) if (*p == '/') { *p = 0; mkdir(buf, 0777); *p = '/'; }
    return mkdir(buf, 0777);
}
void pp_log_write(const char *page, const char *fn, const char *fmt, ...) { (void)page; (void)fn; (void)fmt; }
void pp_log_level(const char *page, const char *fn, char level, const char *fmt, ...) { (void)page; (void)fn; (void)level; (void)fmt; }
void pp_crumb(const char *s) { (void)s; }
void play_done_sound(void) {}
int pp_settings_unzip_mode(void) { return 2; }
int pp_settings_chd_mode(void) { return 1; }
void pp_autoextract_set_keep(int keep) { (void)keep; }
pp_ax_result pp_autoextract_process(const char *src, const char *dest) { (void)src; (void)dest; return PP_AX_ERR_TOOL; }
int pp_cfproxy_headers_for(const char *host, char *out, size_t cap) { (void)host; if (out && cap) out[0] = 0; return 0; }
int scePthreadSetprio(pthread_t t, int prio) { (void)t; (void)prio; return 0; }
int sceKernelLoadStartModule(const char *a, size_t b, const void *c, uint32_t d, void *e, int *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return -1; }
int sceKernelDlsym(int h, const char *n, void **p) { (void)h; (void)n; (void)p; return -1; }

/* no TLS on the PC: the tests use plain http */
int pp_tls_handshake(int *fdp, mbedtls_ssl_context *ssl, const char *host) { (void)fdp; (void)ssl; (void)host; return -1; }
int pp_tls_last_error(void) { return -1; }
void pp_tls_end(mbedtls_ssl_context *ssl) { (void)ssl; }
size_t mbedtls_ssl_get_bytes_avail(const mbedtls_ssl_context *ssl) { (void)ssl; return 0; }   /* plain http only here */
int mbedtls_ssl_read(mbedtls_ssl_context *ssl, unsigned char *buf, size_t len) { (void)ssl; (void)buf; (void)len; return -1; }
int mbedtls_ssl_write(mbedtls_ssl_context *ssl, const unsigned char *buf, size_t len) { (void)ssl; (void)buf; (void)len; return -1; }

pp_res_t pp_resolve(const char *url, char *out_direct, size_t ocap, char *err, size_t ecap)
{ (void)url; if (out_direct && ocap) out_direct[0] = 0; if (err && ecap) snprintf(err, ecap, "no resolver in the host test"); return PP_RES_ERROR; }

void pp_bck_start(void) {}
void pp_bck_stop(void) {}
int pp_bck_running(void) { return 0; }
int pp_bck_get_link(char *out, size_t cap) { if (out && cap) out[0] = 0; return 0; }
int pp_bck_resolve_url(const char *url, char *out_url, size_t cap) { (void)url; if (out_url && cap) out_url[0] = 0; return -1; }
void pp_bck_get_stats(pp_bck_stats_t *s) { if (s) memset(s, 0, sizeof *s); }

/* The torrent engine, played by a file: /data/ptdl/test_bt holds "<status> <progress> <paused> <owner>" for slot 0
 * (no file = no torrent) and, on a second line, the torrent's name. Stopping the slot removes the file - what the app
 * does when the user removes the torrent. A real service forgets its torrents when it stops: so does this one, the
 * file is read only by the build named as its owner ("old" / "host"). */
#define BT_FILE "/data/ptdl/test_bt"
int pp_bt_dl_slot_status(int slot, pp_bt_dl_status *st)
{
    if (slot != 0 || !st) return -1;
    FILE *f = fopen(BT_FILE, "r");
    if (!f) return -1;
    int status = 0, progress = 0, paused = 0; char owner[32] = "", name[200] = "Open.Movie.2026.1080p";
    const int n = fscanf(f, "%d %d %d %31s", &status, &progress, &paused, owner);
    if (n == 4) { int c; while ((c = fgetc(f)) != EOF && c != '\n') {} if (fgets(name, sizeof name, f)) name[strcspn(name, "\r\n")] = 0; }
    fclose(f);
    if (n < 4 || strcmp(owner, PTDLD_BUILD) != 0) return -1;
    memset(st, 0, sizeof *st);
    st->status = status; st->progress = progress; st->paused = paused; st->peers_connected = 23;
    st->pieces_total = 1840; st->pieces_done = 1840 * progress / 100;
    st->down_speed_kbps = paused ? 0 : 1740; snprintf(st->name, sizeof st->name, "%s", name[0] ? name : "Open.Movie.2026.1080p");
    extern int g_bt_seq;
    st->await_pick = access("/data/ptdl/test_bt_await", F_OK) == 0; st->seq = g_bt_seq;
    if (st->await_pick) { st->paused = 1; st->down_speed_kbps = 0; }
    return 0;
}
/* choosing its files: the four of the detail panel and a season's worth more, their choices kept here */
int g_bt_seq = 0;
static int g_fmode[16] = {2, 2, 2, 0, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
void pp_bt_dl_set_defaults(int seq, int pick) { (void)seq; (void)pick; }
int pp_bt_dl_slot_files(int slot, pp_bt_dl_file *out, int max)
{
    pp_bt_dl_status st;
    if (pp_bt_dl_slot_status(slot, &st) != 0) return -1;
    static const char *kFile[] = {"%s.mkv", "Subs/%s.it.srt", "Subs/%s.en.srt", "Extras/Making Of.mkv", "Extras/Interview.mkv",
                                  "Extras/Trailer.mkv", "Extras/Deleted Scenes.mkv", "Poster.jpg", "Soundtrack/01 Open Water.flac",
                                  "Soundtrack/02 Harbour Lights.flac", "Soundtrack/03 Paper Sails.flac", "Soundtrack/04 Low Tide.flac"};
    static const long long kSize[] = {4402341478LL, 86016, 82944, 641728512LL, 402653184LL, 98566144LL, 734003200LL, 2457600,
                                      41943040, 38797312, 45088768, 36700160};
    int n = 0;
    for (int i = 0; i < 12 && n < max; ++i, ++n)
    {
        snprintf(out[n].name, sizeof out[n].name, kFile[i], st.name);
        out[n].index = i; out[n].size = kSize[i]; out[n].wanted = g_fmode[i] != 0;
        out[n].priority = g_fmode[i] == 1 ? -1 : g_fmode[i] == 3 ? 1 : 0;
        out[n].pct = !out[n].wanted ? 0 : i == 0 ? st.progress - 2 : i < 3 ? 100 : st.await_pick ? 0 : 12;
    }
    return n;
}
void pp_bt_dl_slot_file_set(int slot, int idx, int mode)
{
    (void)slot;
    for (int i = 0; i < 16; ++i) if (idx < 0 || idx == i) g_fmode[i] = mode;
}
void pp_bt_dl_slot_seq(int slot, int on) { (void)slot; g_bt_seq = on != 0; }
/* the detail panel of that torrent: invented sizes, a piece map that follows its progress, four peers (documentation
 * addresses) and four files, the last one left out */
int pp_bt_dl_slot_detail(int slot, pp_bt_dl_detail *d)
{
    pp_bt_dl_status st;
    if (!d || pp_bt_dl_slot_status(slot, &st) != 0) return -1;
    memset(d, 0, sizeof *d);
    d->size = 5046586573LL; d->have = d->size / 100 * st.progress; d->up_kbps = st.paused ? 0 : 820;
    d->ratio_x100 = 14; d->eta_s = -1; /* as on the console: the engine has no estimate */ d->peers_conn = st.peers_connected; d->peers_send = 17;
    d->has_meta = 1; d->pieces = 600; d->piece_kb = 8192; d->files_total = 4; d->elapsed_s = 4920;
    unsigned r = 7;
    for (int i = 0; i < PP_BT_MAP_CELLS; ++i)
    {   /* about `progress` percent of the cells have, a few are on their way */
        r = r * 1103515245u + 12345u; const unsigned x = (r >> 16) % 100;
        d->map[i] = (int)x < st.progress ? '2' : x < (unsigned)st.progress + 3 ? '1' : '0';
    }
    d->map[PP_BT_MAP_CELLS] = 0;
    static const char *kAddr[] = {"203.0.113.24", "198.51.100.7", "192.0.2.88", "203.0.113.140"};
    static const char *kCli[] = {"Ripple 5.1", "Harbor 4.0", "Lanternfish 2.1", "Bramble 2.0"};
    static const float kRate[] = {1434, 1126, 921, 610};
    static const int kPct[] = {100, 100, 71, 38};
    d->npeers = st.paused ? 0 : 4;
    for (int i = 0; i < d->npeers; ++i)
    {
        snprintf(d->peer[i].addr, sizeof d->peer[i].addr, "%s", kAddr[i]);
        snprintf(d->peer[i].client, sizeof d->peer[i].client, "%s", kCli[i]);
        d->peer[i].kbps = kRate[i]; d->peer[i].pct = kPct[i];
    }
    static const char *kFile[] = {"%s.mkv", "Subs/%s.it.srt", "Subs/%s.en.srt", "Extras/Making Of.mkv"};
    static const long long kSize[] = {4402341478LL, 86016, 82944, 641728512LL};
    d->nfiles = 4;
    for (int i = 0; i < 4; ++i)
    {
        snprintf(d->file[i].name, sizeof d->file[i].name, kFile[i], st.name);
        d->file[i].size = kSize[i]; d->file[i].wanted = i < 3;
        d->file[i].pct = i == 0 ? st.progress - 2 : i < 3 ? 100 : 0;
    }
    return 0;
}
int pp_bt_dl_restore(void) { return 0; }
void pp_bt_dl_slot_pause(int slot, int on) { (void)slot; if (!on) remove("/data/ptdl/test_bt_await"); }
void pp_bt_dl_slot_stop(int slot) { if (slot == 0) remove(BT_FILE); }
const char *pp_bt_dl_slot_stream_path(int slot) { (void)slot; return ""; }
/* starting a torrent is recorded in /data/ptdl/test_started (what, where): the tests read it. A .torrent is taken
 * when it has an info dictionary, as the real engine would (roughly); the rest is refused with a reason. */
static char g_bt_err[160];
static void bt_note(const char *what, const char *x, const char *dir)
{ FILE *f = fopen("/data/ptdl/test_started", "a"); if (f) { fprintf(f, "%s\t%s\t%s\n", what, x, dir); fclose(f); } }
int pp_bt_dl_start_magnet(const char *magnet, const char *dir) { g_bt_err[0] = 0; bt_note("magnet", magnet, dir); return 0; }
int pp_bt_dl_start_torrent_file(const char *path, const char *dir)
{
    g_bt_err[0] = 0;
    FILE *f = fopen(path, "rb"); char buf[65536]; size_t n = f ? fread(buf, 1, sizeof buf, f) : 0; if (f) fclose(f);
    int ok = n > 10 && buf[0] == 'd';
    int info = 0; for (size_t i = 0; ok && i + 7 <= n && !info; ++i) info = !memcmp(buf + i, "4:infod", 7);
    if (!ok || !info) { snprintf(g_bt_err, sizeof g_bt_err, "the .torrent file could not be read"); bt_note("refused", path, dir); return -1; }
    bt_note("torrent", path, dir); return 1;
}
void pp_bt_dl_last_error(char *out, size_t cap) { snprintf(out, cap, "%s", g_bt_err); }
void pp_bt_dl_set_stream_pos(int slot, long long pos) { (void)slot; (void)pos; }
void pp_bt_dl_seed_pause(int on) { (void)on; }
int pp_bt_dl_range_ready(int slot, long long off, long long len) { (void)slot; (void)off; (void)len; return 0; }
