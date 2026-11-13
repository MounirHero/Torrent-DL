#include "pp_epg.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <zlib.h>

#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/dict.h>

#define PP_EPG_CFG      "/data/ps_play/epg.txt"
#define PP_EPG_MAX_PROG 50000 /* v9.00: was 12000 - national guides lost their last channels */
#define PP_EPG_TITLE    80
#define PP_EPG_CHANID   64
#define PP_EPG_DL_CAP   (48 * 1024 * 1024)   /* v9.00: was 24 MB */
#define PP_EPG_PLAIN_CAP (160u * 1024u * 1024u) /* v9.00: unpacked guide */
extern void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); /* v9.00 */
#define PP_EPG_PAST     (2 * 3600)
#define PP_EPG_FUTURE   (48 * 3600)

typedef struct {
    char   channel[PP_EPG_CHANID];   /* gia' normalizzato */
    time_t start;
    time_t stop;
    char   title[PP_EPG_TITLE];
} pp_epg_prog;

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pp_epg_prog *g_prog;
static int g_count;
static int g_status;
static int g_busy;
static char g_msg[160] = "NO EPG SOURCE";
static char g_url[768];

/* ------------------------------------------------------------------ */
/* utilita'                                                            */
/* ------------------------------------------------------------------ */

/*
 * Chiave di confronto fra tvg-id e id XMLTV.
 *
 * Lo stesso canale nella pratica si presenta come "Rai1.it" nell'XMLTV,
 * "Rai 1 HD" nel tvg-id e "RAI 1" nel nome: senza normalizzare non si
 * abbinerebbe quasi nulla. Tre passaggi:
 *   1. via il suffisso di dominio finale (".it", ".uk", ".de")
 *   2. minuscole e solo lettere e cifre
 *   3. via il suffisso di qualita' finale (hd, fhd, uhd, 4k, sd)
 */
static void norm_key(const char *in, char *out, int cap)
{
    char raw[160];
    int o = 0, n;

    out[0] = 0;
    if (!in || !in[0] || cap < 2)
        return;

    snprintf(raw, sizeof(raw), "%s", in);

    {
        char *dot = strrchr(raw, '.');
        if (dot) {
            int len = (int)strlen(dot + 1);
            int alpha = 1, i;
            for (i = 1; dot[i]; i++)
                if (!((dot[i] >= 'a' && dot[i] <= 'z') ||
                      (dot[i] >= 'A' && dot[i] <= 'Z')))
                    alpha = 0;
            if (alpha && len >= 2 && len <= 3)
                *dot = 0;
        }
    }

    for (n = 0; raw[n] && o < cap - 1; n++) {
        char c = raw[n];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out[o++] = c;
    }
    out[o] = 0;

    {
        static const char *qual[] = { "fhd", "uhd", "hd", "sd", "4k", 0 };
        int i;
        for (i = 0; qual[i]; i++) {
            int ql = (int)strlen(qual[i]);
            int ol = (int)strlen(out);
            /* solo se resta qualcosa: "hd" da solo non e' un canale */
            if (ol > ql + 1 && strcmp(out + ol - ql, qual[i]) == 0) {
                out[ol - ql] = 0;
                break;
            }
        }
    }
}

static void set_msg(int status, const char *msg)
{
    if (msg) /* v9.00: every step and error in the log ("epg") */
        pp_log_write("epg", "status", "%s%s", status == 3 ? "ERROR: " : "", msg);
    pthread_mutex_lock(&g_mtx);
    g_status = status;
    if (msg)
        snprintf(g_msg, sizeof(g_msg), "%s", msg);
    pthread_mutex_unlock(&g_mtx);
}

