/* ptdld_cloud - Torrent & DL's cloud accounts (debrid services).
 * Copyright (C) 2026 InsideMatrixDev
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What a connected service does here:
 *  - torrents (magnets, .torrent files, links to them) go to the service first: it downloads them on its own servers,
 *    then gives each file as a direct link, and the files come down to the PS5 like any link (several connections
 *    each). A torrent the service cannot take, or that stays at 0% for 15 minutes, goes back to the torrent engine.
 *  - links to file hosters (the pages a download has to be "resolved" from) are unlocked by the service first.
 *  - search results the service already has are marked: they are ready at once.
 *  - its cloud can be browsed (Settings > a service > Your files), and anything in it downloaded.
 * Sign-in: Real-Debrid and AllDebrid give a code; the PS5 shows it with a QR that opens the service's page for it, and
 * the service hands back a token once the user approves. The others take an API key or token from the user's account
 * page: the QR opens the web panel on the phone, where it is pasted. Tokens stay in accounts.txt (0600), never shown.
 *
 * Control port (one command per connection, lines, then "." where it is a list):
 *   ACCTS                         id \t name \t state \t user \t premium_until \t on \t kind \t note \t login, then "."
 *                                 state: none ok expired error; kind: code key; login: what a sign-in in progress shows
 *   ACCLOGIN \t <id>              CODE \t <code> \t <url to type it at> \t <url for the QR> \t <seconds> | KEY \t <key page>
 *   ACCLSTAT \t <id>              WAIT \t <seconds left> | OK \t <user> | ERR \t <why> | NONE
 *   ACCKEY \t <id> \t <key>       OK \t <user> | ERR \t <why>   (checked with the service before it is kept)
 *   ACCOFF \t <id>                signs out (the token is forgotten)
 *   ACCUSE \t <id> \t <0|1>       used for downloads or not
 *   CLOUD \t <id> \t <parent>     a folder of the service's cloud: kind(d|f) \t item \t size \t pct \t status \t name, "."
 *   CLOUDGET \t <id> \t <d|f> \t <item> \t <folder> \t <paused>   OK <files queued> | ERR <why>
 *   CJOBS                         jid \t service \t phase \t pct \t size \t kbps \t name \t err \t folder, then "."
 *                                 phase: 0 sending, 1 in the cloud, 2 getting the links, 3 sent, 4 moved to the
 *                                 torrent engine, 5 failed
 *   CJOB \t <verb> \t <jid>       remove | torrent (download it with the torrent engine instead) | retry */
#include "ptdld_cloud.h"
#include "cJSON.h"
#include "pp_bt_download.h"
#include "pp_dl_engine.h"
#include <curl/curl.h>
#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef PPDL_DIR
#define PPDL_DIR "/data/ptdl/ptdld"
#endif
#define CL_ACCTS PPDL_DIR "/accounts.txt"
#define CL_JOBS_FILE PPDL_DIR "/cloud_jobs.txt"
#define CL_AGENT "TorrentDL"
#define CL_RD_CLIENT "X245A4XAIBGVM" /* Real-Debrid's client id for open-source apps (device sign-in) */

void ppdl_log(const char *fmt, ...);
int pp_mkdir_p(const char *path);

/* ------------------------------------------------------------------ the services */
enum { RD, AD, PM, TB, DL, OC, PIO, CL_N };
typedef struct
{
    const char *id, *name, *base, *key_page;
    int code_login; /* a code on the PS5 (1), or a key pasted in the web panel (0) */
    int can_cache;  /* tells which torrents it already has */
    int can_unlock; /* unlocks a hoster's link straight away */
} cl_def;
static const cl_def k_def[CL_N] = {
    {"rd", "Real-Debrid", "https://api.real-debrid.com", "https://real-debrid.com/apitoken", 1, 0, 1},
    {"ad", "AllDebrid", "https://api.alldebrid.com", "https://alldebrid.com/apikeys/", 1, 0, 1},
    {"pm", "Premiumize", "https://www.premiumize.me/api", "https://www.premiumize.me/account", 0, 1, 1},
    {"tb", "TorBox", "https://api.torbox.app/v1/api", "https://torbox.app/settings", 0, 1, 0},
    {"dl", "Debrid-Link", "https://debrid-link.com/api/v2", "https://debrid-link.com/webapp/apikey", 0, 1, 1},
    {"oc", "Offcloud", "https://offcloud.com/api", "https://offcloud.com/#/account", 0, 1, 0},
    {"pio", "put.io", "https://api.put.io/v2", "https://app.put.io/settings/account/oauth/apps", 0, 0, 0},
};
static char g_base[CL_N][256]; /* the address used: the service's, or PTDL_CLOUD_<ID> (tests on a PC) */

typedef struct
{
    int on;                                 /* used for downloads */
    char token[512];                        /* the API key, or the access token (Real-Debrid) */
    char refresh[256], cid[128], csec[128]; /* Real-Debrid's device sign-in: what renews the token */
    long long exp;                          /* when the token runs out (Real-Debrid), 0 = never */
    char user[96];
    long long premium; /* premium until (unix time); 0 = not known, -1 = not premium */
    int state;         /* 0 none, 1 ok, 2 not premium, 3 the key or token was refused */
    char note[160];
    long long checked;
    /* a sign-in in progress */
    int login; /* 0 none, 1 waiting for the code to be approved, 2 waiting for the key from the web panel */
    char dev[256], ucode[48], vurl[300], qurl[400], check[128];
    long long login_until, next_poll;
    int interval;
    char login_err[160];
} cl_acct;
static cl_acct g_acc[CL_N];
static pthread_mutex_t g_cx = PTHREAD_MUTEX_INITIALIZER;
static int g_opt_tr = 1, g_opt_links = 1;

/* ------------------------------------------------------------------ cloud jobs: torrents the cloud is downloading */
#define CL_JOBS 32
typedef struct
{
    int used, id, prov, phase, pct, paused;
    char remote[96], name[256], src[2048], tfile[300], dir[256], err[200];
    long long size, added, changed;
    float kbps;
    int files, idle_polls;
} cl_job;
static cl_job g_job[CL_JOBS];
static int g_job_seq = 1;
static volatile int g_kick; /* a new job: the worker sends it at once, not on its next 5-second round */

static int prov_of(const char *id)
{
    for (int i = 0; i < CL_N; ++i)
        if (id && !strcmp(id, k_def[i].id)) return i;
    return -1;
}
static int active(int p) { return g_acc[p].on && g_acc[p].token[0] && g_acc[p].state != 3; }

/* ------------------------------------------------------------------ HTTP */
typedef struct { char *p; size_t n; } hbuf;
static size_t hb_write(void *ptr, size_t sz, size_t nm, void *ud)
{
    hbuf *b = ud; const size_t k = sz * nm;
    if (b->n + k > (8u << 20)) return 0;
    char *q = realloc(b->p, b->n + k + 1);
    if (!q) return 0;
    b->p = q; memcpy(b->p + b->n, ptr, k); b->n += k; b->p[b->n] = 0;
    return k;
}
/* method "GET", "POST" (form body), "JSON" (POST, JSON body), "MIME" (POST, multipart: body is k=v&k=v, decoded),
 * "DELETE". bearer: the Authorization: Bearer value, or NULL. Returns the HTTP status (-1: no answer); *out = the body. */
