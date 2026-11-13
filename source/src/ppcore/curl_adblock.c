/*
 * curl_adblock.c — PS Play v1.005: list-based ad/tracker blocking at the network layer.
 *
 * Idea from Helium (imputnet/helium), which ships uBlock Origin with full filter
 * lists. Here only the part that works without running scripts in the page:
 * blocking whole domains. The Northstar engine already refuses ~55 ad hosts
 * (patch northstar-v1005-adblock in net.c); this extends it to thousands of
 * domains WITHOUT rebuilding the engine, by wrapping curl_easy_setopt (linker
 * --wrap, like curl_net_tune.c): when CURLOPT_URL points to a listed host, the
 * URL is swapped for one that curl refuses at once (unsupported protocol), so
 * no connection is ever opened.
 *
 * Lists: a built-in core list, plus <data>/config/adblock_list.txt, which PS Play
 * downloads (Peter Lowe's ad server list) and which accepts three formats, one
 * rule per line: a plain domain, a hosts line ("0.0.0.0 domain"), or a uBlock
 * network rule "||domain^" (rules with paths, wildcards, exceptions or narrowing
 * options are skipped: blocking their whole domain would break sites).
 * A listed domain also blocks its subdomains.
 *
 * Switch: <data>/config/adblock.txt holding "0" turns it off (the same file the
 * engine's own blocker reads). curl is shared by the whole app, so the filter
 * also applies to downloads and the store - which never use ad domains.
 *
 * Build: tools/build.sh greps for __wrap_curl_easy_setopt in this file and adds
 * --wrap=curl_easy_setopt.
 */
/* v1.005 build 32: the curl hook is OFF while the build-31 "app does not start" report is checked.
 * Set to 1 to hook curl_easy_setopt again (tools/build.sh adds --wrap=curl_easy_setopt only then). */
#define PP_ADBLOCK_WRAP 1
#define CURL_DISABLE_TYPECHECK 1
#include <curl/curl.h>

#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if PP_ADBLOCK_WRAP
extern CURLcode __real_curl_easy_setopt(CURL *handle, CURLoption option, ...);
#endif
extern const char *ppdata_root(void); /* src/ppcore/app_paths.c */
extern void pp_log_write(const char *page, const char *fn, const char *fmt, ...);

#define PP_ADB_MAX_DOMAINS 200000
#define PP_ADB_MAX_FILE    (8u << 20)

/* Core list: works before any download. Biggest ad/tracking networks. */
static const char *const kCore[] = {
    "doubleclick.net", "googlesyndication.com", "googleadservices.com", "google-analytics.com",
    "googletagmanager.com", "googletagservices.com", "adservice.google.com", "amazon-adsystem.com",
    "adnxs.com", "adsrvr.org", "rubiconproject.com", "pubmatic.com", "criteo.com", "criteo.net",
    "taboola.com", "outbrain.com", "scorecardresearch.com", "quantserve.com", "moatads.com",
    "adform.net", "casalemedia.com", "openx.net", "smartadserver.com", "yieldmo.com", "3lift.com",
    "bidswitch.net", "mathtag.com", "adroll.com", "bluekai.com", "demdex.net", "rlcdn.com",
    "serving-sys.com", "2mdn.net", "hotjar.com", "mixpanel.com", "segment.io", "branch.io",
    "appsflyer.com", "adjust.com", "onesignal.com", "propellerads.com", "popads.net", "popcash.net",
    "exoclick.com", "juicyads.com", "trafficjunky.com", "ad-maven.com", "mgid.com", "revcontent.com",
    "sharethrough.com", "teads.tv", "media.net", "zedo.com", "adcolony.com", "inmobi.com",
    "unityads.unity3d.com", "applovin.com", "chartboost.com", "vungle.com",
    NULL};

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static char **g_dom = NULL;      /* sorted, unique, lower case */
static int g_n = 0;
static int g_on = 1;
static int g_loaded = 0;
static unsigned long g_blocked = 0;

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int valid_domain(const char *d)
{
    int dot = 0, n = 0;
    for (const char *p = d; *p; ++p, ++n)
    {
        const char c = *p;
        if (c == '.') dot = 1;
        else if (!(isalnum((unsigned char)c) || c == '-' || c == '_')) return 0;
    }
    return dot && n >= 4 && n < 254 && d[0] != '.' && d[n - 1] != '.';
}