/* "20240823183000 +0200" -> time_t UTC. Il fuso e' opzionale. */
static time_t xmltv_time(const char *s)
{
    int y, mo, d, h, mi, se;
    long off = 0;
    struct tm tm;
    time_t base;
    int n;

    if (!s || strlen(s) < 12)
        return 0;

    y = mo = d = h = mi = se = 0;
    n = sscanf(s, "%4d%2d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi, &se);
    if (n < 5)
        return 0;

    {
        const char *sign = strchr(s, '+');
        if (!sign)
            sign = strchr(s + 8, '-');
        if (sign && strlen(sign) >= 5) {
            int oh = (sign[1] - '0') * 10 + (sign[2] - '0');
            int om = (sign[3] - '0') * 10 + (sign[4] - '0');
            off = oh * 3600 + om * 60;
            if (*sign == '-')
                off = -off;
        }
    }

    memset(&tm, 0, sizeof(tm));
    tm.tm_year = y - 1900;
    tm.tm_mon  = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min  = mi;
    tm.tm_sec  = se;

    /* timegm non e' garantita ovunque: si usa mktime e si corregge con la
     * differenza fra ora locale e UTC calcolata una volta sola. */
    base = mktime(&tm);
    if (base == (time_t)-1)
        return 0;
    {
        static long local_off;
        static int have_off;
        if (!have_off) {
            time_t t = time(NULL);
            struct tm g, l;
            gmtime_r(&t, &g);
            localtime_r(&t, &l);
            local_off = (long)(mktime(&l) - mktime(&g));
            have_off = 1;
        }
        base += local_off;
    }
    return base - off;
}

/* Decodifica le entita' XML piu' comuni nei titoli. */
static void xml_unescape(char *s)
{
    char *r = s, *w = s;

    while (*r) {
        if (*r == '&') {
            if (strncmp(r, "&amp;", 5) == 0)       { *w++ = '&'; r += 5; continue; }
            if (strncmp(r, "&lt;", 4) == 0)        { *w++ = '<'; r += 4; continue; }
            if (strncmp(r, "&gt;", 4) == 0)        { *w++ = '>'; r += 4; continue; }
            if (strncmp(r, "&quot;", 6) == 0)      { *w++ = '"'; r += 6; continue; }
            if (strncmp(r, "&apos;", 6) == 0)      { *w++ = '\''; r += 6; continue; }
            if (strncmp(r, "&#39;", 5) == 0)       { *w++ = '\''; r += 5; continue; }
        }
        *w++ = *r++;
    }
    *w = 0;
}

static void to_upper_ascii(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 32);
}

/* Valore di attr="..." dentro un tag. */
static void tag_attr(const char *tag, const char *name, char *out, int cap)
{
    char pat[32];
    const char *p, *e;
    int n;

    out[0] = 0;
    snprintf(pat, sizeof(pat), "%s=\"", name);
    p = strstr(tag, pat);
    if (!p)
        return;
    p += strlen(pat);
    e = strchr(p, '"');
    if (!e)
        return;
    n = (int)(e - p);
    if (n >= cap)
        n = cap - 1;
    memcpy(out, p, (size_t)n);
    out[n] = 0;
}

/* ------------------------------------------------------------------ */
/* download                                                            */
/* ------------------------------------------------------------------ */

static int http_get(const char *url, char *out, int cap)
{
    AVIOContext *ctx = NULL;
    AVDictionary *opts = NULL;
    int total = 0;
    int rc;

    av_dict_set(&opts, "timeout", "20000000", 0);
    av_dict_set(&opts, "rw_timeout", "20000000", 0);
    av_dict_set(&opts, "tls_verify", "0", 0);
    av_dict_set(&opts, "user_agent", "PSPlay/2.5", 0);

    rc = avio_open2(&ctx, url, AVIO_FLAG_READ, NULL, &opts);
    av_dict_free(&opts);
    if (rc < 0)
        return -1;

    while (total < cap - 1) {
        int want = cap - 1 - total;
        int r;
        if (want > 65536)
            want = 65536;
        r = avio_read(ctx, (unsigned char *)out + total, want);
        if (r <= 0)
            break;
        total += r;
    }
    out[total] = 0;
    avio_close(ctx);
    return total;
}

/*
 * Molti provider servono l'EPG come .xml.gz. windowBits 15+32 lascia a zlib
 * il riconoscimento automatico fra gzip e zlib grezzo.
 */