static long http(const char *method, const char *url, const char *bearer, const char *body, char **out)
{
    *out = NULL;
    CURL *c = curl_easy_init();
    if (!c) return -1;
    hbuf b = {0};
    struct curl_slist *h = NULL;
    curl_mime *mime = NULL;
    char ah[700];
    if (bearer && *bearer) { snprintf(ah, sizeof ah, "Authorization: Bearer %s", bearer); h = curl_slist_append(h, ah); }
    h = curl_slist_append(h, "Accept: application/json");
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, hb_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "TorrentDL/1.0 (PlayStation 5)");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (!strcmp(method, "POST")) curl_easy_setopt(c, CURLOPT_POSTFIELDS, body ? body : "");
    else if (!strcmp(method, "JSON"))
    {
        h = curl_slist_append(h, "Content-Type: application/json");
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body ? body : "{}");
    }
    else if (!strcmp(method, "DELETE")) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "DELETE");
    else if (!strcmp(method, "MIME"))
    {   /* k=v&k=v, values percent-encoded */
        mime = curl_mime_init(c);
        char tmp[4096]; snprintf(tmp, sizeof tmp, "%s", body ? body : "");
        for (char *s = tmp, *e; s && *s; s = e)
        {
            e = strchr(s, '&'); if (e) *e++ = 0;
            char *eq = strchr(s, '='); if (!eq) continue;
            *eq = 0;
            int ol = 0; char *v = curl_easy_unescape(c, eq + 1, 0, &ol);
            curl_mimepart *part = curl_mime_addpart(mime);
            curl_mime_name(part, s);
            curl_mime_data(part, v ? v : "", CURL_ZERO_TERMINATED);
            curl_free(v);
        }
        curl_easy_setopt(c, CURLOPT_MIMEPOST, mime);
    }
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    const CURLcode rc = curl_easy_perform(c);
    long code = -1;
    if (rc == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h);
    if (mime) curl_mime_free(mime);
    curl_easy_cleanup(c);
    if (code < 0) { free(b.p); return -1; }
    *out = b.p ? b.p : calloc(1, 1);
    return code;
}
static void enc(const char *s, char *out, size_t cap)
{
    static const char *hx = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && o + 4 < cap; ++p)
    {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') out[o++] = (char)*p;
        else { out[o++] = '%'; out[o++] = hx[*p >> 4]; out[o++] = hx[*p & 15]; }
    }
    out[o] = 0;
}
/* a JSON answer: parsed, or NULL */
static cJSON *call(int p, const char *method, const char *path, const char *body, long *code_out)
{
    char url[3000], tok[512];
    pthread_mutex_lock(&g_cx); snprintf(tok, sizeof tok, "%s", g_acc[p].token); pthread_mutex_unlock(&g_cx);
    if (!strncmp(path, "http", 4)) snprintf(url, sizeof url, "%s", path);
    else snprintf(url, sizeof url, "%s%s", g_base[p], path);
    /* Offcloud wants its key in the query; the others take the Bearer header */
    if (p == OC && tok[0]) { size_t l = strlen(url); snprintf(url + l, sizeof url - l, "%skey=%s", strchr(url, '?') ? "&" : "?", tok); }
    char *out = NULL;
    const long code = http(method, url, p == OC ? NULL : tok, body, &out);
    if (code_out) *code_out = code;
    cJSON *j = out ? cJSON_Parse(out) : NULL;
    if (!j && out && code >= 200 && code < 300 && out[0] == '"')
    {   /* a bare string (TorBox's requestdl in some forms) */
        j = cJSON_CreateString(out);
    }
    free(out);
    return j;
}
static const char *js(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
static double jn(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
    if (cJSON_IsNumber(v)) return v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring) return atof(v->valuestring);
    if (cJSON_IsBool(v)) return cJSON_IsTrue(v) ? 1 : 0;
    return 0;
}
static int jb(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
    return cJSON_IsTrue(v) || (cJSON_IsNumber(v) && v->valuedouble != 0) || (cJSON_IsString(v) && v->valuestring && (!strcmp(v->valuestring, "true") || !strcmp(v->valuestring, "1")));
}
static const cJSON *jo(const cJSON *o, const char *k) { return o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL; }
/* an id that is a number or a string, as text */
static void jid(const cJSON *o, const char *k, char *out, size_t cap)
{
    const cJSON *v = jo(o, k);
    if (cJSON_IsNumber(v)) snprintf(out, cap, "%.0f", v->valuedouble);
    else snprintf(out, cap, "%s", cJSON_IsString(v) && v->valuestring ? v->valuestring : "");
}
/* 2026-03-01T10:00:00(.000Z) -> unix time, 0 when it is not a date */
static long long iso_time(const char *s)
{
    int y, mo, d, h = 0, mi = 0, se = 0;
    if (!s || sscanf(s, "%d-%d-%d%*c%d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 3 || y < 1970) return 0;
    static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (mo < 1 || mo > 12) return 0;
    long long days = (long long)(y - 1970) * 365 + (y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400 + cum[mo - 1] + d - 1;
    if (mo > 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) days++;
    return days * 86400 + h * 3600 + mi * 60 + se;
}

/* ------------------------------------------------------------------ keeping the accounts */
static void acc_save(void)
{   /* under g_cx */
    pp_mkdir_p(PPDL_DIR);
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.new", CL_ACCTS);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    for (int i = 0; i < CL_N; ++i)
    {
        const cl_acct *a = &g_acc[i];
        if (!a->token[0]) continue;
        fprintf(f, "%s|%d|%s|%s|%s|%s|%lld|%s|%lld|%d\n", k_def[i].id, a->on, a->token, a->refresh, a->cid, a->csec, a->exp, a->user, a->premium, a->state);
    }
    fclose(f);
    chmod(tmp, 0600);
    rename(tmp, CL_ACCTS);
}
static void acc_load(void)
{
    FILE *f = fopen(CL_ACCTS, "rb");
    if (!f) return;
    char ln[1600];
    while (fgets(ln, sizeof ln, f))
    {
        ln[strcspn(ln, "\r\n")] = 0;
        char *fld[10] = {0}; int k = 0;
        for (char *s = ln; k < 10 && s; ++k) { fld[k] = s; char *t = strchr(s, '|'); if (t) { *t = 0; s = t + 1; } else s = NULL; }
        if (k < 10) continue;
        const int p = prov_of(fld[0]);
        if (p < 0) continue;
        cl_acct *a = &g_acc[p];
        a->on = atoi(fld[1]);
        snprintf(a->token, sizeof a->token, "%s", fld[2]); snprintf(a->refresh, sizeof a->refresh, "%s", fld[3]);
        snprintf(a->cid, sizeof a->cid, "%s", fld[4]); snprintf(a->csec, sizeof a->csec, "%s", fld[5]);
        a->exp = atoll(fld[6]); snprintf(a->user, sizeof a->user, "%s", fld[7]); a->premium = atoll(fld[8]); a->state = atoi(fld[9]);
    }
    fclose(f);
}
/* PS Play's keys (the same console, the same accounts): taken once, when Torrent & DL has none of its own */
static void acc_import_psplay(void)
{
    struct stat st;
    if (stat(CL_ACCTS, &st) == 0) return;
    static const struct { int p; const char *path; } k[] = {
        {RD, "/data/ps_play/config/realdebrid.key"}, {AD, "/data/ps_play/config/alldebrid.key"},
        {PM, "/data/ps_play/config/premiumize.key"}, {TB, "/data/ps_play/torbox.key"}};
    int any = 0;
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i)
    {
        FILE *f = fopen(k[i].path, "rb");
        if (!f) continue;
        char key[512] = "";
        if (fgets(key, sizeof key, f))
        {
            key[strcspn(key, "\r\n ")] = 0;
            if (key[0]) { snprintf(g_acc[k[i].p].token, sizeof g_acc[k[i].p].token, "%s", key); g_acc[k[i].p].on = 1; any = 1; }
        }
        fclose(f);
    }
    if (any) { acc_save(); ppdl_log("cloud: keys taken from PS Play"); }
}

/* ------------------------------------------------------------------ the account: who, and until when */
/* 0 = the key works (user, premium filled), -1 = refused, -2 = no answer */
static int acc_check(int p, char *user, size_t ucap, long long *premium)
{
    long code = 0; cJSON *j = NULL; int r = -2;
    *premium = 0; user[0] = 0;
    const long long now = (long long)time(NULL);
    switch (p)
    {
    case RD:
        j = call(p, "GET", "/rest/1.0/user", NULL, &code);
        if (code == 401 || code == 403) r = -1;
        else if (j && js(j, "username")[0])
        {
            snprintf(user, ucap, "%s", js(j, "username"));
            const double secs = jn(j, "premium");
            *premium = secs > 0 ? now + (long long)secs : (!strcmp(js(j, "type"), "premium") ? iso_time(js(j, "expiration")) : -1);
            r = 0;
        }
        break;
    case AD:
        j = call(p, "GET", "/v4/user?agent=" CL_AGENT, NULL, &code);
        if (j && !strcmp(js(j, "status"), "success"))
        {
            const cJSON *u = jo(jo(j, "data"), "user");
            snprintf(user, ucap, "%s", js(u, "username"));
            *premium = jb(u, "isPremium") ? (long long)jn(u, "premiumUntil") : -1;
            r = 0;
        }
        else if (j) r = -1;
        break;
    case PM:
        j = call(p, "GET", "/account/info", NULL, &code);
        if (j && !strcmp(js(j, "status"), "success"))
        {
            char cid[64]; jid(j, "customer_id", cid, sizeof cid);
            snprintf(user, ucap, "Customer %s", cid);
            const double pu = jn(j, "premium_until");
            *premium = pu > 0 ? (long long)pu : -1;
            r = 0;
        }
        else if (j || code == 401) r = -1;
        break;
    case TB:
        j = call(p, "GET", "/user/me?settings=false", NULL, &code);
        if (j && jb(j, "success"))
        {
            const cJSON *d = jo(j, "data");
            snprintf(user, ucap, "%s", js(d, "email"));
            const long long t = iso_time(js(d, "premium_expires_at"));
            *premium = jn(d, "plan") > 0 ? (t ? t : 0) : -1;
            r = 0;
        }
        else if (j || code == 401 || code == 403) r = -1;
        break;
    case DL:
        j = call(p, "GET", "/account/infos", NULL, &code);
        if (j && jb(j, "success"))
        {
            const cJSON *v = jo(j, "value");
            snprintf(user, ucap, "%s", js(v, "pseudo"));
            const double left = jn(v, "premiumLeft");
            *premium = left > 0 ? now + (long long)left : -1;
            r = 0;
        }
        else if (j || code == 401) r = -1;
        break;
    case OC:
        j = call(p, "GET", "/cloud/history", NULL, &code);
        if (code >= 200 && code < 300 && j && (cJSON_IsArray(j) || !js(j, "error")[0])) { snprintf(user, ucap, "Offcloud account"); r = 0; }
        else if (code == 401 || code == 403 || (j && js(j, "error")[0])) r = -1;
        break;
    case PIO:
        j = call(p, "GET", "/account/info", NULL, &code);
        if (j && !strcmp(js(j, "status"), "OK"))
        {
            const cJSON *in = jo(j, "info");
            snprintf(user, ucap, "%s", js(in, "username"));
            const long long t = iso_time(js(in, "plan_expiration_date"));
            *premium = t ? t : 0;
            r = 0;
        }
        else if (code == 401 || code == 400 || j) r = -1;
        break;
    }
    cJSON_Delete(j);
    return r;
}
static void acc_refresh_one(int p)
{
    char user[96]; long long prem;
    const int r = acc_check(p, user, sizeof user, &prem);
    pthread_mutex_lock(&g_cx);
    cl_acct *a = &g_acc[p];
    a->checked = (long long)time(NULL);
    if (r == 0)
    {
        snprintf(a->user, sizeof a->user, "%s", user); a->premium = prem;
        a->state = prem == -1 || (prem > 0 && prem < a->checked) ? 2 : 1;
        a->note[0] = 0;
    }
    else if (r == -1) { a->state = 3; snprintf(a->note, sizeof a->note, "The service refused the key: sign in again"); }
    else snprintf(a->note, sizeof a->note, "The service did not answer");
    acc_save();
    pthread_mutex_unlock(&g_cx);
}
/* Real-Debrid's token lasts a while; renewed with the refresh token before it runs out */
static void rd_renew(void)
{
    char cid[128], csec[128], ref[256];
    pthread_mutex_lock(&g_cx);
    cl_acct *a = &g_acc[RD];
    const int due = a->token[0] && a->refresh[0] && a->exp && a->exp - (long long)time(NULL) < 600;
    snprintf(cid, sizeof cid, "%s", a->cid); snprintf(csec, sizeof csec, "%s", a->csec); snprintf(ref, sizeof ref, "%s", a->refresh);
    pthread_mutex_unlock(&g_cx);
    if (!due) return;
    char body[900], url[400], *out = NULL;
    snprintf(body, sizeof body, "client_id=%s&client_secret=%s&code=%s&grant_type=http%%3A%%2F%%2Foauth.net%%2Fgrant_type%%2Fdevice%%2F1.0", cid, csec, ref);
    snprintf(url, sizeof url, "%s/oauth/v2/token", g_base[RD]);
    const long code = http("POST", url, NULL, body, &out);
    cJSON *j = out ? cJSON_Parse(out) : NULL;
    free(out);
    pthread_mutex_lock(&g_cx);
    if (code == 200 && js(j, "access_token")[0])
    {
        snprintf(a->token, sizeof a->token, "%s", js(j, "access_token"));
        if (js(j, "refresh_token")[0]) snprintf(a->refresh, sizeof a->refresh, "%s", js(j, "refresh_token"));
        a->exp = (long long)time(NULL) + (long long)jn(j, "expires_in");
        acc_save();
        ppdl_log("cloud: Real-Debrid token renewed");
    }
    else if (code >= 400 && code < 500) { a->state = 3; snprintf(a->note, sizeof a->note, "Real-Debrid: sign in again"); acc_save(); }
    pthread_mutex_unlock(&g_cx);
    cJSON_Delete(j);
}

/* ------------------------------------------------------------------ signing in */
static void login_start(int p, char *out, size_t cap)
{
    if (!k_def[p].code_login)
    {
        pthread_mutex_lock(&g_cx);
        g_acc[p].login = 2; g_acc[p].login_until = (long long)time(NULL) + 900; g_acc[p].login_err[0] = 0;
        pthread_mutex_unlock(&g_cx);
        snprintf(out, cap, "KEY\t%s\n", k_def[p].key_page);
        return;
    }
    char url[400], *body = NULL;
    long code;
    if (p == RD) snprintf(url, sizeof url, "%s/oauth/v2/device/code?client_id=" CL_RD_CLIENT "&new_credentials=yes", g_base[RD]);
    else snprintf(url, sizeof url, "%s/v4.1/pin/get?agent=" CL_AGENT, g_base[AD]);
    code = http("GET", url, NULL, NULL, &body);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    free(body);
    pthread_mutex_lock(&g_cx);
    cl_acct *a = &g_acc[p];
    a->login = 0;
    const long long now = (long long)time(NULL);
    if (p == RD && code == 200 && js(j, "device_code")[0])
    {
        snprintf(a->dev, sizeof a->dev, "%s", js(j, "device_code")); snprintf(a->ucode, sizeof a->ucode, "%s", js(j, "user_code"));
        snprintf(a->vurl, sizeof a->vurl, "%s", js(j, "verification_url")[0] ? js(j, "verification_url") : "https://real-debrid.com/device");
        snprintf(a->qurl, sizeof a->qurl, "%s", js(j, "direct_verification_url")[0] ? js(j, "direct_verification_url") : a->vurl);
        a->interval = (int)jn(j, "interval"); if (a->interval < 2) a->interval = 5;
        a->login_until = now + (long long)(jn(j, "expires_in") > 0 ? jn(j, "expires_in") : 600);
        a->login = 1;
    }
    else if (p == AD && j && !strcmp(js(j, "status"), "success"))
    {
        const cJSON *d = jo(j, "data");
        snprintf(a->ucode, sizeof a->ucode, "%s", js(d, "pin")); snprintf(a->check, sizeof a->check, "%s", js(d, "check"));
        snprintf(a->vurl, sizeof a->vurl, "%s", js(d, "base_url")[0] ? js(d, "base_url") : "https://alldebrid.com/pin/");
        snprintf(a->qurl, sizeof a->qurl, "%s", js(d, "user_url")[0] ? js(d, "user_url") : a->vurl);
        a->interval = 5;
        a->login_until = now + (long long)(jn(d, "expires_in") > 0 ? jn(d, "expires_in") : 600);
        a->login = 1;
    }
    if (a->login)
    {
        a->next_poll = now + a->interval; a->login_err[0] = 0;
        snprintf(out, cap, "CODE\t%s\t%s\t%s\t%lld\n", a->ucode, a->vurl, a->qurl, a->login_until - now);
    }
    else
    {
        snprintf(a->login_err, sizeof a->login_err, "%s did not give a code (%s)", k_def[p].name, code < 0 ? "no answer" : "refused");
        snprintf(out, cap, "ERR\t%s\n", a->login_err);
    }
    pthread_mutex_unlock(&g_cx);
    cJSON_Delete(j);
}
/* one look at a code sign-in (the worker thread, at the service's own pace) */
static void login_poll(int p)
{
    char dev[256], check[128], pin[48], url[600], body[900], *out = NULL;
    pthread_mutex_lock(&g_cx);
    cl_acct *a = &g_acc[p];
    const long long now = (long long)time(NULL);
    if (a->login != 1 || now < a->next_poll) { pthread_mutex_unlock(&g_cx); return; }
    if (now > a->login_until) { a->login = 0; snprintf(a->login_err, sizeof a->login_err, "The code ran out: start again"); pthread_mutex_unlock(&g_cx); return; }
    a->next_poll = now + a->interval;
    snprintf(dev, sizeof dev, "%s", a->dev); snprintf(check, sizeof check, "%s", a->check); snprintf(pin, sizeof pin, "%s", a->ucode);
    pthread_mutex_unlock(&g_cx);
    if (p == RD)
    {
        snprintf(url, sizeof url, "%s/oauth/v2/device/credentials?client_id=" CL_RD_CLIENT "&code=%s", g_base[RD], dev);
        long code = http("GET", url, NULL, NULL, &out);
        cJSON *j = out ? cJSON_Parse(out) : NULL; free(out); out = NULL;
        if (code != 200 || !js(j, "client_id")[0]) { cJSON_Delete(j); return; } /* not approved yet */
        char cid[128], csec[128];
        snprintf(cid, sizeof cid, "%s", js(j, "client_id")); snprintf(csec, sizeof csec, "%s", js(j, "client_secret"));
        cJSON_Delete(j);
        snprintf(url, sizeof url, "%s/oauth/v2/token", g_base[RD]);
        snprintf(body, sizeof body, "client_id=%s&client_secret=%s&code=%s&grant_type=http%%3A%%2F%%2Foauth.net%%2Fgrant_type%%2Fdevice%%2F1.0", cid, csec, dev);
        code = http("POST", url, NULL, body, &out);
        j = out ? cJSON_Parse(out) : NULL; free(out);
        pthread_mutex_lock(&g_cx);
        if (code == 200 && js(j, "access_token")[0])
        {
            snprintf(a->token, sizeof a->token, "%s", js(j, "access_token")); snprintf(a->refresh, sizeof a->refresh, "%s", js(j, "refresh_token"));
            snprintf(a->cid, sizeof a->cid, "%s", cid); snprintf(a->csec, sizeof a->csec, "%s", csec);
            a->exp = (long long)time(NULL) + (long long)jn(j, "expires_in");
            a->on = 1; a->state = 1; a->login = 0;
            acc_save();
        }
        pthread_mutex_unlock(&g_cx);
        cJSON_Delete(j);
    }
    else
    {
        snprintf(url, sizeof url, "%s/v4/pin/check?agent=" CL_AGENT, g_base[AD]);
        snprintf(body, sizeof body, "pin=%s&check=%s", pin, check);
        const long code = http("POST", url, NULL, body, &out);
        cJSON *j = out ? cJSON_Parse(out) : NULL; free(out);
        const cJSON *d = jo(j, "data");
        pthread_mutex_lock(&g_cx);
        if (code == 200 && jb(d, "activated") && js(d, "apikey")[0])
        {
            snprintf(a->token, sizeof a->token, "%s", js(d, "apikey"));
            a->on = 1; a->state = 1; a->login = 0;
            acc_save();
        }
        else if (j && !strcmp(js(j, "status"), "error"))
        { a->login = 0; snprintf(a->login_err, sizeof a->login_err, "AllDebrid: %s", js(jo(j, "error"), "message")[0] ? js(jo(j, "error"), "message") : "the code ran out"); }
        pthread_mutex_unlock(&g_cx);
        cJSON_Delete(j);
    }
    if (g_acc[p].login == 0 && g_acc[p].state == 1)
    {
        acc_refresh_one(p);
        ppdl_log("cloud: %s signed in", k_def[p].name);
    }
}
/* a pasted key: kept only once the service has taken it */
static int login_key(int p, const char *key, char *why, size_t cap)
{
    char k[512]; snprintf(k, sizeof k, "%s", key ? key : "");
    char *s = k; while (*s == ' ') ++s;
    s[strcspn(s, " \r\n\t")] = 0;
    if (!*s) { snprintf(why, cap, "The key is empty"); return -1; }
    char old[512];
    pthread_mutex_lock(&g_cx);
    snprintf(old, sizeof old, "%s", g_acc[p].token);
    snprintf(g_acc[p].token, sizeof g_acc[p].token, "%s", s);
    g_acc[p].state = 0;
    pthread_mutex_unlock(&g_cx);
    char user[96]; long long prem;
    const int r = acc_check(p, user, sizeof user, &prem);
    pthread_mutex_lock(&g_cx);
    cl_acct *a = &g_acc[p];
    if (r == 0)
    {
        snprintf(a->user, sizeof a->user, "%s", user); a->premium = prem; a->on = 1; a->login = 0;
        a->refresh[0] = a->cid[0] = a->csec[0] = 0; a->exp = 0;
        a->checked = (long long)time(NULL);
        a->state = prem == -1 || (prem > 0 && prem < a->checked) ? 2 : 1;
        a->note[0] = 0;
        acc_save();
        snprintf(why, cap, "%s", user);
    }
    else
    {
        snprintf(a->token, sizeof a->token, "%s", old);
        snprintf(why, cap, r == -1 ? "%s refused this key" : "%s did not answer: try again", k_def[p].name);
        snprintf(a->login_err, sizeof a->login_err, "%s", why);
    }
    pthread_mutex_unlock(&g_cx);
    if (r == 0) ppdl_log("cloud: %s key set", k_def[p].name);
    return r == 0 ? 0 : -1;
}

/* ------------------------------------------------------------------ files in the cloud */
typedef struct { char path[400]; long long size; char ref[1024]; char url[2048]; } cl_file;
#define CL_MAX_FILES 400
/* AllDebrid's file tree ({n, s, l} files, {n, e:[...]} folders) flattened */
static void ad_walk(const cJSON *arr, const char *pre, cl_file *out, int *n, int max)
{
    const int k = cJSON_GetArraySize(arr);
    for (int i = 0; i < k && *n < max; ++i)
    {
        const cJSON *e = cJSON_GetArrayItem(arr, i);
        char path[400]; snprintf(path, sizeof path, "%s%s%s", pre, pre[0] ? "/" : "", js(e, "n"));
        if (cJSON_IsArray(jo(e, "e"))) { ad_walk(jo(e, "e"), path, out, n, max); continue; }
        cl_file *f = &out[(*n)++];
        memset(f, 0, sizeof *f);
        snprintf(f->path, sizeof f->path, "%s", path); f->size = (long long)jn(e, "s"); snprintf(f->ref, sizeof f->ref, "%s", js(e, "l"));
    }
}
static void pm_walk(int p, const char *folder, const char *pre, cl_file *out, int *n, int max, int depth)
{
    char path[300]; snprintf(path, sizeof path, "/folder/list?id=%s", folder);
    cJSON *j = call(p, "GET", path, NULL, NULL);
    const cJSON *c = jo(j, "content");
    for (int i = 0; i < cJSON_GetArraySize(c) && *n < max; ++i)
    {
        const cJSON *e = cJSON_GetArrayItem(c, i);
        char sub[400]; snprintf(sub, sizeof sub, "%s%s%s", pre, pre[0] ? "/" : "", js(e, "name"));
        if (!strcmp(js(e, "type"), "folder")) { if (depth < 4) pm_walk(p, js(e, "id"), sub, out, n, max, depth + 1); continue; }
        cl_file *f = &out[(*n)++]; memset(f, 0, sizeof *f);
        snprintf(f->path, sizeof f->path, "%s", sub); f->size = (long long)jn(e, "size"); snprintf(f->url, sizeof f->url, "%s", js(e, "link"));
    }
    cJSON_Delete(j);
}
static void pio_walk(int p, const char *id, const char *pre, cl_file *out, int *n, int max, int depth)
{
    char path[300]; snprintf(path, sizeof path, "/files/list?parent_id=%s", id);
    cJSON *j = call(p, "GET", path, NULL, NULL);
    const cJSON *c = jo(j, "files");
    for (int i = 0; i < cJSON_GetArraySize(c) && *n < max; ++i)
    {
        const cJSON *e = cJSON_GetArrayItem(c, i);
        char sub[400], fid[40]; snprintf(sub, sizeof sub, "%s%s%s", pre, pre[0] ? "/" : "", js(e, "name")); jid(e, "id", fid, sizeof fid);
        if (!strcmp(js(e, "file_type"), "FOLDER")) { if (depth < 4) pio_walk(p, fid, sub, out, n, max, depth + 1); continue; }
        cl_file *f = &out[(*n)++]; memset(f, 0, sizeof *f);
        snprintf(f->path, sizeof f->path, "%s", sub); f->size = (long long)jn(e, "size"); snprintf(f->ref, sizeof f->ref, "P:%s", fid);
    }
    cJSON_Delete(j);
}
/* the files of a container: a torrent / transfer the service holds (the job's remote id), or a folder (Premiumize,
 * put.io). name: the container's name when known. Returns how many. */
static int cl_files(int p, const char *id, const char *src, cl_file *out, int max, char *name, size_t ncap)
{
    int n = 0; char path[600];
    if (name && ncap) name[0] = 0;
    switch (p)
    {
    case RD:
    {
        snprintf(path, sizeof path, "/rest/1.0/torrents/info/%s", id);
        cJSON *j = call(p, "GET", path, NULL, NULL);
        if (name) snprintf(name, ncap, "%s", js(j, "filename"));
        const cJSON *links = jo(j, "links"), *files = jo(j, "files");
        int sel[CL_MAX_FILES], ns = 0;
        for (int i = 0; i < cJSON_GetArraySize(files) && ns < CL_MAX_FILES; ++i)
            if (jb(cJSON_GetArrayItem(files, i), "selected")) sel[ns++] = i;
        const int nl = cJSON_GetArraySize(links);
        for (int i = 0; i < nl && n < max; ++i)
        {
            cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
            const cJSON *l = cJSON_GetArrayItem(links, i);
            snprintf(f->ref, sizeof f->ref, "%s", cJSON_IsString(l) ? l->valuestring : "");
            if (nl == ns)
            {   /* one link per chosen file, in order: the file's own path */
                const cJSON *fe = cJSON_GetArrayItem(files, sel[i]);
                const char *fp = js(fe, "path");
                snprintf(f->path, sizeof f->path, "%s", fp[0] == '/' ? fp + 1 : fp);
                f->size = (long long)jn(fe, "bytes");
            }
        }
        cJSON_Delete(j);
        break;
    }
    case AD:
    {
        char body[120]; snprintf(body, sizeof body, "id%%5B%%5D=%s", id);
        cJSON *j = call(p, "POST", "/v4/magnet/files?agent=" CL_AGENT, body, NULL);
        const cJSON *mags = jo(jo(j, "data"), "magnets");
        const cJSON *m = cJSON_IsArray(mags) ? cJSON_GetArrayItem(mags, 0) : mags;
        ad_walk(jo(m, "files"), "", out, &n, max);
        cJSON_Delete(j);
        if (name)
        {
            char b2[100]; snprintf(b2, sizeof b2, "id=%s", id);
            cJSON *s = call(p, "POST", "/v4.1/magnet/status?agent=" CL_AGENT, b2, NULL);
            const cJSON *mm = jo(jo(s, "data"), "magnets");
            snprintf(name, ncap, "%s", js(cJSON_IsArray(mm) ? cJSON_GetArrayItem(mm, 0) : mm, "filename"));
            cJSON_Delete(s);
        }
        break;
    }
    case PM:
    {
        if (src && src[0])
        {   /* a finished transfer: the service gives its files straight away (directdl), from its cache */
            char e[2200], body[2400]; enc(src, e, sizeof e); snprintf(body, sizeof body, "src=%s", e);
            cJSON *j = call(p, "POST", "/transfer/directdl", body, NULL);
            const cJSON *c = jo(j, "content");
            for (int i = 0; i < cJSON_GetArraySize(c) && n < max; ++i)
            {
                const cJSON *e2 = cJSON_GetArrayItem(c, i);
                cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
                snprintf(f->path, sizeof f->path, "%s", js(e2, "path")); f->size = (long long)jn(e2, "size"); snprintf(f->url, sizeof f->url, "%s", js(e2, "link"));
            }
            cJSON_Delete(j);
        }
        else pm_walk(p, id, "", out, &n, max, 0);
        break;
    }
    case TB:
    {
        snprintf(path, sizeof path, "/torrents/mylist?id=%s&bypass_cache=true", id);
        cJSON *j = call(p, "GET", path, NULL, NULL);
        const cJSON *d = jo(j, "data");
        if (cJSON_IsArray(d)) d = cJSON_GetArrayItem(d, 0);
        if (name) snprintf(name, ncap, "%s", js(d, "name"));
        const cJSON *fs = jo(d, "files");
        for (int i = 0; i < cJSON_GetArraySize(fs) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(fs, i);
            char fid[32]; jid(e, "id", fid, sizeof fid);
            cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
            snprintf(f->path, sizeof f->path, "%s", js(e, "name")); f->size = (long long)jn(e, "size");
            snprintf(f->ref, sizeof f->ref, "%s:%s", id, fid);
        }
        cJSON_Delete(j);
        break;
    }
    case DL:
    {
        snprintf(path, sizeof path, "/seedbox/list?ids=%s", id);
        cJSON *j = call(p, "GET", path, NULL, NULL);
        const cJSON *v = jo(j, "value");
        const cJSON *t = cJSON_IsArray(v) ? cJSON_GetArrayItem(v, 0) : v;
        if (name) snprintf(name, ncap, "%s", js(t, "name"));
        const cJSON *fs = jo(t, "files");
        for (int i = 0; i < cJSON_GetArraySize(fs) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(fs, i);
            cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
            snprintf(f->path, sizeof f->path, "%s", js(e, "name")); f->size = (long long)jn(e, "size"); snprintf(f->url, sizeof f->url, "%s", js(e, "downloadUrl"));
        }
        cJSON_Delete(j);
        break;
    }
    case OC:
    {
        snprintf(path, sizeof path, "/cloud/explore/%s", id);
        cJSON *j = call(p, "GET", path, NULL, NULL);
        if (cJSON_IsArray(j))
            for (int i = 0; i < cJSON_GetArraySize(j) && n < max; ++i)
            {
                const cJSON *u = cJSON_GetArrayItem(j, i);
                if (!cJSON_IsString(u)) continue;
                cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
                snprintf(f->url, sizeof f->url, "%s", u->valuestring);
                const char *sl = strrchr(u->valuestring, '/');
                int ol = 0; char *dec = curl_easy_unescape(NULL, sl ? sl + 1 : u->valuestring, 0, &ol);
                snprintf(f->path, sizeof f->path, "%s", dec ? dec : "file"); curl_free(dec);
            }
        cJSON_Delete(j);
        if (!n)
        {   /* a single file: its address is made from the server and the name the status gives */
            char body[200]; snprintf(body, sizeof body, "{\"requestIds\":[\"%s\"]}", id);
            cJSON *s = call(p, "JSON", "/cloud/status", body, NULL);
            const cJSON *r = cJSON_GetArrayItem(jo(s, "requests"), 0);
            if (r && js(r, "server")[0] && js(r, "fileName")[0])
            {
                cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
                char fe[600]; enc(js(r, "fileName"), fe, sizeof fe);
                snprintf(f->url, sizeof f->url, "https://%s.offcloud.com/cloud/download/%s/%s", js(r, "server"), id, fe);
                snprintf(f->path, sizeof f->path, "%s", js(r, "fileName")); f->size = (long long)jn(r, "fileSize");
            }
            if (name && r) snprintf(name, ncap, "%s", js(r, "fileName"));
            cJSON_Delete(s);
        }
        break;
    }
    case PIO:
    {
        char fid[40] = "";
        if (src && src[0])
        {   /* a transfer: its file (or folder) */
            snprintf(path, sizeof path, "/transfers/%s", id);
            cJSON *j = call(p, "GET", path, NULL, NULL);
            jid(jo(j, "transfer"), "file_id", fid, sizeof fid);
            if (name) snprintf(name, ncap, "%s", js(jo(j, "transfer"), "name"));
            cJSON_Delete(j);
        }
        else snprintf(fid, sizeof fid, "%s", id);
        if (!fid[0]) break;
        snprintf(path, sizeof path, "/files/%s", fid);
        cJSON *j = call(p, "GET", path, NULL, NULL);
        const cJSON *fe = jo(j, "file");
        if (!strcmp(js(fe, "file_type"), "FOLDER")) pio_walk(p, fid, "", out, &n, max, 0);
        else if (fe)
        {
            cl_file *f = &out[n++]; memset(f, 0, sizeof *f);
            snprintf(f->path, sizeof f->path, "%s", js(fe, "name")); f->size = (long long)jn(fe, "size"); snprintf(f->ref, sizeof f->ref, "P:%s", fid);
        }
        cJSON_Delete(j);
        break;
    }
    }
    return n;
}
/* a file's direct link (f->url), from its ref when the listing did not give it */
static int cl_url(int p, cl_file *f)
{
    if (f->url[0]) return 0;
    if (!f->ref[0]) return -1;
    char e[2200], body[2400], path[600];
    cJSON *j = NULL; int r = -1;
    switch (p)
    {
    case RD:
        enc(f->ref, e, sizeof e); snprintf(body, sizeof body, "link=%s", e);
        j = call(p, "POST", "/rest/1.0/unrestrict/link", body, NULL);
        if (js(j, "download")[0])
        {
            snprintf(f->url, sizeof f->url, "%s", js(j, "download"));
            if (!f->path[0]) snprintf(f->path, sizeof f->path, "%s", js(j, "filename"));
            if (!f->size) f->size = (long long)jn(j, "filesize");
            r = 0;
        }
        break;
    case AD:
    {
        enc(f->ref, e, sizeof e); snprintf(path, sizeof path, "/v4/link/unlock?agent=" CL_AGENT "&link=%s", e);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *d = jo(j, "data");
        if (js(d, "link")[0]) { snprintf(f->url, sizeof f->url, "%s", js(d, "link")); r = 0; }
        else if (js(d, "delayed")[0] || jn(d, "delayed") > 0)
        {   /* the service prepares the file first: asked again for up to a minute */
            char did[40]; jid(d, "delayed", did, sizeof did);
            for (int k = 0; k < 12 && r; ++k)
            {
                sleep(5);
                snprintf(body, sizeof body, "id=%s", did);
                cJSON *x = call(p, "POST", "/v4/link/delayed?agent=" CL_AGENT, body, NULL);
                const cJSON *xd = jo(x, "data");
                if (jn(xd, "status") == 2 && js(xd, "link")[0]) { snprintf(f->url, sizeof f->url, "%s", js(xd, "link")); r = 0; }
                else if (jn(xd, "status") == 3) k = 99;
                cJSON_Delete(x);
            }
        }
        break;
    }
    case TB:
    {
        char tid[48] = "", fid[48] = "", tok[512];
        sscanf(f->ref, "%47[^:]:%47s", tid, fid);
        pthread_mutex_lock(&g_cx); snprintf(tok, sizeof tok, "%s", g_acc[TB].token); pthread_mutex_unlock(&g_cx);
        snprintf(path, sizeof path, "/torrents/requestdl?token=%s&torrent_id=%s&file_id=%s", tok, tid, fid);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *d = jo(j, "data");
        if (cJSON_IsString(d) && d->valuestring[0]) { snprintf(f->url, sizeof f->url, "%s", d->valuestring); r = 0; }
        else if (cJSON_IsString(j) && j->valuestring[0] == 'h') { snprintf(f->url, sizeof f->url, "%s", j->valuestring); r = 0; }
        break;
    }
    case PIO:
        if (!strncmp(f->ref, "P:", 2))
        {
            snprintf(path, sizeof path, "/files/%s/url", f->ref + 2);
            j = call(p, "GET", path, NULL, NULL);
            if (js(j, "url")[0]) { snprintf(f->url, sizeof f->url, "%s", js(j, "url")); r = 0; }
        }
        break;
    default:
        if (!strncmp(f->ref, "L:", 2)) { snprintf(f->url, sizeof f->url, "%s", f->ref + 2); r = 0; }
        break;
    }
    cJSON_Delete(j);
    return r;
}
/* a name safe as a file or folder name on exFAT */
static void safe_name(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *s = in; *s && o + 1 < cap; ++s)
    {
        const char c = *s;
        out[o++] = (c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char)c < 32) ? '_' : c;
    }
    out[o] = 0;
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) out[--o] = 0;
    if (!out[0] || !strcmp(out, ".") || !strcmp(out, "..")) snprintf(out, cap, "download");
}
/* the files go to the download list: one link each, in <folder>/<name> when there is more than one. Returns how many. */
static int queue_files(int p, cl_file *fs, int n, const char *dir, const char *name, int paused)
{
    int q = 0;
    char base[600];
    if (n > 1 && name && name[0]) { char sn[256]; safe_name(name, sn, sizeof sn); snprintf(base, sizeof base, "%s/%s", dir, sn); }
    else snprintf(base, sizeof base, "%s", dir);
    for (int i = 0; i < n; ++i)
    {
        if (cl_url(p, &fs[i]) != 0) { ppdl_log("cloud: %s gave no link for %s", k_def[p].name, fs[i].path); continue; }
        /* the file's own folders inside the torrent, each part made safe; the torrent's own folder is dropped when the
         * name already gives it */
        char rel[400]; snprintf(rel, sizeof rel, "%s", fs[i].path[0] ? fs[i].path : "file");
        char *r = rel;
        if (n > 1 && name && name[0])
        {
            const size_t nl = strlen(name);
            if (!strncmp(r, name, nl) && r[nl] == '/') r += nl + 1;
        }
        char d[900]; snprintf(d, sizeof d, "%s", base);
        char *slash, *part = r;
        while ((slash = strchr(part, '/')) != NULL)
        {
            *slash = 0;
            char sp[256]; safe_name(part, sp, sizeof sp);
            if (strlen(d) + strlen(sp) + 2 < sizeof d) { strcat(d, "/"); strcat(d, sp); }
            part = slash + 1;
        }
        char fn[256]; safe_name(part, fn, sizeof fn);
        pp_mkdir_p(d);
        const int id = pp_dl_add_ex(fs[i].url, d, fn, fn, "CLOUD", 0);
        if (id >= 0) { ++q; if (paused) pp_dl_pause(id); }
    }
    return q;
}

