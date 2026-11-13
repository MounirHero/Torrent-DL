/*
 * pp_subtrans.c — v101.134: traduzione automatica dei sottotitoli.
 *
 * Endpoint: https://translate.googleapis.com/translate_a/single?client=gtx
 *   &sl=auto&tl=<lang>&dt=t&q=<urlencoded>   (JSON: [[["tr","orig",..],..]])
 * Worker thread: coda FIFO di testi da tradurre, cache FNV per testo.
 * Il draw chiede lookup(): se non pronto accoda e mostra l'originale;
 * i cue embedded vengono pre-richiesti alla decodifica (lookahead reale).
 */
#include "pp_subtrans.h"
#include "pp_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

extern int pp_db_setting_get_int(const char *key, int def);
extern void pp_log_write(const char*, const char*, const char*, ...);

/* indice enum settings -> codice ISO 639-1 */
static const char *const k_lang_codes[] = {
    "",     /* 0 OFF */
    "it",   /* 1 ITALIAN   */
    "en",   /* 2 ENGLISH   */
    "es",   /* 3 SPANISH   */
    "fr",   /* 4 FRENCH    */
    "de",   /* 5 GERMAN    */
    "pt",   /* 6 PORTUGUESE*/
    "nl",   /* 7 DUTCH     */
    "pl",   /* 8 POLISH    */
    "ru",   /* 9 RUSSIAN   */
    "uk",   /* 10 UKRAINIAN*/
    "el",   /* 11 GREEK    */
    "sv",   /* 12 SWEDISH  */
    "cs",   /* 13 CZECH    */
    "tr",   /* 14 TURKISH  */
    "ro",   /* 15 ROMANIAN */
    "hu",   /* 16 HUNGARIAN*/
};

const char *pp_subtrans_lang_code(void)
{
    int v = pp_db_setting_get_int("sub_trans", 0);
    if (v < 0 || v >= (int)(sizeof k_lang_codes / sizeof k_lang_codes[0]))
        v = 0;
    return k_lang_codes[v];
}

int pp_subtrans_enabled(void)
{
    return pp_subtrans_lang_code()[0] != 0;
}

/* ---------------------------------------------------------------- cache */
#define ST_CACHE_MAX  384
#define ST_TEXT_MAX   900
#define ST_QUEUE_MAX  96

typedef struct {
    unsigned long hash;
    char lang[4];
    char orig[ST_TEXT_MAX];
    char trans[ST_TEXT_MAX * 2];
} st_entry;

static st_entry  s_cache[ST_CACHE_MAX];
static char      s_queue[ST_QUEUE_MAX][ST_TEXT_MAX];
static int       s_q_head, s_q_tail;
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_cond = PTHREAD_COND_INITIALIZER;
static int       s_worker_on = 0;
static char      s_lang[4] = "";   /* lingua della cache/coda corrente */

static unsigned long st_hash(const char *s)
{
    unsigned long h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return h;
}

/* la lingua e' cambiata: cache e coda non sono piu' valide */
static void st_sync_lang_locked(void)
{
    const char *lc = pp_subtrans_lang_code();
    if (strcmp(s_lang, lc) != 0) {
        memset(s_cache, 0, sizeof s_cache);
        s_q_head = s_q_tail = 0;
        snprintf(s_lang, sizeof s_lang, "%s", lc);
    }
}

void pp_subtrans_reset(void)
{
    pthread_mutex_lock(&s_mtx);
    memset(s_cache, 0, sizeof s_cache);
    s_q_head = s_q_tail = 0;
    pthread_mutex_unlock(&s_mtx);
}

static int st_cache_get(const char *text, char *out, size_t cap)
{
    unsigned long h = st_hash(text);
    for (int i = 0; i < ST_CACHE_MAX; i++) {
        st_entry *e = &s_cache[i];
        if (e->hash == h && strcmp(e->orig, text) == 0) {
            snprintf(out, cap, "%s", e->trans);
            return 1;
        }
    }
    return 0;
}