static char *gunzip(const char *in, int in_len, int *out_len) /* v9.00: the buffer grows as needed */
{
    z_stream zs;
    size_t cap = (size_t)in_len * 8;
    char *out;
    int rc;

    if (cap < (4u << 20))
        cap = 4u << 20;
    if (cap > PP_EPG_PLAIN_CAP)
        cap = PP_EPG_PLAIN_CAP;
    out = malloc(cap + 1);
    if (!out)
        return NULL;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 15 + 32) != Z_OK) {
        free(out);
        return NULL;
    }
    zs.next_in = (Bytef *)(uintptr_t)in;
    zs.avail_in = (uInt)in_len;
    for (int guard = 0; guard < 100000; guard++) {
        zs.next_out = (Bytef *)out + zs.total_out;
        zs.avail_out = (uInt)(cap - zs.total_out);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_STREAM_END)
            break;
        if (rc != Z_OK && rc != Z_BUF_ERROR) {
            pp_log_write("epg", "gunzip", "inflate error %d after %lu bytes", rc, (unsigned long)zs.total_out);
            if (zs.total_out > 0)
                break; /* keep what was unpacked */
            inflateEnd(&zs);
            free(out);
            return NULL;
        }
        if (zs.avail_out != 0 && zs.avail_in == 0) {
            pp_log_write("epg", "gunzip", "the download ends before the end of the archive: %lu bytes kept", (unsigned long)zs.total_out);
            break; /* truncated download: keep what we have */
        }
        if (zs.avail_out == 0) {
            if (cap >= PP_EPG_PLAIN_CAP) {
                pp_log_write("epg", "gunzip", "guide over %u MB: the first %u MB are used", PP_EPG_PLAIN_CAP >> 20, PP_EPG_PLAIN_CAP >> 20);
                break;
            }
            size_t ncap = cap * 2;
            if (ncap > PP_EPG_PLAIN_CAP)
                ncap = PP_EPG_PLAIN_CAP;
            char *grown = realloc(out, ncap + 1);
            if (!grown) {
                pp_log_write("epg", "gunzip", "no memory to unpack beyond %lu MB: that part is used", (unsigned long)(cap >> 20));
                break;
            }
            out = grown;
            cap = ncap;
        }
    }
    *out_len = (int)zs.total_out;
    inflateEnd(&zs);
    out[*out_len] = 0;
    return out;
}

/* ------------------------------------------------------------------ */
/* parsing                                                             */
/* ------------------------------------------------------------------ */

static int parse_xmltv(const char *xml)
{
    const char *p = xml;
    pp_epg_prog *arr;
    int n = 0;
    time_t now = time(NULL);
    time_t lo = now - PP_EPG_PAST;
    time_t hi = now + PP_EPG_FUTURE;

    arr = calloc(PP_EPG_MAX_PROG, sizeof(pp_epg_prog));
    if (!arr)
        return -1;

    while (n < PP_EPG_MAX_PROG && (p = strstr(p, "<programme")) != NULL) {
        const char *tag_end = strchr(p, '>');
        const char *close = strstr(p, "</programme>");
        char attrs[512];
        char start[40], stop[40], chan[128];
        time_t ts, te;
        int alen;

        if (!tag_end)
            break;
        alen = (int)(tag_end - p);
        if (alen >= (int)sizeof(attrs))
            alen = (int)sizeof(attrs) - 1;
        memcpy(attrs, p, (size_t)alen);
        attrs[alen] = 0;

        tag_attr(attrs, "start", start, sizeof(start));
        tag_attr(attrs, "stop", stop, sizeof(stop));
        tag_attr(attrs, "channel", chan, sizeof(chan));

        ts = xmltv_time(start);
        te = xmltv_time(stop);

        /* Fuori finestra: si salta senza allocare nulla. Un XMLTV di due
         * settimane occuperebbe altrimenti decine di MB. */
        if (ts && te && te >= lo && ts <= hi && chan[0]) {
            const char *t = strstr(tag_end, "<title");
            if (t && (!close || t < close)) {
                const char *tv = strchr(t, '>');
                const char *tend = tv ? strstr(tv, "</title>") : NULL;
                if (tv && tend) {
                    int len = (int)(tend - tv - 1);
                    if (len > 0) {
                        if (len >= PP_EPG_TITLE)
                            len = PP_EPG_TITLE - 1;
                        memcpy(arr[n].title, tv + 1, (size_t)len);
                        arr[n].title[len] = 0;
                        xml_unescape(arr[n].title);
                        to_upper_ascii(arr[n].title);
                        norm_key(chan, arr[n].channel, PP_EPG_CHANID);
                        arr[n].start = ts;
                        arr[n].stop = te;
                        if (arr[n].channel[0] && arr[n].title[0])
                            n++;
                    }
                }
            }
        }

        p = close ? close + 12 : tag_end + 1;
    }

    pthread_mutex_lock(&g_mtx);
    if (g_prog)
        free(g_prog);
    g_prog = arr;
    g_count = n;
    pthread_mutex_unlock(&g_mtx);
    return n;
}