/* ------------------------------------------------------------------ jobs */
static void jobs_save(void)
{   /* under g_cx */
    FILE *f = fopen(CL_JOBS_FILE ".new", "wb");
    if (!f) return;
    for (int i = 0; i < CL_JOBS; ++i)
    {
        const cl_job *j = &g_job[i];
        if (!j->used || j->phase >= 3) continue;
        fprintf(f, "%d\t%d\t%d\t%d\t%s\t%s\t%s\t%s\t%s\t%lld\t%lld\n", j->id, j->prov, j->phase, j->paused, j->remote[0] ? j->remote : "-", j->name[0] ? j->name : "-",
                j->src, j->tfile[0] ? j->tfile : "-", j->dir, j->size, j->added);
    }
    fclose(f);
    rename(CL_JOBS_FILE ".new", CL_JOBS_FILE);
}
static void jobs_load(void)
{
    FILE *f = fopen(CL_JOBS_FILE, "rb");
    if (!f) return;
    static char ln[4096];
    while (fgets(ln, sizeof ln, f))
    {
        ln[strcspn(ln, "\r\n")] = 0;
        char *fld[11] = {0}; int k = 0;
        for (char *s = ln; k < 11 && s; ++k) { fld[k] = s; char *t = strchr(s, '\t'); if (t) { *t = 0; s = t + 1; } else s = NULL; }
        if (k < 11) continue;
        for (int i = 0; i < CL_JOBS; ++i)
        {
            cl_job *j = &g_job[i];
            if (j->used) continue;
            memset(j, 0, sizeof *j);
            j->used = 1; j->id = atoi(fld[0]); j->prov = atoi(fld[1]); j->phase = atoi(fld[2]); j->paused = atoi(fld[3]);
            if (j->prov < 0 || j->prov >= CL_N) { j->used = 0; break; }
            if (strcmp(fld[4], "-")) snprintf(j->remote, sizeof j->remote, "%s", fld[4]);
            if (strcmp(fld[5], "-")) snprintf(j->name, sizeof j->name, "%s", fld[5]);
            snprintf(j->src, sizeof j->src, "%s", fld[6]);
            if (strcmp(fld[7], "-")) snprintf(j->tfile, sizeof j->tfile, "%s", fld[7]);
            snprintf(j->dir, sizeof j->dir, "%s", fld[8]); j->size = atoll(fld[9]); j->added = atoll(fld[10]);
            j->changed = (long long)time(NULL);
            if (j->phase == 2) j->phase = 1; /* asked again for its links */
            if (j->id >= g_job_seq) g_job_seq = j->id + 1;
            break;
        }
    }
    fclose(f);
}
/* the job's torrent to the cloud. 0 = taken (remote, name filled) */
static int job_send(int p, const char *magnet, char *remote, size_t rcap, char *name, size_t ncap, char *err, size_t ecap)
{
    char e[2200], body[2400]; enc(magnet, e, sizeof e);
    cJSON *j = NULL; long code = 0; int r = -1;
    switch (p)
    {
    case RD:
        snprintf(body, sizeof body, "magnet=%s", e);
        j = call(p, "POST", "/rest/1.0/torrents/addMagnet", body, &code);
        if (js(j, "id")[0]) { snprintf(remote, rcap, "%s", js(j, "id")); r = 0; }
        else snprintf(err, ecap, "Real-Debrid: %s", js(j, "error")[0] ? js(j, "error") : "not taken");
        break;
    case AD:
    {
        snprintf(body, sizeof body, "magnets%%5B%%5D=%s", e);
        j = call(p, "POST", "/v4/magnet/upload?agent=" CL_AGENT, body, &code);
        const cJSON *m = cJSON_GetArrayItem(jo(jo(j, "data"), "magnets"), 0);
        jid(m, "id", remote, rcap);
        if (remote[0]) { snprintf(name, ncap, "%s", js(m, "name")); r = 0; }
        else snprintf(err, ecap, "AllDebrid: %s", js(jo(m ? m : j, "error"), "message")[0] ? js(jo(m ? m : j, "error"), "message") : "not taken");
        break;
    }
    case PM:
        snprintf(body, sizeof body, "src=%s", e);
        j = call(p, "POST", "/transfer/create", body, &code);
        if (!strcmp(js(j, "status"), "success")) { jid(j, "id", remote, rcap); snprintf(name, ncap, "%s", js(j, "name")); r = 0; }
        else snprintf(err, ecap, "Premiumize: %s", js(j, "message")[0] ? js(j, "message") : "not taken");
        break;
    case TB:
    {
        snprintf(body, sizeof body, "magnet=%s&seed=3&allow_zip=false", e);
        j = call(p, "MIME", "/torrents/createtorrent", body, &code);
        const cJSON *d = jo(j, "data");
        jid(d, "torrent_id", remote, rcap);
        if (!remote[0]) jid(d, "queued_id", remote, rcap);
        if (jb(j, "success") && remote[0]) { snprintf(name, ncap, "%s", js(d, "name")); r = 0; }
        else snprintf(err, ecap, "TorBox: %s", js(j, "detail")[0] ? js(j, "detail") : "not taken");
        break;
    }
    case DL:
    {
        snprintf(body, sizeof body, "url=%s&async=true", e);
        j = call(p, "POST", "/seedbox/add", body, &code);
        const cJSON *v = jo(j, "value");
        if (jb(j, "success")) { jid(v, "id", remote, rcap); snprintf(name, ncap, "%s", js(v, "name")); r = remote[0] ? 0 : -1; }
        if (r) snprintf(err, ecap, "Debrid-Link: %s", js(j, "error")[0] ? js(j, "error") : "not taken");
        break;
    }
    case OC:
        snprintf(body, sizeof body, "url=%s", e);
        j = call(p, "POST", "/cloud", body, &code);
        if (js(j, "requestId")[0]) { snprintf(remote, rcap, "%s", js(j, "requestId")); snprintf(name, ncap, "%s", js(j, "fileName")); r = 0; }
        else snprintf(err, ecap, "Offcloud: %s", js(j, "error")[0] ? js(j, "error") : "not taken");
        break;
    case PIO:
    {
        snprintf(body, sizeof body, "url=%s&save_parent_id=0", e);
        j = call(p, "POST", "/transfers/add", body, &code);
        const cJSON *t = jo(j, "transfer");
        jid(t, "id", remote, rcap);
        if (remote[0]) { snprintf(name, ncap, "%s", js(t, "name")); r = 0; }
        else snprintf(err, ecap, "put.io: %s", js(j, "error_message")[0] ? js(j, "error_message") : "not taken");
        break;
    }
    }
    if (r && code < 0) snprintf(err, ecap, "%s did not answer", k_def[p].name);
    cJSON_Delete(j);
    return r;
}
/* how a job is doing in the cloud: 1 still downloading, 2 ready, -1 failed (err) */
static int job_status(int p, const char *remote, int *pct, long long *size, float *kbps, char *name, size_t ncap, char *err, size_t ecap)
{
    char path[400]; cJSON *j = NULL; int r = 1;
    *kbps = 0;
    switch (p)
    {
    case RD:
    {
        snprintf(path, sizeof path, "/rest/1.0/torrents/info/%s", remote);
        long code = 0;
        j = call(p, "GET", path, NULL, &code);
        if (code == 404) { snprintf(err, ecap, "Real-Debrid no longer has it"); r = -1; break; }
        const char *st = js(j, "status");
        *pct = (int)jn(j, "progress"); *size = (long long)jn(j, "bytes"); *kbps = (float)(jn(j, "speed") / 1024.0);
        if (js(j, "filename")[0]) snprintf(name, ncap, "%s", js(j, "filename"));
        if (!strcmp(st, "waiting_files_selection"))
        {   /* every file: Torrent & DL's own choice of files is for its torrent engine */
            snprintf(path, sizeof path, "/rest/1.0/torrents/selectFiles/%s", remote);
            cJSON *x = call(p, "POST", path, "files=all", NULL); cJSON_Delete(x);
        }
        else if (!strcmp(st, "downloaded")) r = 2;
        else if (!strcmp(st, "magnet_error") || !strcmp(st, "error") || !strcmp(st, "virus") || !strcmp(st, "dead"))
        { snprintf(err, ecap, "Real-Debrid: %s", st); r = -1; }
        break;
    }
    case AD:
    {
        char body[80]; snprintf(body, sizeof body, "id=%s", remote);
        j = call(p, "POST", "/v4.1/magnet/status?agent=" CL_AGENT, body, NULL);
        const cJSON *mm = jo(jo(j, "data"), "magnets");
        const cJSON *m = cJSON_IsArray(mm) ? cJSON_GetArrayItem(mm, 0) : mm;
        if (!m) { if (j && !strcmp(js(j, "status"), "error")) { snprintf(err, ecap, "AllDebrid no longer has it"); r = -1; } break; }
        const int sc = (int)jn(m, "statusCode");
        *size = (long long)jn(m, "size");
        const double got = jn(m, "downloaded");
        *pct = *size > 0 ? (int)(100.0 * got / (double)*size) : 0;
        *kbps = (float)(jn(m, "downloadSpeed") / 1024.0);
        if (js(m, "filename")[0]) snprintf(name, ncap, "%s", js(m, "filename"));
        if (sc == 4) { r = 2; *pct = 100; }
        else if (sc >= 5) { snprintf(err, ecap, "AllDebrid: %s", js(m, "status")[0] ? js(m, "status") : "failed"); r = -1; }
        break;
    }
    case PM:
    {
        j = call(p, "GET", "/transfer/list", NULL, NULL);
        const cJSON *ts = jo(j, "transfers");
        const cJSON *t = NULL;
        for (int i = 0; i < cJSON_GetArraySize(ts) && !t; ++i) { char id[64]; jid(cJSON_GetArrayItem(ts, i), "id", id, sizeof id); if (!strcmp(id, remote)) t = cJSON_GetArrayItem(ts, i); }
        if (!t) { if (ts) { snprintf(err, ecap, "Premiumize no longer has it"); r = -1; } break; }
        const char *st = js(t, "status");
        *pct = (int)(jn(t, "progress") * 100.0);
        if (js(t, "name")[0]) snprintf(name, ncap, "%s", js(t, "name"));
        if (!strcmp(st, "finished") || !strcmp(st, "seeding")) { r = 2; *pct = 100; }
        else if (!strcmp(st, "error") || !strcmp(st, "deleted") || !strcmp(st, "banned") || !strcmp(st, "timeout"))
        { snprintf(err, ecap, "Premiumize: %s", js(t, "message")[0] ? js(t, "message") : st); r = -1; }
        break;
    }
    case TB:
    {
        snprintf(path, sizeof path, "/torrents/mylist?id=%s&bypass_cache=true", remote);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *d = jo(j, "data");
        if (cJSON_IsArray(d)) d = cJSON_GetArrayItem(d, 0);
        if (!d) break;
        *pct = (int)(jn(d, "progress") * 100.0); *size = (long long)jn(d, "size"); *kbps = (float)(jn(d, "download_speed") / 1024.0);
        if (js(d, "name")[0]) snprintf(name, ncap, "%s", js(d, "name"));
        const char *st = js(d, "download_state");
        if (jb(d, "download_finished") && jb(d, "download_present")) { r = 2; *pct = 100; }
        else if (strstr(st, "error") || strstr(st, "failed")) { snprintf(err, ecap, "TorBox: %s", st); r = -1; }
        break;
    }
    case DL:
    {
        snprintf(path, sizeof path, "/seedbox/list?ids=%s", remote);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *v = jo(j, "value");
        const cJSON *t = cJSON_IsArray(v) ? cJSON_GetArrayItem(v, 0) : v;
        if (!t) break;
        *pct = (int)jn(t, "downloadPercent"); *size = (long long)jn(t, "totalSize"); *kbps = (float)(jn(t, "downloadSpeed") / 1024.0);
        if (js(t, "name")[0]) snprintf(name, ncap, "%s", js(t, "name"));
        if (*pct >= 100) r = 2;
        else if (jn(t, "status") >= 5 && jn(t, "status") != 6) { snprintf(err, ecap, "Debrid-Link: the torrent failed"); r = -1; }
        break;
    }
    case OC:
    {
        char body[200]; snprintf(body, sizeof body, "{\"requestIds\":[\"%s\"]}", remote);
        j = call(p, "JSON", "/cloud/status", body, NULL);
        const cJSON *t = cJSON_GetArrayItem(jo(j, "requests"), 0);
        if (!t) break;
        const char *st = js(t, "status");
        *size = (long long)jn(t, "fileSize");
        if (js(t, "fileName")[0]) snprintf(name, ncap, "%s", js(t, "fileName"));
        if (!strcmp(st, "downloaded")) { r = 2; *pct = 100; }
        else if (!strcmp(st, "error") || !strcmp(st, "canceled")) { snprintf(err, ecap, "Offcloud: %s", st); r = -1; }
        else *pct = (int)jn(t, "percent");
        break;
    }
    case PIO:
    {
        snprintf(path, sizeof path, "/transfers/%s", remote);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *t = jo(j, "transfer");
        if (!t) break;
        const char *st = js(t, "status");
        *pct = (int)jn(t, "percent_done"); *size = (long long)jn(t, "size"); *kbps = (float)(jn(t, "down_speed") / 1024.0);
        if (js(t, "name")[0]) snprintf(name, ncap, "%s", js(t, "name"));
        if (!strcmp(st, "COMPLETED") || !strcmp(st, "SEEDING")) { r = 2; *pct = 100; }
        else if (!strcmp(st, "ERROR")) { snprintf(err, ecap, "put.io: %s", js(t, "error_message")[0] ? js(t, "error_message") : "failed"); r = -1; }
        break;
    }
    }
    cJSON_Delete(j);
    if (*pct < 0) *pct = 0;
    if (*pct > 100) *pct = 100;
    return r;
}
static int first_active(void)
{
    for (int p = 0; p < CL_N; ++p)
        if (active(p) && g_acc[p].state == 1) return p;
    for (int p = 0; p < CL_N; ++p)
        if (active(p)) return p; /* premium not known (or not premium): it may still take it */
    return -1;
}
int ptdl_cloud_try(const char *magnet, const char *tfile, const char *dir, const char *label, int paused)
{
    if (!magnet || strncasecmp(magnet, "magnet:", 7)) return -1;
    pthread_mutex_lock(&g_cx);
    const int p = g_opt_tr ? first_active() : -1;
    int slot = -1;
    for (int i = 0; p >= 0 && i < CL_JOBS && slot < 0; ++i)
        if (!g_job[i].used || g_job[i].phase >= 3) slot = i;
    if (p < 0 || slot < 0) { pthread_mutex_unlock(&g_cx); return -1; }
    cl_job *j = &g_job[slot];
    memset(j, 0, sizeof *j);
    j->used = 1; j->id = g_job_seq++; j->prov = p; j->phase = 0; j->paused = paused;
    snprintf(j->src, sizeof j->src, "%s", magnet);
    if (tfile) snprintf(j->tfile, sizeof j->tfile, "%s", tfile);
    snprintf(j->dir, sizeof j->dir, "%s", dir && *dir ? dir : "/data/torrent");
    if (label && *label) snprintf(j->name, sizeof j->name, "%s", label);
    else
    {   /* the magnet's own name (dn=) until the service gives one */
        const char *dn = strstr(magnet, "dn=");
        if (dn)
        {
            char raw[256]; snprintf(raw, sizeof raw, "%.*s", (int)strcspn(dn + 3, "&"), dn + 3);
            for (char *c = raw; *c; ++c) if (*c == '+') *c = ' ';
            int ol = 0; char *d = curl_easy_unescape(NULL, raw, 0, &ol);
            snprintf(j->name, sizeof j->name, "%s", d ? d : raw); curl_free(d);
        }
        else snprintf(j->name, sizeof j->name, "Torrent");
    }
    j->added = j->changed = (long long)time(NULL);
    const int id = j->id;
    jobs_save();
    pthread_mutex_unlock(&g_cx);
    ppdl_log("cloud: job %d -> %s (%s)", id, k_def[p].name, j->dir);
    g_kick = 1;
    return id;
}
/* the torrent engine takes it after all */
static void job_to_torrent(cl_job *j, const char *why)
{   /* under g_cx */
    int sl = -1;
    if (j->tfile[0]) sl = pp_bt_dl_start_torrent_file(j->tfile, j->dir);
    if (sl < 0) sl = pp_bt_dl_start_magnet(j->src, j->dir);
    if (sl >= 0 && j->paused) pp_bt_dl_slot_pause(sl, 1);
    j->phase = sl >= 0 ? 4 : 5;
    snprintf(j->err, sizeof j->err, "%s%s", why, sl >= 0 ? ": downloading as a torrent" : ": the torrent engine could not take it either");
    j->changed = (long long)time(NULL);
    ppdl_log("cloud: job %d -> torrent engine (%s), slot %d", j->id, why, sl);
    jobs_save();
}
static void jobs_tick(void)
{
    for (int i = 0; i < CL_JOBS; ++i)
    {
        cl_job w;
        pthread_mutex_lock(&g_cx);
        cl_job *j = &g_job[i];
        const long long now = (long long)time(NULL);
        if (j->used && j->phase >= 3 && now - j->changed > 20) j->used = 0; /* sent / moved: shown a little, then gone */
        if (!j->used || j->phase >= 3) { pthread_mutex_unlock(&g_cx); continue; }
        w = *j;
        pthread_mutex_unlock(&g_cx);
        char err[200] = "", name[256]; snprintf(name, sizeof name, "%s", w.name);
        if (w.phase == 0)
        {
            char remote[96] = "", nm[256] = "";
            const int r = job_send(w.prov, w.src, remote, sizeof remote, nm, sizeof nm, err, sizeof err);
            pthread_mutex_lock(&g_cx);
            if (j->used && j->id == w.id)
            {
                if (r == 0) { snprintf(j->remote, sizeof j->remote, "%s", remote); if (nm[0]) snprintf(j->name, sizeof j->name, "%s", nm); j->phase = 1; j->changed = now; jobs_save(); }
                else job_to_torrent(j, err[0] ? err : "The cloud did not take it");
            }
            pthread_mutex_unlock(&g_cx);
            continue;
        }
        int pct = w.pct; long long size = w.size; float kbps = 0;
        const int st = job_status(w.prov, w.remote, &pct, &size, &kbps, name, sizeof name, err, sizeof err);
        pthread_mutex_lock(&g_cx);
        if (!j->used || j->id != w.id) { pthread_mutex_unlock(&g_cx); continue; }
        if (st == -1) { job_to_torrent(j, err); pthread_mutex_unlock(&g_cx); continue; }
        if (pct != j->pct) { j->pct = pct; j->changed = now; j->idle_polls = 0; }
        else if (pct == 0) j->idle_polls++;
        j->size = size; j->kbps = kbps; snprintf(j->name, sizeof j->name, "%s", name);
        /* nobody in the cloud's swarm either: after 15 minutes at 0%, the console's own torrent engine tries */
        if (st == 1 && pct == 0 && now - j->added > 900) { job_to_torrent(j, "Still 0% in the cloud after 15 minutes"); pthread_mutex_unlock(&g_cx); continue; }
        if (st == 2) j->phase = 2;
        const int ready = st == 2;
        pthread_mutex_unlock(&g_cx);
        if (!ready) continue;
        static cl_file fs[CL_MAX_FILES];
        char nm[256] = "";
        const int n = cl_files(w.prov, w.remote, w.prov == PM ? w.src : w.prov == PIO ? "t" : NULL, fs, CL_MAX_FILES, nm, sizeof nm);
        pthread_mutex_lock(&g_cx);
        if (nm[0]) snprintf(j->name, sizeof j->name, "%s", nm);
        snprintf(name, sizeof name, "%s", j->name);
        pthread_mutex_unlock(&g_cx);
        const int q = n > 0 ? queue_files(w.prov, fs, n, w.dir, name, w.paused) : 0;
        pthread_mutex_lock(&g_cx);
        if (j->used && j->id == w.id)
        {
            if (q > 0) { j->phase = 3; j->files = q; j->changed = (long long)time(NULL); snprintf(j->err, sizeof j->err, "%d file%s on the way to the PS5", q, q == 1 ? "" : "s"); jobs_save(); ppdl_log("cloud: job %d: %d files queued", j->id, q); }
            else if (++j->idle_polls > 6) job_to_torrent(j, "The cloud gave no links");
        }
        pthread_mutex_unlock(&g_cx);
    }
}