static void st_cache_put(const char *text, const char *trans)
{
    unsigned long h = st_hash(text);
    /* cerca slot libero o stessa chiave; altrimenti sovrascrive a rotazione */
    static int rr = 0;
    int free_i = -1;
    for (int i = 0; i < ST_CACHE_MAX; i++) {
        if (s_cache[i].hash == h && strcmp(s_cache[i].orig, text) == 0) {
            free_i = i; break;
        }
        if (s_cache[i].hash == 0 && free_i < 0) free_i = i;
    }
    if (free_i < 0) { free_i = rr; rr = (rr + 1) % ST_CACHE_MAX; }
    st_entry *e = &s_cache[free_i];
    e->hash = h;
    snprintf(e->lang, sizeof e->lang, "%s", s_lang);
    snprintf(e->orig, sizeof e->orig, "%s", text);
    snprintf(e->trans, sizeof e->trans, "%s", trans);
}

/* ------------------------------------------------------------ url/parse */
static void st_urlencode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && o + 4 < cap; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else {
            snprintf(out + o, cap - o, "%%%02X", c);
            o += 3;
        }
    }
    out[o] = 0;
}

/* estrae e concatena i segmenti tradotti dal JSON gtx:
 * [[["seg1","orig1",..],["seg2","orig2",..]],..] */
static int st_parse_gtx(const char *js, char *out, size_t cap)
{
    size_t o = 0;
    const char *p = strstr(js, "[[[\"");
    if (!p) return 0;
    p += 2;   /* v7.11: sul '[' del primo segmento */
    while (*p == '[') {
        p++;
        if (*p != '"') break;
        p++;
        /* leggi una stringa JSON (escape minimi: \" \\ \/ \n \r \t \uXXXX) */
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) {
                p++;
                char c = *p;
                if (c == 'n') c = '\n';
                else if (c == 'r') c = '\r';
                else if (c == 't') c = '\t';
                if (c == 'u') {
                    /* \uXXXX -> UTF-8 */
                    unsigned v = 0;
                    for (int k = 0; k < 4 && p[1]; k++) {
                        char h = *++p;
                        v <<= 4;
                        if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
                    }
                    char u8[4]; int un = 0;
                    if (v < 0x80) u8[un++] = (char)v;
                    else if (v < 0x800) {
                        u8[un++] = (char)(0xC0 | (v >> 6));
                        u8[un++] = (char)(0x80 | (v & 0x3F));
                    } else {
                        u8[un++] = (char)(0xE0 | (v >> 12));
                        u8[un++] = (char)(0x80 | ((v >> 6) & 0x3F));
                        u8[un++] = (char)(0x80 | (v & 0x3F));
                    }
                    for (int k = 0; k < un && o + 1 < cap; k++) out[o++] = u8[k];
                    p++;
                    continue;
                }
                if (o + 1 < cap) out[o++] = c;
                p++;
                continue;
            }
            if (o + 1 < cap) out[o++] = *p;
            p++;
        }
        if (*p != '"') break;
        p++;
        /* v7.11: salta il resto del segmento ("originale", null, ...) fino alla sua ']' */
        int depth = 0, inq = 0;
        while (*p) {
            if (inq) {
                if (*p == '\\' && p[1]) { p += 2; continue; }
                if (*p == '"') inq = 0;
                p++;
                continue;
            }
            if (*p == '"') { inq = 1; p++; continue; }
            if (*p == '[') depth++;
            else if (*p == ']') { if (depth == 0) { p++; break; } depth--; }
            p++;
        }
        if (*p == ',') p++; /* prossimo segmento "[..." oppure fine del blocco "]" */
    }
    out[o] = 0;
    return o > 0;
}

/* v10.01: batch translation - up to ST_BATCH cues per HTTP request.
 * All cues are joined with '\n', sent in one &q=, response parsed per-line.
 * This cuts TLS round-trips from N to ceil(N/ST_BATCH), reducing latency by ~8x
 * (log #51: translate.googleapis.com averaged 4.5 s per cue = subtitles always late). */
#define ST_BATCH 8

static int st_urlencode_nl(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && o + 4 < cap; p++) {
        if (*p == '\n') { out[o++] = '%'; out[o++] = '0'; out[o++] = 'A'; }
        else if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
                 (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~')
            out[o++] = (char)*p;
        else { snprintf(out + o, 4, "%%%02X", *p); o += 3; }
    }
    out[o] = 0;
    return (int)o;
}