/* one line -> a domain in out (lower case), or 0 */
static int parse_rule(char *line, char *out, size_t cap)
{
    char *s = line;
    while (*s == ' ' || *s == '\t') ++s;
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    if (!n || s[0] == '#' || s[0] == '!' || s[0] == '[') return 0;
    if (strncmp(s, "@@", 2) == 0) return 0;
    char dom[256];
    if (strncmp(s, "||", 2) == 0) /* uBlock network rule */
    {
        const char *b = s + 2;
        const char *e = strchr(b, '^');
        if (!e) return 0;
        if (e[1] && strcmp(e + 1, "$third-party") != 0 && strcmp(e + 1, "$3p") != 0) return 0;
        const size_t l = (size_t)(e - b);
        if (l == 0 || l >= sizeof dom) return 0;
        memcpy(dom, b, l); dom[l] = 0;
    }
    else
    {
        char *sp = strpbrk(s, " \t");
        if (sp) /* hosts format: "0.0.0.0 domain" */
        {
            *sp = 0;
            if (strcmp(s, "0.0.0.0") && strcmp(s, "127.0.0.1") && strcmp(s, "::") && strcmp(s, "::1")) return 0;
            char *d = sp + 1;
            while (*d == ' ' || *d == '\t') ++d;
            char *end = strpbrk(d, " \t#");
            if (end) *end = 0;
            if (strlen(d) >= sizeof dom) return 0;
            strcpy(dom, d);
        }
        else
        {
            if (n >= sizeof dom) return 0;
            strcpy(dom, s);
        }
    }
    for (char *p = dom; *p; ++p) *p = (char)tolower((unsigned char)*p);
    if (!valid_domain(dom) || strcmp(dom, "localhost") == 0) return 0;
    if (strlen(dom) >= cap) return 0;
    strcpy(out, dom);
    return 1;
}

static void path_of(char *buf, size_t cap, const char *name)
{
    const char *root = ppdata_root();
    snprintf(buf, cap, "%s/config/%s", root && *root ? root : "/data/ps_play", name);
}

/* Builds a new table from the core list + the downloaded file, then swaps it in. */
void pp_adblock_reload(void)
{
    int cap = 4096, n = 0;
    char **v = (char **)malloc(sizeof(char *) * (size_t)cap);
    if (!v) return;
    for (int i = 0; kCore[i]; ++i)
        if (!strchr(kCore[i], '/')) v[n++] = strdup(kCore[i]);
    char path[512];
    path_of(path, sizeof path, "adblock_list.txt");
    FILE *f = fopen(path, "rb");
    if (f)
    {
        char line[1024], dom[256];
        size_t total = 0;
        while (fgets(line, sizeof line, f) && n < PP_ADB_MAX_DOMAINS)
        {
            total += strlen(line);
            if (total > PP_ADB_MAX_FILE) break;
            if (!parse_rule(line, dom, sizeof dom)) continue;
            if (n == cap)
            {
                char **nv = (char **)realloc(v, sizeof(char *) * (size_t)cap * 2);
                if (!nv) break;
                v = nv; cap *= 2;
            }
            v[n++] = strdup(dom);
        }
        fclose(f);
    }
    qsort(v, (size_t)n, sizeof(char *), cmp_str);
    int u = 0; /* unique */
    for (int i = 0; i < n; ++i)
    {
        if (!v[i]) continue;
        if (u > 0 && strcmp(v[u - 1], v[i]) == 0) { free(v[i]); continue; }
        v[u++] = v[i];
    }
    int on = 1;
    path_of(path, sizeof path, "adblock.txt");
    if ((f = fopen(path, "rb"))) { int x = 1; if (fscanf(f, "%d", &x) == 1) on = x != 0; fclose(f); }

    pthread_mutex_lock(&g_mx);
    char **old = g_dom; const int old_n = g_n;
    g_dom = v; g_n = u; g_on = on; g_loaded = 1;
    pthread_mutex_unlock(&g_mx);
    for (int i = 0; i < old_n; ++i) free(old[i]);
    free(old);
    pp_log_write("adblock", "pp_adblock_reload", "%d domains (%s), %s", u, path, on ? "on" : "off");
}