/* ------------------------------------------------------------------ the worker */
static void *cloud_main(void *arg)
{
    (void)arg;
    long long last_jobs = 0;
    for (int tick = 0;; ++tick)
    {
        const long long now = (long long)time(NULL);
        for (int p = 0; p < CL_N; ++p) login_poll(p);
        if (tick % 30 == 0) rd_renew();
        for (int p = 0; p < CL_N; ++p)
        {   /* the account: right after start, then every 6 hours */
            int due;
            pthread_mutex_lock(&g_cx);
            due = g_acc[p].token[0] && !g_acc[p].login && (g_acc[p].checked == 0 || now - g_acc[p].checked > 6 * 3600);
            if (due) g_acc[p].checked = now; /* a slow answer is not asked twice */
            pthread_mutex_unlock(&g_cx);
            if (due) acc_refresh_one(p);
        }
        if (now - last_jobs >= 5 || g_kick) { g_kick = 0; last_jobs = now; jobs_tick(); }
        for (int k = 0; k < 10 && !g_kick; ++k) usleep(100000);
    }
    return NULL;
}
void ptdl_cloud_start(void)
{
    for (int i = 0; i < CL_N; ++i)
    {
        char env[32]; snprintf(env, sizeof env, "PTDL_CLOUD_%s", k_def[i].id);
        for (char *c = env; *c; ++c) *c = (char)toupper((unsigned char)*c);
        const char *o = getenv(env);
        snprintf(g_base[i], sizeof g_base[i], "%s", o && *o ? o : k_def[i].base);
    }
    pthread_mutex_lock(&g_cx);
    acc_load();
    acc_import_psplay();
    jobs_load();
    pthread_mutex_unlock(&g_cx);
    /* hosters' links: the download engine asks the cloud first when a link turns out to be a page */
    extern void pp_dl_set_unlocker(int (*fn)(const char *, char *, size_t));
    pp_dl_set_unlocker(ptdl_cloud_unlock);
    pthread_t t;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 512 * 1024);
    if (pthread_create(&t, &at, cloud_main, NULL) == 0) pthread_detach(t);
    pthread_attr_destroy(&at);
}
void ptdl_cloud_set_opts(int torrents, int links)
{
    pthread_mutex_lock(&g_cx); g_opt_tr = torrents != 0; g_opt_links = links != 0; pthread_mutex_unlock(&g_cx);
}