/* Parse multiple translated segments from a gtx batch response.
 * Response structure: [[["seg1","orig1",...],["seg2","orig2",...],...],...] */
__attribute__((unused)) static int st_parse_gtx_batch(const char *json, char (*out)[ST_TEXT_MAX], int n_out)
{
    int filled = 0;
    const char *p = json;
    /* outer array */
    while (*p && *p != '[') p++;
    if (!*p) return 0;
    p++; /* inner array of segments */
    while (*p && filled < n_out) {
        while (*p && *p != '[') { if (*p == ']' && *(p-1) != '[') goto done; p++; }
        if (!*p) break;
        p++; /* first element = translated text, a JSON string */
        while (*p == ' ') p++;
        if (*p != '"') { p++; continue; }
        p++;
        size_t o = 0;
        while (*p && *p != '"' && o + 4 < ST_TEXT_MAX) {
            if (*p == '\\' && *(p+1)) {
                if (*(p+1) == 'n') out[filled][o++] = '\n';
                else if (*(p+1) == '"') out[filled][o++] = '"';
                else out[filled][o++] = *(p+1);
                p += 2;
            } else out[filled][o++] = *p++;
        }
        out[filled][o] = 0;
        if (o > 0) filled++;
        while (*p && *p != ']') p++;
        if (*p) p++;
    }
done:
    return filled;
}

/* b47: the text of a JSON string at p (after its opening quote) appended to out, \uXXXX turned into UTF-8 (the old parser
 * copied "u0027" as it was); returns the position after the closing quote */
static const char *st_json_str(const char *p, char *out, size_t *o, size_t cap)
{
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            const char c = p[1];
            if (c == 'u' && p[2] && p[3] && p[4] && p[5]) {
                char hx[5] = {p[2], p[3], p[4], p[5], 0};
                unsigned v = (unsigned)strtoul(hx, NULL, 16);
                if (v < 0x80 && *o + 1 < cap) out[(*o)++] = (char)v;
                else if (v < 0x800 && *o + 2 < cap) { out[(*o)++] = (char)(0xC0 | (v >> 6)); out[(*o)++] = (char)(0x80 | (v & 0x3F)); }
                else if (*o + 3 < cap) { out[(*o)++] = (char)(0xE0 | (v >> 12)); out[(*o)++] = (char)(0x80 | ((v >> 6) & 0x3F)); out[(*o)++] = (char)(0x80 | (v & 0x3F)); }
                p += 6;
                continue;
            }
            if (*o + 1 < cap) out[(*o)++] = c == 'n' ? '\n' : c == 't' ? ' ' : c;
            p += 2;
            continue;
        }
        if (*o + 1 < cap) out[(*o)++] = *p;
        p++;
    }
    out[*o] = 0;
    return *p ? p + 1 : p;
}
/* every translated segment of a gtx answer ([[["seg","orig",...],...],...]) joined in order: Google splits by SENTENCE,
 * not by line, so the cues are recovered afterwards by the '\n' that separated them */