static void *worker(void *arg)
{
    char url[768];
    char *dl;
    int len;

    (void)arg;

    pthread_mutex_lock(&g_mtx);
    snprintf(url, sizeof(url), "%s", g_url);
    pthread_mutex_unlock(&g_mtx);

    if (!url[0]) {
        set_msg(3, "NO EPG SOURCE");
        goto done;
    }

    { /* v9.00: which guide (host only: Xtream guides carry the account in the address) */
        char host[160] = {0};
        const char *h = strstr(url, "://");
        snprintf(host, sizeof host, "%s", h ? h + 3 : url);
        host[strcspn(host, "/?")] = 0;
        pp_log_write("epg", "worker", "guide from %s", host);
    }
    time_t t0 = time(NULL);
    set_msg(1, "DOWNLOADING GUIDE");

    dl = malloc(PP_EPG_DL_CAP);
    if (!dl) {
        set_msg(3, "OUT OF MEMORY");
        goto done;
    }

    len = http_get(url, dl, PP_EPG_DL_CAP);
    pp_log_write("epg", "worker", "downloaded %d bytes%s", len, len >= PP_EPG_DL_CAP - 1 ? " (cut at 48 MB)" : "");
    if (len <= 0) {
        free(dl);
        set_msg(3, "GUIDE DOWNLOAD FAILED");
        goto done;
    }

    /* gzip: 1f 8b. Alcuni server lo servono anche senza estensione .gz. */
    if (len > 2 && (unsigned char)dl[0] == 0x1f && (unsigned char)dl[1] == 0x8b) {
        int ulen = 0;
        char *plain;
        set_msg(1, "DECOMPRESSING GUIDE");
        plain = gunzip(dl, len, &ulen);
        free(dl);
        if (!plain || ulen <= 0) {
            if (plain)
                free(plain);
            set_msg(3, "GUIDE IS NOT VALID GZIP");
            goto done;
        }
        dl = plain;
        len = ulen;
        pp_log_write("epg", "worker", "unpacked to %d bytes", len);
    }

    set_msg(1, "READING GUIDE");
    {
        int n = parse_xmltv(dl);
        free(dl);
        if (n < 0) {
            set_msg(3, "OUT OF MEMORY");
        } else if (n == 0) {
            set_msg(3, "NO PROGRAMMES IN RANGE");
        } else {
            char m[96];
            snprintf(m, sizeof(m), "%d PROGRAMMES LOADED", n);
            pp_log_write("epg", "worker", "%d programmes in the window (cap %d), %ld s", n, PP_EPG_MAX_PROG, (long)(time(NULL) - t0));
            set_msg(2, m);
        }
    }

done:
    pthread_mutex_lock(&g_mtx);
    g_busy = 0;
    pthread_mutex_unlock(&g_mtx);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* api                                                                 */
/* ------------------------------------------------------------------ */

void pp_epg_load_config(void)
{
    FILE *fp = fopen(PP_EPG_CFG, "r");
    char line[768];

    if (!fp)
        return;
    if (fgets(line, sizeof(line), fp)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl)
            *nl = 0;
        pthread_mutex_lock(&g_mtx);
        snprintf(g_url, sizeof(g_url), "%s", line);
        pthread_mutex_unlock(&g_mtx);
    }
    fclose(fp);
}

void pp_epg_set_url(const char *url)
{
    FILE *fp;

    pthread_mutex_lock(&g_mtx);
    snprintf(g_url, sizeof(g_url), "%s", url ? url : "");
    pthread_mutex_unlock(&g_mtx);

    mkdir("/data", 0777);
    mkdir("/data/ps_play", 0777);
    fp = fopen(PP_EPG_CFG, "w");
    if (fp) {
        fprintf(fp, "%s\n", url ? url : "");
        fclose(fp);
    }
}

const char *pp_epg_get_url(void)
{
    return g_url;
}

int pp_epg_status(void)
{
    int s;
    pthread_mutex_lock(&g_mtx);
    s = g_status;
    pthread_mutex_unlock(&g_mtx);
    return s;
}

void pp_epg_message(char *out, int cap)
{
    if (!out || cap < 2)
        return;
    pthread_mutex_lock(&g_mtx);
    snprintf(out, (size_t)cap, "%s", g_msg);
    pthread_mutex_unlock(&g_mtx);
}

int pp_epg_programme_count(void)
{
    int n;
    pthread_mutex_lock(&g_mtx);
    n = g_count;
    pthread_mutex_unlock(&g_mtx);
    return n;
}