/* ------------------------------------------------------------------ unlocking a hoster's link */
int ptdl_cloud_unlock(const char *link, char *out, size_t cap)
{
    int order[CL_N], n = 0;
    pthread_mutex_lock(&g_cx);
    if (g_opt_links)
        for (int p = 0; p < CL_N; ++p)
            if (k_def[p].can_unlock && active(p) && g_acc[p].state != 2) order[n++] = p;
    pthread_mutex_unlock(&g_cx);
    for (int i = 0; i < n; ++i)
    {
        const int p = order[i];
        cl_file f; memset(&f, 0, sizeof f);
        int ok = -1;
        if (p == RD || p == AD) { snprintf(f.ref, sizeof f.ref, "%s", link); ok = cl_url(p, &f); }
        else if (p == PM)
        {
            char e[2200], body[2400]; enc(link, e, sizeof e); snprintf(body, sizeof body, "src=%s", e);
            cJSON *j = call(p, "POST", "/transfer/directdl", body, NULL);
            const cJSON *c = cJSON_GetArrayItem(jo(j, "content"), 0);
            if (js(c, "link")[0]) { snprintf(f.url, sizeof f.url, "%s", js(c, "link")); ok = 0; }
            cJSON_Delete(j);
        }
        else if (p == DL)
        {
            char e[2200], body[2400]; enc(link, e, sizeof e); snprintf(body, sizeof body, "url=%s", e);
            cJSON *j = call(p, "POST", "/downloader/add", body, NULL);
            if (js(jo(j, "value"), "downloadUrl")[0]) { snprintf(f.url, sizeof f.url, "%s", js(jo(j, "value"), "downloadUrl")); ok = 0; }
            cJSON_Delete(j);
        }
        if (ok == 0 && f.url[0])
        {
            snprintf(out, cap, "%s", f.url);
            ppdl_log("cloud: link unlocked by %s", k_def[p].name);
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ search results the cloud already has */
static int btih_hex(const char *link, char *out41)
{
    const char *x = strcasestr(link, "xt=urn:btih:");
    if (!x) return -1;
    x += 12;
    size_t n = strcspn(x, "&");
    if (n != 40) return -1; /* base32 hashes are rare in results: left alone */
    for (size_t i = 0; i < 40; ++i) out41[i] = (char)tolower((unsigned char)x[i]);
    out41[40] = 0;
    return 0;
}
void ptdl_cloud_mark_cached(ptdl_hit *hits, int n)
{
    for (int i = 0; i < n; ++i) hits[i].cloud[0] = 0;
    int ps[CL_N], np = 0;
    pthread_mutex_lock(&g_cx);
    for (int p = 0; p < CL_N; ++p) if (k_def[p].can_cache && active(p)) ps[np++] = p;
    pthread_mutex_unlock(&g_cx);
    if (!np || n <= 0) return;
    static char hx[100][41];
    int idx[100], m = 0;
    for (int i = 0; i < n && m < 100; ++i)
        if (btih_hex(hits[i].link, hx[m]) == 0) idx[m++] = i;
    if (!m) return;
    for (int k = 0; k < np; ++k)
    {
        const int p = ps[k];
        static char q[100 * 52 + 64];
        cJSON *j = NULL;
        if (p == PM)
        {
            size_t o = 0; q[0] = 0;
            for (int i = 0; i < m; ++i) o += (size_t)snprintf(q + o, sizeof q - o, "%sitems%%5B%%5D=%s", i ? "&" : "/cache/check?", hx[i]);
            j = call(p, "GET", q, NULL, NULL);
            const cJSON *r = jo(j, "response");
            for (int i = 0; i < m && i < cJSON_GetArraySize(r); ++i)
                if (cJSON_IsTrue(cJSON_GetArrayItem(r, i)) && !hits[idx[i]].cloud[0]) snprintf(hits[idx[i]].cloud, sizeof hits[idx[i]].cloud, "%s", k_def[p].name);
        }
        else if (p == TB || p == DL)
        {
            size_t o = (size_t)snprintf(q, sizeof q, p == TB ? "/torrents/checkcached?format=object&hash=" : "/seedbox/cached?url=");
            for (int i = 0; i < m; ++i) o += (size_t)snprintf(q + o, sizeof q - o, "%s%s", i ? "," : "", hx[i]);
            j = call(p, "GET", q, NULL, NULL);
            const cJSON *d = jo(j, p == TB ? "data" : "value");
            for (int i = 0; i < m; ++i)
            {
                int hit = 0;
                if (cJSON_IsObject(d))
                {
                    const cJSON *e = jo(d, hx[i]);
                    if (!e) { char up[41]; for (int c = 0; c < 41; ++c) up[c] = (char)toupper((unsigned char)hx[i][c]); e = jo(d, up); }
                    hit = e && !cJSON_IsNull(e) && !cJSON_IsFalse(e);
                }
                else if (cJSON_IsArray(d))
                    for (int a = 0; a < cJSON_GetArraySize(d) && !hit; ++a) hit = !strcasecmp(js(cJSON_GetArrayItem(d, a), "hash"), hx[i]);
                if (hit && !hits[idx[i]].cloud[0]) snprintf(hits[idx[i]].cloud, sizeof hits[idx[i]].cloud, "%s", k_def[p].name);
            }
        }
        else if (p == OC)
        {
            size_t o = (size_t)snprintf(q, sizeof q, "{\"hashes\":[");
            for (int i = 0; i < m; ++i) o += (size_t)snprintf(q + o, sizeof q - o, "%s\"%s\"", i ? "," : "", hx[i]);
            snprintf(q + o, sizeof q - o, "]}");
            j = call(p, "JSON", "/cache", q, NULL);
            const cJSON *c = jo(j, "cachedItems");
            for (int a = 0; a < cJSON_GetArraySize(c); ++a)
            {
                const cJSON *h = cJSON_GetArrayItem(c, a);
                for (int i = 0; i < m; ++i)
                    if (cJSON_IsString(h) && !strcasecmp(h->valuestring, hx[i]) && !hits[idx[i]].cloud[0]) snprintf(hits[idx[i]].cloud, sizeof hits[idx[i]].cloud, "%s", k_def[p].name);
            }
        }
        cJSON_Delete(j);
    }
}

/* ------------------------------------------------------------------ a .torrent's magnet (bencode + SHA-1) */
typedef struct { uint32_t h[5]; uint64_t len; unsigned char buf[64]; size_t bl; } sha1c;
#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
static void sha1_block(sha1c *c, const unsigned char *b)
{
    uint32_t w[80], a = c->h[0], bb = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4];
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)b[i * 4] << 24 | (uint32_t)b[i * 4 + 1] << 16 | (uint32_t)b[i * 4 + 2] << 8 | b[i * 4 + 3];
    for (int i = 16; i < 80; ++i) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; ++i)
    {
        uint32_t f, k;
        if (i < 20) { f = (bb & cc) | (~bb & d); k = 0x5A827999; }
        else if (i < 40) { f = bb ^ cc ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (bb & cc) | (bb & d) | (cc & d); k = 0x8F1BBCDC; }
        else { f = bb ^ cc ^ d; k = 0xCA62C1D6; }
        const uint32_t t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = cc; cc = ROL(bb, 30); bb = a; a = t;
    }
    c->h[0] += a; c->h[1] += bb; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}