static int st_gtx_join(const char *json, char *out, size_t cap)
{
    size_t o = 0;
    const char *p = strstr(json, "[[[");
    if (!p) return 0;
    p += 2;
    while (*p == '[') {
        p++;
        while (*p == ' ') p++;
        if (*p == '"') p = st_json_str(p + 1, out, &o, cap);
        int depth = 1;   /* skip the rest of this segment */
        while (*p && depth > 0) {
            if (*p == '"') { size_t d = 0; static char sink[ST_TEXT_MAX]; p = st_json_str(p + 1, sink, &d, sizeof sink); continue; }
            if (*p == '[') depth++;
            else if (*p == ']') depth--;
            p++;
        }
        while (*p == ',' || *p == ' ') p++;
    }
    return o > 0;
}
static int st_split_lines(char *all, char (*out)[ST_TEXT_MAX], int n)
{
    int k = 0;
    char *s = all;
    while (k < n) {
        char *e = strchr(s, '\n');
        if (e) *e = 0;
        while (*s == ' ') s++;
        snprintf(out[k], ST_TEXT_MAX, "%s", s);
        size_t l = strlen(out[k]);
        while (l && out[k][l - 1] == ' ') out[k][--l] = 0;
        k++;
        if (!e) break;
        s = e + 1;
    }
    return k;
}
static int st_http_get(const char *url, pp_http_response *r)
{
    char err[96] = {0};
    memset(r, 0, sizeof *r);
    const int ok = pp_http_request("GET", url, NULL, NULL, r, err, sizeof err) == 1 && r->status == 200 && r->body;
    if (!ok) pp_log_write("subtrans", "http", "translate HTTP %d %s: %.60s", r->status, err, url);
    return ok;
}
/* b47: rewritten. The cues of a batch keep their own lines (a cue's inner line breaks become spaces, the cues are joined by
 * '\n' and split back by it); a batch that does not come back with the same number of lines is translated cue by cue
 * (before, Google's per-sentence segments were taken as cues: translations shifted onto the wrong lines). If
 * translate.googleapis.com refuses (429 after a while = the "it worked, then stopped"), the dict-chrome-ex endpoint
 * (clients5.google.com) is used. 1 ok. */
static int st_translate_batch(const char (*texts)[ST_TEXT_MAX], int n,
                              const char *lang, char (*out)[ST_TEXT_MAX])
{
    static char joined[ST_TEXT_MAX * ST_BATCH + 8];
    size_t jpos = 0;
    for (int i = 0; i < n; i++) {
        if (i) joined[jpos++] = '\n';
        for (const char *c = texts[i]; *c && jpos + 2 < sizeof joined; c++) joined[jpos++] = (*c == '\n' || *c == '\r') ? ' ' : *c;
    }
    joined[jpos] = 0;
    static char enc[ST_TEXT_MAX * ST_BATCH * 3 + 8];
    st_urlencode_nl(joined, enc, sizeof enc);
    static char url[ST_TEXT_MAX * ST_BATCH * 3 + 200];
    static char all[ST_TEXT_MAX * ST_BATCH * 2 + 8];
    all[0] = 0;
    pp_http_response r;
    int got = 0;
    snprintf(url, sizeof url, "https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=%s&dt=t&q=%s", lang, enc);
    if (st_http_get(url, &r)) {
        got = st_gtx_join(r.body, all, sizeof all);
        if (!got) pp_log_write("subtrans", "parse", "gtx answer not read: %.80s", r.body);
    }
    pp_http_response_free(&r);
    if (!got) {   /* the second endpoint: ["text"] or [["text","en"]] */
        snprintf(url, sizeof url, "https://clients5.google.com/translate_a/t?client=dict-chrome-ex&sl=auto&tl=%s&q=%s", lang, enc);
        if (st_http_get(url, &r)) {
            const char *p = strchr(r.body, '"');
            if (p) { size_t o = 0; st_json_str(p + 1, all, &o, sizeof all); got = o > 0; }
            if (got) pp_log_write("subtrans", "fallback", "translated through clients5 (%d cues)", n);
        }
        pp_http_response_free(&r);
    }
    if (!got) return 0;
    const int k = st_split_lines(all, out, n);
    if (k == n) return n;
    if (n == 1) { snprintf(out[0], ST_TEXT_MAX, "%s", all); return 1; }
    pp_log_write("subtrans", "batch", "%d cues came back as %d lines: one by one", n, k);
    int okn = 0;
    for (int i = 0; i < n; i++) {
        char one[1][ST_TEXT_MAX];
        if (st_translate_batch((const char (*)[ST_TEXT_MAX])texts + i, 1, lang, one) == 1) { snprintf(out[i], ST_TEXT_MAX, "%s", one[0]); okn++; }
        else out[i][0] = 0;
    }
    return okn > 0 ? n : 0;
}