int pp_adblock_domains(void) { pthread_mutex_lock(&g_mx); const int n = g_n; pthread_mutex_unlock(&g_mx); return n; }
unsigned long pp_adblock_blocked(void) { return __atomic_load_n(&g_blocked, __ATOMIC_RELAXED); }

/* host of a URL, lower case, into out; 0 if none */
static int host_of(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    if (!p) return 0;
    p += 3;
    const char *at = NULL;
    for (const char *q = p; *q && *q != '/' && *q != '?' && *q != '#'; ++q)
        if (*q == '@') at = q;
    if (at) p = at + 1;
    size_t n = 0;
    while (p[n] && p[n] != '/' && p[n] != ':' && p[n] != '?' && p[n] != '#') ++n;
    if (n == 0 || n >= cap) return 0;
    for (size_t i = 0; i < n; ++i) out[i] = (char)tolower((unsigned char)p[i]);
    out[n] = 0;
    while (n && out[n - 1] == '.') out[--n] = 0;
    return n > 0;
}

static int listed(const char *host)
{
    /* the host itself, then each parent domain (never the bare TLD) */
    const char *h = host;
    while (h)
    {
        if (!strchr(h, '.')) break;
        const char *key = h;
        if (bsearch(&key, g_dom, (size_t)g_n, sizeof(char *), cmp_str)) return 1;
        h = strchr(h, '.');
        if (h) ++h;
    }
    return 0;
}

__attribute__((unused)) static int should_block(const char *url)
{
    if (!url) return 0;
    if (strncmp(url, "http", 4) != 0) return 0;
    if (!g_loaded) pp_adblock_reload();
    char host[256];
    if (!host_of(url, host, sizeof host)) return 0;
    pthread_mutex_lock(&g_mx);
    const int hit = g_on && g_n > 0 && listed(host);
    pthread_mutex_unlock(&g_mx);
    if (hit)
    {
        const unsigned long t = __atomic_add_fetch(&g_blocked, 1, __ATOMIC_RELAXED);
        if (t <= 50 || t % 500 == 0)
            pp_log_write("adblock", "curl", "blocked %s (total %lu)", host, t);
    }
    return hit;
}

#if PP_ADBLOCK_WRAP
/* Forwards one argument of the type the option range expects (see curl.h CURLOPTTYPE_*). */
typedef void (*pp_fnptr)(void);
CURLcode __wrap_curl_easy_setopt(CURL *handle, CURLoption option, ...)
{
    va_list ap;
    va_start(ap, option);
    CURLcode rc;
    const int o = (int)option;
    if (o < CURLOPTTYPE_OBJECTPOINT)
    {
        const long v = va_arg(ap, long);
        rc = __real_curl_easy_setopt(handle, option, v);
    }
    else if (o < CURLOPTTYPE_FUNCTIONPOINT)
    {
        void *v = va_arg(ap, void *);
        if (option == CURLOPT_URL && should_block((const char *)v))
            v = (void *)"blocked-by-psplay://adblock/"; /* curl: unsupported protocol, no connection */
        rc = __real_curl_easy_setopt(handle, option, v);
    }
    else if (o < CURLOPTTYPE_OFF_T)
    {
        pp_fnptr v = va_arg(ap, pp_fnptr);
        rc = __real_curl_easy_setopt(handle, option, v);
    }
    else if (o < CURLOPTTYPE_BLOB)
    {
        const curl_off_t v = va_arg(ap, curl_off_t);
        rc = __real_curl_easy_setopt(handle, option, v);
    }
    else
    {
        void *v = va_arg(ap, void *);
        rc = __real_curl_easy_setopt(handle, option, v);
    }
    va_end(ap);
    return rc;
}
#endif /* PP_ADBLOCK_WRAP */