static void sha1(const unsigned char *p, size_t n, unsigned char out[20])
{
    sha1c c = {{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, 0, {0}, 0};
    c.len = (uint64_t)n * 8;
    while (n >= 64) { sha1_block(&c, p); p += 64; n -= 64; }
    unsigned char last[128] = {0};
    memcpy(last, p, n); last[n] = 0x80;
    const size_t tot = n + 1 + 8 <= 64 ? 64 : 128;
    for (int i = 0; i < 8; ++i) last[tot - 1 - i] = (unsigned char)(c.len >> (8 * i));
    sha1_block(&c, last);
    if (tot == 128) sha1_block(&c, last + 64);
    for (int i = 0; i < 5; ++i) { out[i * 4] = (unsigned char)(c.h[i] >> 24); out[i * 4 + 1] = (unsigned char)(c.h[i] >> 16); out[i * 4 + 2] = (unsigned char)(c.h[i] >> 8); out[i * 4 + 3] = (unsigned char)c.h[i]; }
}
/* the end of the bencoded value at p (one past it), or NULL */
static const unsigned char *bskip(const unsigned char *p, const unsigned char *e, int depth)
{
    if (p >= e || depth > 64) return NULL;
    if (*p == 'i') { while (p < e && *p != 'e') ++p; return p < e ? p + 1 : NULL; }
    if (*p == 'l' || *p == 'd')
    {
        ++p;
        while (p < e && *p != 'e') { p = bskip(p, e, depth + 1); if (!p) return NULL; }
        return p < e ? p + 1 : NULL;
    }
    if (*p >= '0' && *p <= '9')
    {
        size_t n = 0;
        while (p < e && *p >= '0' && *p <= '9') n = n * 10 + (size_t)(*p++ - '0');
        if (p >= e || *p != ':' || (size_t)(e - p - 1) < n) return NULL;
        return p + 1 + n;
    }
    return NULL;
}
int ptdl_cloud_magnet_of(const unsigned char *d, size_t n, char *out, size_t cap)
{
    const unsigned char *e = d + n, *p = d;
    if (!d || n < 10 || *p != 'd') return -1;
    ++p;
    while (p < e && *p != 'e')
    {
        const unsigned char *k = p, *kv = bskip(p, e, 0);
        if (!kv) return -1;
        const unsigned char *ve = bskip(kv, e, 0);
        if (!ve) return -1;
        if (kv - k == 6 && !memcmp(k, "4:info", 6))
        {
            unsigned char h[20]; sha1(kv, (size_t)(ve - kv), h);
            char name[200] = "";
            const unsigned char *q = kv + 1; /* the info dictionary's "name" */
            while (q < ve - 1 && *q != 'e')
            {
                const unsigned char *qk = q, *qv = bskip(q, ve, 0); if (!qv) break;
                const unsigned char *qe = bskip(qv, ve, 0); if (!qe) break;
                if (qv - qk == 6 && !memcmp(qk, "4:name", 6))
                {
                    size_t ln = 0; const unsigned char *s = qv;
                    while (*s >= '0' && *s <= '9') ln = ln * 10 + (size_t)(*s++ - '0');
                    ++s;
                    if (ln >= sizeof name) ln = sizeof name - 1;
                    memcpy(name, s, ln); name[ln] = 0;
                }
                q = qe;
            }
            char en[600]; enc(name, en, sizeof en);
            size_t o = (size_t)snprintf(out, cap, "magnet:?xt=urn:btih:");
            for (int i = 0; i < 20 && o + 3 < cap; ++i) o += (size_t)snprintf(out + o, cap - o, "%02x", h[i]);
            if (name[0] && o + 4 < cap) snprintf(out + o, cap - o, "&dn=%s", en);
            return 0;
        }
        p = ve;
    }
    return -1;
}

/* ------------------------------------------------------------------ the cloud's own files (browsing) */
typedef struct { char kind; char id[1100]; long long size; int pct; char status[32]; char name[256]; } cl_item;
static int cl_list(int p, const char *parent, cl_item *out, int max)
{
    int n = 0; cJSON *j = NULL; char path[400];
    const int root = !parent || !parent[0] || !strcmp(parent, "0");
    if (!root && p != PM && p != PIO)
    {   /* a torrent / transfer: its files */
        static cl_file fs[CL_MAX_FILES];
        char nm[256] = "";
        const int nf = cl_files(p, parent, p == PIO ? "t" : NULL, fs, CL_MAX_FILES, nm, sizeof nm);
        for (int i = 0; i < nf && n < max; ++i)
        {
            cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'f'; it->size = fs[i].size; it->pct = 100;
            const char *slash = strrchr(fs[i].path, '/');
            const char *nmp = fs[i].path[0] ? fs[i].path : "file";
            const size_t cl = strlen(nm);
            if (cl && !strncmp(nmp, nm, cl) && nmp[cl] == '/') nmp += cl + 1; /* inside the torrent's own folder */
            snprintf(it->name, sizeof it->name, "%s", nmp);
            (void)slash;
            /* how to get it again: the container and the file's place in it */
            snprintf(it->id, sizeof it->id, "%s|%d", parent, i);
        }
        return n;
    }
    switch (p)
    {
    case RD:
        j = call(p, "GET", "/rest/1.0/torrents?limit=100", NULL, NULL);
        for (int i = 0; i < cJSON_GetArraySize(j) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(j, i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'd'; snprintf(it->id, sizeof it->id, "%s", js(e, "id")); snprintf(it->name, sizeof it->name, "%s", js(e, "filename"));
            it->size = (long long)jn(e, "bytes"); it->pct = (int)jn(e, "progress"); snprintf(it->status, sizeof it->status, "%s", js(e, "status"));
        }
        break;
    case AD:
    {
        j = call(p, "POST", "/v4.1/magnet/status?agent=" CL_AGENT, "", NULL);
        const cJSON *mm = jo(jo(j, "data"), "magnets");
        for (int i = 0; i < cJSON_GetArraySize(mm) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(mm, i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'd'; jid(e, "id", it->id, sizeof it->id); snprintf(it->name, sizeof it->name, "%s", js(e, "filename"));
            it->size = (long long)jn(e, "size"); it->pct = jn(e, "statusCode") == 4 ? 100 : it->size > 0 ? (int)(100.0 * jn(e, "downloaded") / (double)it->size) : 0;
            snprintf(it->status, sizeof it->status, "%s", js(e, "status"));
        }
        break;
    }
    case PM:
    {
        snprintf(path, sizeof path, root ? "/folder/list" : "/folder/list?id=%s", parent);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *c = jo(j, "content");
        for (int i = 0; i < cJSON_GetArraySize(c) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(c, i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            const int dir = !strcmp(js(e, "type"), "folder");
            it->kind = dir ? 'd' : 'f'; it->pct = 100; it->size = (long long)jn(e, "size");
            snprintf(it->name, sizeof it->name, "%s", js(e, "name"));
            if (dir) snprintf(it->id, sizeof it->id, "%s", js(e, "id")); else snprintf(it->id, sizeof it->id, "L:%s", js(e, "link"));
        }
        break;
    }
    case TB:
        j = call(p, "GET", "/torrents/mylist?bypass_cache=true", NULL, NULL);
        for (int i = 0; i < cJSON_GetArraySize(jo(j, "data")) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(jo(j, "data"), i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'd'; jid(e, "id", it->id, sizeof it->id); snprintf(it->name, sizeof it->name, "%s", js(e, "name"));
            it->size = (long long)jn(e, "size"); it->pct = (int)(jn(e, "progress") * 100); snprintf(it->status, sizeof it->status, "%s", js(e, "download_state"));
        }
        break;
    case DL:
        j = call(p, "GET", "/seedbox/list", NULL, NULL);
        for (int i = 0; i < cJSON_GetArraySize(jo(j, "value")) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(jo(j, "value"), i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'd'; jid(e, "id", it->id, sizeof it->id); snprintf(it->name, sizeof it->name, "%s", js(e, "name"));
            it->size = (long long)jn(e, "totalSize"); it->pct = (int)jn(e, "downloadPercent");
        }
        break;
    case OC:
        j = call(p, "GET", "/cloud/history", NULL, NULL);
        for (int i = 0; i < cJSON_GetArraySize(j) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(j, i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            it->kind = 'd'; snprintf(it->id, sizeof it->id, "%s", js(e, "requestId")); snprintf(it->name, sizeof it->name, "%s", js(e, "fileName"));
            it->size = (long long)jn(e, "fileSize"); it->pct = !strcmp(js(e, "status"), "downloaded") ? 100 : 0; snprintf(it->status, sizeof it->status, "%s", js(e, "status"));
        }
        break;
    case PIO:
    {
        snprintf(path, sizeof path, "/files/list?parent_id=%s", root ? "0" : parent);
        j = call(p, "GET", path, NULL, NULL);
        const cJSON *c = jo(j, "files");
        for (int i = 0; i < cJSON_GetArraySize(c) && n < max; ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(c, i); cl_item *it = &out[n++]; memset(it, 0, sizeof *it);
            char fid[40]; jid(e, "id", fid, sizeof fid);
            const int dir = !strcmp(js(e, "file_type"), "FOLDER");
            it->kind = dir ? 'd' : 'f'; it->pct = 100; it->size = (long long)jn(e, "size");
            snprintf(it->name, sizeof it->name, "%s", js(e, "name"));
            if (dir) snprintf(it->id, sizeof it->id, "%s", fid); else snprintf(it->id, sizeof it->id, "P:%s", fid);
        }
        break;
    }
    }
    cJSON_Delete(j);
    return n;
}
int ptdl_cloud_get(const char *prov, const char *kind, const char *item, const char *dir, int paused)
{
    const int p = prov_of(prov);
    if (p < 0 || !item || !*item) return -1;
    static cl_file fs[CL_MAX_FILES];
    static pthread_mutex_t gm = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&gm);
    char d[300]; snprintf(d, sizeof d, "%s", dir && *dir ? dir : "/data/download");
    int q = -1;
    if (kind && kind[0] == 'f')
    {
        cl_file f; memset(&f, 0, sizeof f);
        const char *bar = strrchr(item, '|');
        if (bar && strncmp(item, "L:", 2) && strncmp(item, "P:", 2))
        {   /* a file of a torrent: its container's listing, then the file */
            char cont[1100]; snprintf(cont, sizeof cont, "%.*s", (int)(bar - item), item);
            const int k = atoi(bar + 1);
            const int n = cl_files(p, cont, p == PIO ? "t" : NULL, fs, CL_MAX_FILES, NULL, 0);
            if (k >= 0 && k < n) f = fs[k];
        }
        else snprintf(f.ref, sizeof f.ref, "%s", item);
        if (f.ref[0] || f.url[0])
        {
            if (!f.path[0] && !strncmp(item, "L:", 2))
            {
                const char *sl = strrchr(item, '/');
                int ol = 0; char *dec = curl_easy_unescape(NULL, sl ? sl + 1 : "file", 0, &ol);
                snprintf(f.path, sizeof f.path, "%.*s", (int)strcspn(dec ? dec : "file", "?"), dec ? dec : "file"); curl_free(dec);
            }
            const char *sl = strrchr(f.path, '/');
            if (sl) memmove(f.path, sl + 1, strlen(sl + 1) + 1); /* one file: straight into the folder */
            q = queue_files(p, &f, 1, d, NULL, paused);
        }
    }
    else
    {
        char nm[256] = "";
        const int n = cl_files(p, item, p == PIO ? NULL : NULL, fs, CL_MAX_FILES, nm, sizeof nm);
        q = n > 0 ? queue_files(p, fs, n, d, nm[0] ? nm : "Cloud", paused) : -1;
    }
    pthread_mutex_unlock(&gm);
    ppdl_log("cloud: %s: %d file(s) from the cloud -> %s", k_def[p].name, q, d);
    return q;
}

/* ------------------------------------------------------------------ what the app and the panel see */
static const char *state_word(const cl_acct *a)
{
    return !a->token[0] ? "none" : a->state == 3 ? "error" : a->state == 2 ? "expired" : "ok";
}
static void tabless(char *s) { for (; *s; ++s) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' '; }
static void json_str(char **b, size_t *n, size_t *cap, const char *s)
{
    for (int pass = 0; pass < 1; ++pass)
    {
        size_t need = *n + strlen(s) * 6 + 4;
        if (need > *cap) { size_t c = *cap ? *cap : 1024; while (c < need) c *= 2; char *q = realloc(*b, c); if (!q) return; *b = q; *cap = c; }
        char *o = *b + *n; *o++ = '"';
        for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        {
            if (*p == '"' || *p == '\\') { *o++ = '\\'; *o++ = (char)*p; }
            else if (*p < 32) { o += sprintf(o, "\\u%04x", *p); }
            else *o++ = (char)*p;
        }
        *o++ = '"'; *o = 0; *n = (size_t)(o - *b);
    }
}
static void jprintf(char **b, size_t *n, size_t *cap, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    char tmp[1200]; const int k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    size_t need = *n + (size_t)k + 1;
    if (need > *cap) { size_t c = *cap ? *cap : 1024; while (c < need) c *= 2; char *q = realloc(*b, c); if (!q) return; *b = q; *cap = c; }
    memcpy(*b + *n, tmp, (size_t)k + 1); *n += (size_t)k;
}
char *ptdl_cloud_accounts_json(void)
{
    char *b = NULL; size_t n = 0, cap = 0;
    jprintf(&b, &n, &cap, "{\"opts\":{\"torrents\":%d,\"links\":%d},\"accounts\":[", g_opt_tr, g_opt_links);
    pthread_mutex_lock(&g_cx);
    const long long now = (long long)time(NULL);
    for (int p = 0; p < CL_N; ++p)
    {
        const cl_acct *a = &g_acc[p];
        jprintf(&b, &n, &cap, "%s{\"id\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"state\":\"%s\",\"on\":%d,\"premium\":%lld,\"cache\":%d,\"user\":", p ? "," : "", k_def[p].id, k_def[p].name,
                k_def[p].code_login ? "code" : "key", state_word(a), a->on, a->premium, k_def[p].can_cache);
        json_str(&b, &n, &cap, a->user);
        jprintf(&b, &n, &cap, ",\"note\":"); json_str(&b, &n, &cap, a->note);
        jprintf(&b, &n, &cap, ",\"key_page\":"); json_str(&b, &n, &cap, k_def[p].key_page);
        jprintf(&b, &n, &cap, ",\"login\":%d,\"code\":", a->login); json_str(&b, &n, &cap, a->login == 1 ? a->ucode : "");
        jprintf(&b, &n, &cap, ",\"vurl\":"); json_str(&b, &n, &cap, a->login == 1 ? a->vurl : "");
        jprintf(&b, &n, &cap, ",\"qurl\":"); json_str(&b, &n, &cap, a->login == 1 ? a->qurl : "");
        jprintf(&b, &n, &cap, ",\"left\":%lld,\"login_err\":", a->login ? a->login_until - now : 0); json_str(&b, &n, &cap, a->login_err);
        jprintf(&b, &n, &cap, "}");
    }
    pthread_mutex_unlock(&g_cx);
    jprintf(&b, &n, &cap, "]}");
    return b;
}
char *ptdl_cloud_jobs_json(void)
{
    char *b = calloc(1, 1); size_t n = 0, cap = 1;
    static const char *kPh[] = {"queued", "active", "queued", "done", "done", "error"};
    pthread_mutex_lock(&g_cx);
    for (int i = 0; i < CL_JOBS; ++i)
    {
        const cl_job *j = &g_job[i];
        if (!j->used) continue;
        jprintf(&b, &n, &cap, ",{\"id\":\"c%d\",\"kind\":\"cloud\",\"state\":\"%s\",\"phase\":%d,\"progress\":%d,\"total\":%lld,\"kbps\":%.0f,\"prov\":\"%s\",\"label\":",
                j->id, kPh[j->phase < 0 || j->phase > 5 ? 0 : j->phase], j->phase, j->pct, j->size, (double)j->kbps, k_def[j->prov].name);
        json_str(&b, &n, &cap, j->name);
        jprintf(&b, &n, &cap, ",\"dest\":"); json_str(&b, &n, &cap, j->dir);
        jprintf(&b, &n, &cap, ",\"err\":"); json_str(&b, &n, &cap, j->err);
        jprintf(&b, &n, &cap, "}");
    }
    pthread_mutex_unlock(&g_cx);
    return b;
}
char *ptdl_cloud_list_json(const char *prov, const char *parent)
{
    const int p = prov_of(prov);
    char *b = NULL; size_t n = 0, cap = 0;
    if (p < 0 || !active(p)) { jprintf(&b, &n, &cap, "{\"ok\":0,\"items\":[]}"); return b; }
    static cl_item items[200];
    static pthread_mutex_t lm = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lm);
    const int k = cl_list(p, parent, items, 200);
    jprintf(&b, &n, &cap, "{\"ok\":1,\"items\":[");
    for (int i = 0; i < k; ++i)
    {
        jprintf(&b, &n, &cap, "%s{\"kind\":\"%c\",\"size\":%lld,\"pct\":%d,\"id\":", i ? "," : "", items[i].kind, items[i].size, items[i].pct);
        json_str(&b, &n, &cap, items[i].id);
        jprintf(&b, &n, &cap, ",\"status\":"); json_str(&b, &n, &cap, items[i].status);
        jprintf(&b, &n, &cap, ",\"name\":"); json_str(&b, &n, &cap, items[i].name);
        jprintf(&b, &n, &cap, "}");
    }
    pthread_mutex_unlock(&lm);
    jprintf(&b, &n, &cap, "]}");
    return b;
}
char *ptdl_cloud_account_action(const char *prov, const char *action, const char *value)
{
    const int p = prov_of(prov);
    char *b = NULL; size_t n = 0, cap = 0;
    if (p < 0) { jprintf(&b, &n, &cap, "{\"ok\":0,\"err\":\"unknown service\"}"); return b; }
    char out[1200] = "";
    int ok = 1;
    if (!strcmp(action, "login")) { login_start(p, out, sizeof out); ok = strncmp(out, "ERR", 3) != 0; }
    else if (!strcmp(action, "key")) { ok = login_key(p, value, out, sizeof out) == 0; }
    else if (!strcmp(action, "off"))
    {
        pthread_mutex_lock(&g_cx); memset(&g_acc[p], 0, sizeof g_acc[p]); acc_save(); pthread_mutex_unlock(&g_cx);
        ppdl_log("cloud: %s signed out", k_def[p].name);
    }
    else if (!strcmp(action, "use")) { pthread_mutex_lock(&g_cx); g_acc[p].on = value && atoi(value) != 0; acc_save(); pthread_mutex_unlock(&g_cx); }
    else if (!strcmp(action, "cancel")) { pthread_mutex_lock(&g_cx); g_acc[p].login = 0; pthread_mutex_unlock(&g_cx); }
    else ok = 0;
    out[strcspn(out, "\n")] = 0;
    jprintf(&b, &n, &cap, "{\"ok\":%d,\"msg\":", ok); json_str(&b, &n, &cap, out); jprintf(&b, &n, &cap, "}");
    return b;
}
void ptdl_cloud_job_cmd(const char *verb, int id)
{
    pthread_mutex_lock(&g_cx);
    for (int i = 0; i < CL_JOBS; ++i)
    {
        cl_job *j = &g_job[i];
        if (!j->used || j->id != id) continue;
        if (!strcmp(verb, "remove") || !strcmp(verb, "cancel")) { j->used = 0; jobs_save(); }
        else if (!strcmp(verb, "torrent") && j->phase < 3) job_to_torrent(j, "Asked for");
        else if (!strcmp(verb, "retry") && j->phase == 5) { j->phase = 0; j->err[0] = 0; j->added = j->changed = (long long)time(NULL); jobs_save(); }
        else if (!strcmp(verb, "pause")) j->paused = 1;
        else if (!strcmp(verb, "resume")) j->paused = 0;
    }
    pthread_mutex_unlock(&g_cx);
}

/* ------------------------------------------------------------------ the control port */
int ptdl_cloud_control(int fd, const char *line, void (*reply)(int, const char *))
{
    char out[2600];
    if (!strcmp(line, "ACCTS"))
    {
        pthread_mutex_lock(&g_cx);
        const long long now = (long long)time(NULL);
        snprintf(out, sizeof out, "OPTS\t%d\t%d\n", g_opt_tr, g_opt_links);
        reply(fd, out);
        for (int p = 0; p < CL_N; ++p)
        {
            const cl_acct *a = &g_acc[p];
            char user[96], note[160], login[900];
            snprintf(user, sizeof user, "%s", a->user); snprintf(note, sizeof note, "%s", a->login_err[0] && !a->login ? a->login_err : a->note);
            tabless(user); tabless(note);
            if (a->login == 1) snprintf(login, sizeof login, "code %s %s %s %lld", a->ucode, a->vurl, a->qurl, a->login_until - now);
            else if (a->login == 2) snprintf(login, sizeof login, "key %s %lld", k_def[p].key_page, a->login_until - now);
            else login[0] = 0;
            snprintf(out, sizeof out, "%s\t%s\t%s\t%s\t%lld\t%d\t%s\t%s\t%s\t%d\n", k_def[p].id, k_def[p].name, state_word(a), user, a->premium, a->on,
                     k_def[p].code_login ? "code" : "key", note, login, k_def[p].can_cache);
            reply(fd, out);
        }
        pthread_mutex_unlock(&g_cx);
        reply(fd, ".\n");
        return 1;
    }
    if (!strncmp(line, "ACCLOGIN\t", 9))
    {
        const int p = prov_of(line + 9);
        if (p < 0) reply(fd, "ERR\tunknown service\n");
        else { login_start(p, out, sizeof out); reply(fd, out); }
        return 1;
    }
    if (!strncmp(line, "ACCLSTAT\t", 9))
    {
        const int p = prov_of(line + 9);
        pthread_mutex_lock(&g_cx);
        if (p < 0) snprintf(out, sizeof out, "NONE\n");
        else if (g_acc[p].login) snprintf(out, sizeof out, "WAIT\t%lld\n", g_acc[p].login_until - (long long)time(NULL));
        else if (g_acc[p].login_err[0] && g_acc[p].state != 1) snprintf(out, sizeof out, "ERR\t%s\n", g_acc[p].login_err);
        else if (g_acc[p].token[0]) snprintf(out, sizeof out, "OK\t%s\n", g_acc[p].user);
        else snprintf(out, sizeof out, "NONE\n");
        pthread_mutex_unlock(&g_cx);
        reply(fd, out);
        return 1;
    }
    if (!strncmp(line, "ACCKEY\t", 7))
    {
        char id[16] = ""; const char *t = strchr(line + 7, '\t');
        if (!t) { reply(fd, "ERR\tno key\n"); return 1; }
        snprintf(id, sizeof id, "%.*s", (int)(t - line - 7), line + 7);
        const int p = prov_of(id);
        char why[200];
        if (p < 0) reply(fd, "ERR\tunknown service\n");
        else if (login_key(p, t + 1, why, sizeof why) == 0) { snprintf(out, sizeof out, "OK\t%s\n", why); reply(fd, out); }
        else { snprintf(out, sizeof out, "ERR\t%s\n", why); reply(fd, out); }
        return 1;
    }
    if (!strncmp(line, "ACCOFF\t", 7)) { char *r = ptdl_cloud_account_action(line + 7, "off", ""); free(r); reply(fd, "OK\n"); return 1; }
    if (!strncmp(line, "ACCCANCEL\t", 10)) { char *r = ptdl_cloud_account_action(line + 10, "cancel", ""); free(r); reply(fd, "OK\n"); return 1; }
    if (!strncmp(line, "ACCUSE\t", 7))
    {
        char id[16] = ""; int on = 1; sscanf(line + 7, "%15[^\t]\t%d", id, &on);
        char v[4]; snprintf(v, sizeof v, "%d", on);
        char *r = ptdl_cloud_account_action(id, "use", v); free(r);
        reply(fd, "OK\n");
        return 1;
    }
    if (!strncmp(line, "CLOUD\t", 6))
    {
        char id[16] = "", parent[1100] = "";
        sscanf(line + 6, "%15[^\t]\t%1099[^\n]", id, parent);
        const int p = prov_of(id);
        if (p >= 0 && active(p))
        {
            static cl_item items[200];
            static pthread_mutex_t lm = PTHREAD_MUTEX_INITIALIZER;
            pthread_mutex_lock(&lm);
            const int k = cl_list(p, parent, items, 200);
            for (int i = 0; i < k; ++i)
            {
                tabless(items[i].name); tabless(items[i].status);
                snprintf(out, sizeof out, "%c\t%s\t%lld\t%d\t%s\t%s\n", items[i].kind, items[i].id, items[i].size, items[i].pct, items[i].status, items[i].name);
                reply(fd, out);
            }
            pthread_mutex_unlock(&lm);
        }
        reply(fd, ".\n");
        return 1;
    }
    if (!strncmp(line, "CLOUDGET\t", 9))
    {   /* CLOUDGET \t id \t d|f \t item \t folder \t paused */
        char tmp[3000]; snprintf(tmp, sizeof tmp, "%s", line + 9);
        char *f[5] = {0}; int k = 0;
        for (char *s = tmp; k < 5 && s; ++k) { f[k] = s; char *t = strchr(s, '\t'); if (t) { *t = 0; s = t + 1; } else s = NULL; }
        if (k < 3) { reply(fd, "ERR\targuments\n"); return 1; }
        const int q = ptdl_cloud_get(f[0], f[1], f[2], k > 3 ? f[3] : "", k > 4 ? atoi(f[4]) : 0);
        snprintf(out, sizeof out, q > 0 ? "OK %d\n" : "ERR\tnothing could be fetched\n", q);
        reply(fd, out);
        return 1;
    }
    if (!strcmp(line, "CJOBS"))
    {
        pthread_mutex_lock(&g_cx);
        for (int i = 0; i < CL_JOBS; ++i)
        {
            const cl_job *j = &g_job[i];
            if (!j->used) continue;
            char name[256], err[200]; snprintf(name, sizeof name, "%s", j->name); snprintf(err, sizeof err, "%s", j->err); tabless(name); tabless(err);
            snprintf(out, sizeof out, "%d\t%s\t%d\t%d\t%lld\t%.0f\t%s\t%s\t%s\n", j->id, k_def[j->prov].name, j->phase, j->pct, j->size, (double)j->kbps, name, err, j->dir);
            reply(fd, out);
        }
        pthread_mutex_unlock(&g_cx);
        reply(fd, ".\n");
        return 1;
    }
    if (!strncmp(line, "CJOB\t", 5))
    {
        char verb[16] = ""; int id = -1; sscanf(line + 5, "%15[^\t]\t%d", verb, &id);
        ptdl_cloud_job_cmd(verb, id);
        reply(fd, "OK\n");
        return 1;
    }
    return 0;
}