int pp_epg_refresh(void)
{
    pthread_t t;

    pthread_mutex_lock(&g_mtx);
    if (g_busy) {
        pthread_mutex_unlock(&g_mtx);
        return -1;
    }
    if (!g_url[0]) {
        g_status = 3;
        snprintf(g_msg, sizeof(g_msg), "NO EPG SOURCE - SET A URL FIRST");
        pthread_mutex_unlock(&g_mtx);
        return -1;
    }
    g_busy = 1;
    g_status = 1;
    snprintf(g_msg, sizeof(g_msg), "STARTING");
    pthread_mutex_unlock(&g_mtx);

    if (pthread_create(&t, NULL, worker, NULL) != 0) {
        pthread_mutex_lock(&g_mtx);
        g_busy = 0;
        g_status = 3;
        snprintf(g_msg, sizeof(g_msg), "THREAD FAILED");
        pthread_mutex_unlock(&g_mtx);
        return -1;
    }
    pthread_detach(t);
    return 0;
}

int pp_epg_now_next(const char *tvg_id, const char *channel_name,
                    char *now_title, int now_cap,
                    char *next_title, int next_cap,
                    int *progress_pct, int *mins_left)
{
    char key_id[PP_EPG_CHANID];
    char key_nm[PP_EPG_CHANID];
    time_t now = time(NULL);
    int i, found = 0;
    time_t best_next = 0;

    if (now_title && now_cap > 0)  now_title[0] = 0;
    if (next_title && next_cap > 0) next_title[0] = 0;
    if (progress_pct) *progress_pct = -1;
    if (mins_left)    *mins_left = -1;

    norm_key(tvg_id, key_id, sizeof(key_id));
    norm_key(channel_name, key_nm, sizeof(key_nm));
    if (!key_id[0] && !key_nm[0])
        return 0;

    pthread_mutex_lock(&g_mtx);
    if (!g_prog || g_count <= 0) {
        pthread_mutex_unlock(&g_mtx);
        return 0;
    }

    for (i = 0; i < g_count; i++) {
        const pp_epg_prog *e = &g_prog[i];
        int match = (key_id[0] && strcmp(e->channel, key_id) == 0) ||
                    (key_nm[0] && strcmp(e->channel, key_nm) == 0);
        if (!match)
            continue;

        if (e->start <= now && now < e->stop) {
            if (now_title && now_cap > 0)
                snprintf(now_title, (size_t)now_cap, "%s", e->title);
            if (progress_pct && e->stop > e->start)
                *progress_pct = (int)((now - e->start) * 100 /
                                      (e->stop - e->start));
            if (mins_left)
                *mins_left = (int)((e->stop - now) / 60);
            found = 1;
        } else if (e->start > now && (!best_next || e->start < best_next)) {
            best_next = e->start;
            if (next_title && next_cap > 0)
                snprintf(next_title, (size_t)next_cap, "%s", e->title);
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return found;
}

/* v8.17: programmes of a channel in a time window (TV guide grid) */
int pp_epg_schedule(const char *tvg_id, const char *channel_name, long from, long to,
                    pp_epg_slot *out, int max)
{
    char key_id[PP_EPG_CHANID], key_nm[PP_EPG_CHANID];
    int n = 0;
    norm_key(tvg_id, key_id, sizeof(key_id));
    norm_key(channel_name, key_nm, sizeof(key_nm));
    if ((!key_id[0] && !key_nm[0]) || !out || max <= 0) return 0;
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; g_prog && i < g_count && n < max; i++) {
        const pp_epg_prog *e = &g_prog[i];
        if (!((key_id[0] && strcmp(e->channel, key_id) == 0) || (key_nm[0] && strcmp(e->channel, key_nm) == 0)))
            continue;
        if ((long)e->stop <= from || (long)e->start >= to) continue;
        out[n].start = (long)e->start; out[n].stop = (long)e->stop;
        snprintf(out[n].title, sizeof(out[n].title), "%s", e->title);
        n++;
    }
    pthread_mutex_unlock(&g_mtx);
    for (int i = 1; i < n; i++) { /* insertion sort by start (few items) */
        pp_epg_slot t = out[i]; int j = i - 1;
        while (j >= 0 && out[j].start > t.start) { out[j + 1] = out[j]; j--; }
        out[j + 1] = t;
    }
    return n;
}