/* --------------------------------------------------------------- worker */
static int s_fail_streak = 0;   /* b47: consecutive failed batches */
static void *st_worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&s_mtx);
        while (s_q_head == s_q_tail)
            pthread_cond_wait(&s_cond, &s_mtx);
        char text[ST_TEXT_MAX];
        snprintf(text, sizeof text, "%s", s_queue[s_q_head]);
        s_q_head = (s_q_head + 1) % ST_QUEUE_MAX;
        char lang[4];
        snprintf(lang, sizeof lang, "%s", s_lang);
        pthread_mutex_unlock(&s_mtx);

        if (!lang[0]) continue;

        /* v10.01: collect up to ST_BATCH pending cues (avoiding a 2nd lock per batch item) */
        char batch_in[ST_BATCH][ST_TEXT_MAX];
        int batch_n = 1;
        snprintf(batch_in[0], ST_TEXT_MAX, "%s", text);
        pthread_mutex_lock(&s_mtx);
        while (batch_n < ST_BATCH && s_q_head != s_q_tail) {
            snprintf(batch_in[batch_n++], ST_TEXT_MAX, "%s", s_queue[s_q_head]);
            s_q_head = (s_q_head + 1) % ST_QUEUE_MAX;
        }
        pthread_mutex_unlock(&s_mtx);

        char batch_out[ST_BATCH][ST_TEXT_MAX];
        memset(batch_out, 0, sizeof batch_out);
        const int got = st_translate_batch((const char (*)[ST_TEXT_MAX])batch_in, batch_n, lang, batch_out);
        if (got > 0) {
            pthread_mutex_lock(&s_mtx);
            st_sync_lang_locked();
            if (strcmp(s_lang, lang) == 0)
                for (int bi = 0; bi < got; bi++) if (batch_out[bi][0]) st_cache_put(batch_in[bi], batch_out[bi]);
            pthread_mutex_unlock(&s_mtx);
            s_fail_streak = 0;
        } else {
            /* b47: back off (1.5 s, 3, 6 ... 60 s): hammering a refusing server every 1.5 s kept it refusing */
            unsigned d = 1500u << (s_fail_streak < 5 ? s_fail_streak : 5);
            if (d > 60000u) d = 60000u;
            if (s_fail_streak < 16) s_fail_streak++;
            if (s_fail_streak == 3) pp_log_write("subtrans", "backoff", "translations failing - waiting longer between tries");
            usleep(d * 1000);
        }
    }
    return NULL;
}

static void st_worker_ensure(void)
{
    if (s_worker_on) return;
    s_worker_on = 1;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 2 * 1024 * 1024);   /* TLS handshake */
    if (pthread_create(&t, &at, st_worker, NULL) == 0)
        pthread_detach(t);
    else
        s_worker_on = 0;
    pthread_attr_destroy(&at);
}

/* ------------------------------------------------------------------ api */
void pp_subtrans_request(const char *text)
{
    if (!text || !text[0] || !pp_subtrans_enabled()) return;
    /* niente richieste per testo senza lettere (numeri, simboli) */
    int has_alpha = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++)
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p >= 0xC0) {
            has_alpha = 1; break;
        }
    if (!has_alpha) return;

    pthread_mutex_lock(&s_mtx);
    st_sync_lang_locked();
    char tmp[8];
    if (st_cache_get(text, tmp, sizeof tmp)) { pthread_mutex_unlock(&s_mtx); return; }
    /* gia' in coda? */
    for (int i = s_q_head; i != s_q_tail; i = (i + 1) % ST_QUEUE_MAX)
        if (strcmp(s_queue[i], text) == 0) { pthread_mutex_unlock(&s_mtx); return; }
    int next = (s_q_tail + 1) % ST_QUEUE_MAX;
    if (next != s_q_head) {
        snprintf(s_queue[s_q_tail], ST_TEXT_MAX, "%s", text);
        s_q_tail = next;
        pthread_cond_signal(&s_cond);
        st_worker_ensure();
    }
    pthread_mutex_unlock(&s_mtx);
}

int pp_subtrans_lookup(const char *text, char *out, size_t cap)
{
    if (!text || !text[0] || !out || cap < 2 || !pp_subtrans_enabled())
        return 0;
    int ok;
    pthread_mutex_lock(&s_mtx);
    st_sync_lang_locked();
    ok = st_cache_get(text, out, cap);
    pthread_mutex_unlock(&s_mtx);
    if (!ok) pp_subtrans_request(text);
    return ok;
}
