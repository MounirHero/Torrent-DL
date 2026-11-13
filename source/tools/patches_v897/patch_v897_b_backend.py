# v8.97 (b): web panel back end for the shop catalogs and the Stremio addons.
#  Shop: src/ppcore/webui_shop2.cpp (files/) gives the panel every catalog with the app's folders, section names and parser
#  (the old panel had five fixed slots PS5..PS1 while the app sorts sections by file name - EVOX showed as "PS5" - and the app
#  published only catalogs already opened on the console). Routes: GET /api/v2/shop/list, GET /api/v2/shop/items?s=&from=&n=&q=,
#  POST /api/v2/shop/add (url, name, replace; downloaded, checked with the app's parser, saved in /data/ps_play/catalogs),
#  POST /api/v2/shop/del (file, only in the console folder), POST /api/v2/shop/reload. After a change the app reloads its shop.
#  Stremio: the app owns the addons (/data/ps_play/stremio/addons.txt + active.txt; the old /api/stremio_addons read another
#  file). Commands sx|add|<url>, sx|del|<url>, sx|active|<url>, sx|up|<url>, sx|down|<url> rewrite them and reload; the app
#  publishes "stremio" (addons, names, state, resources, catalogs). GET /api/v2/fetch?u= fetches JSON for the panel when the
#  browser cannot reach an addon itself (CORS, http on an https panel).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copy(os.path.join(HERE, 'files', 'webui_shop2.cpp'), os.path.join(ROOT, 'src/ppcore/webui_shop2.cpp'))
c = load('src/ppcore/pp_webui.c')
helpers = r'''/* ================= v8.97: web panel back end - shop catalogs, Stremio fetch ================= */
#include <libavformat/avio.h>
#include <libavutil/dict.h>
/* GET through FFmpeg's avio (https included, as pp_epg.c); malloc'd body, *len; NULL on failure or over cap */
static char *wv2_http_get(const char *url, size_t cap, size_t *len)
{
    AVIOContext *ctx = NULL;
    AVDictionary *opts = NULL;
    av_dict_set(&opts, "timeout", "20000000", 0);
    av_dict_set(&opts, "rw_timeout", "20000000", 0);
    av_dict_set(&opts, "tls_verify", "0", 0);
    av_dict_set(&opts, "user_agent", "PSPlay/8.97", 0);
    const int rc = avio_open2(&ctx, url, AVIO_FLAG_READ, NULL, &opts);
    av_dict_free(&opts);
    if (rc < 0) return NULL;
    size_t n = 0, sz = 65536;
    char *b = (char *)malloc(sz + 1);
    while (b) {
        if (n == sz) {
            if (sz >= cap) { free(b); b = NULL; break; }
            sz = sz * 2 > cap ? cap : sz * 2;
            char *nb = (char *)realloc(b, sz + 1);
            if (!nb) { free(b); b = NULL; break; }
            b = nb;
        }
        const int r = avio_read(ctx, (unsigned char *)b + n, (int)(sz - n));
        if (r <= 0) break;
        n += (size_t)r;
    }
    avio_closep(&ctx);
    if (!b) return NULL;
    b[n] = 0;
    if (len) *len = n;
    return b;
}
/* a catalog file name from what the user typed (or the URL): letters, digits, unicode, space . _ - kept */
static void wv2_cat_name(const char *in, const char *url, char *out, size_t cap)
{
    char tmp[200] = {0};
    if (in && in[0]) snprintf(tmp, sizeof tmp, "%s", in);
    else if (url) {
        const char *s = strrchr(url, '/');
        snprintf(tmp, sizeof tmp, "%s", s ? s + 1 : url);
        char *q = strpbrk(tmp, "?#");
        if (q) *q = 0;
    }
    size_t l = strlen(tmp);
    if (l > 5 && !strcasecmp(tmp + l - 5, ".json")) tmp[l - 5] = 0;
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)tmp; *p && o + 1 < cap && o < 60; ++p)
        out[o++] = (isalnum(*p) || *p >= 0x80 || *p == ' ' || *p == '-' || *p == '_' || *p == '.') ? (char)*p : '_';
    out[o] = 0;
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) out[--o] = 0;
    while (out[0] == ' ' || out[0] == '.') memmove(out, out + 1, strlen(out));
    if (!out[0]) snprintf(out, cap, "catalog");
}
static void handle(int fd)
{'''
c = rep(c, '''static void handle(int fd)
{''', helpers, 1) if c.count('static void handle(int fd)\n{') == 1 else c
routes = r'''    /* ---------- v8.97: shop catalogs and Stremio for the web panel ---------- */
    if (strcmp(path, "/api/v2/shop/list") == 0) {
        extern char *pp_shop2_list_json(const char *root);
        char *j = pp_shop2_list_json(PS_PLAY_DATA);
        reply(fd, "200 OK", "application/json", j ? j : "{\"sections\":[]}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/items") == 0) {
        extern char *pp_shop2_items_json(const char *root, int sec, int from, int n, const char *q);
        char qs[16] = {0}, qf[16] = {0}, qn[16] = {0}, qq[200] = {0};
        if (query) { query_param(query, "s", qs, sizeof qs); query_param(query, "from", qf, sizeof qf); query_param(query, "n", qn, sizeof qn); query_param(query, "q", qq, sizeof qq); }
        char *j = pp_shop2_items_json(PS_PLAY_DATA, atoi(qs), atoi(qf), atoi(qn), qq);
        reply(fd, "200 OK", "application/json", j ? j : "{\"total\":0,\"items\":[]}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/add") == 0 && is_post && body) {
        extern int pp_shop2_validate(const char *body, size_t len, int *seen);
        extern void pp_wb_cmd(const char *cmd);
        char u[2048] = {0}, nm[200] = {0}, rp[8] = {0}, fname[128], full[400];
        query_param(body, "url", u, sizeof u);
        query_param(body, "name", nm, sizeof nm);
        query_param(body, "replace", rp, sizeof rp);
        if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"err\":\"The address must start with http:// or https://\"}"); goto cleanup; }
        wv2_cat_name(nm, u, fname, sizeof fname);
        snprintf(full, sizeof full, PS_PLAY_DATA "/catalogs/%s.json", fname);
        if (access(full, F_OK) == 0 && rp[0] != '1') { reply(fd, "409 Conflict", "application/json", "{\"ok\":false,\"err\":\"exists\"}"); goto cleanup; }
        size_t blen = 0;
        char *cb = wv2_http_get(u, 64u << 20, &blen);
        if (!cb) { reply(fd, "502 Bad Gateway", "application/json", "{\"ok\":false,\"err\":\"The console could not download it\"}"); goto cleanup; }
        int seen = 0;
        const int cnt = pp_shop2_validate(cb, blen, &seen);
        char msg[300];
        if (cnt <= 0) {
            free(cb);
            snprintf(msg, sizeof msg, "{\"ok\":false,\"err\":\"%s\",\"seen\":%d}", seen ? "No entry has both a title and a link" : "This is not a catalog (no list of entries found)", seen);
            reply(fd, "422 Unprocessable Entity", "application/json", msg);
            goto cleanup;
        }
        mkdir(PS_PLAY_DATA "/catalogs", 0777);
        FILE *cf = fopen(full, "wb");
        const int wrote = cf && fwrite(cb, 1, blen, cf) == blen;
        if (cf) fclose(cf);
        free(cb);
        if (!wrote) { reply(fd, "500 Error", "application/json", "{\"ok\":false,\"err\":\"Cannot write the file\"}"); goto cleanup; }
        pp_wb_cmd("shopreload");
        char fe[300];
        webui_jesc(fname, fe, sizeof fe);
        snprintf(msg, sizeof msg, "{\"ok\":true,\"count\":%d,\"file\":\"%s.json\"}", cnt, fe);
        pp_log_write("webui", "shop", "catalog added from the panel: %s (%d entries)", full, cnt);
        reply(fd, "200 OK", "application/json", msg);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/del") == 0 && is_post && body) {
        extern void pp_wb_cmd(const char *cmd);
        char fn2[200] = {0}, full[400];
        query_param(body, "file", fn2, sizeof fn2);
        const size_t fl = strlen(fn2);
        if (!fn2[0] || strchr(fn2, '/') || fl < 6 || strcasecmp(fn2 + fl - 5, ".json")) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false}"); goto cleanup; }
        snprintf(full, sizeof full, PS_PLAY_DATA "/catalogs/%s", fn2);
        const int ok = remove(full) == 0;
        if (ok) pp_wb_cmd("shopreload");
        pp_log_write("webui", "shop", "catalog removed from the panel: %s (%s)", full, ok ? "ok" : "failed");
        reply(fd, ok ? "200 OK" : "404 Not Found", "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/reload") == 0 && is_post) {
        extern void pp_wb_cmd(const char *cmd);
        pp_wb_cmd("shopreload");
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/fetch") == 0) {
        char u[2048] = {0};
        if (query) query_param(query, "u", u, sizeof u);
        if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) { reply(fd, "400 Bad Request", "application/json", "{\"err\":\"bad url\"}"); goto cleanup; }
        size_t blen = 0;
        char *fb = wv2_http_get(u, 8u << 20, &blen);
        if (!fb) { reply(fd, "502 Bad Gateway", "application/json", "{\"err\":\"unreachable\"}"); goto cleanup; }
        char hh[200];
        snprintf(hh, sizeof hh, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", blen);
        send_all(fd, hh, strlen(hh));
        send_all(fd, fb, blen);
        free(fb);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */'''
c = rep(c, '''    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */''', routes)
for inc in ('#include <ctype.h>', '#include <strings.h>'):
    if inc not in c: c = c.replace('#include <stdint.h>', '#include <stdint.h>\n' + inc, 1)
save('src/ppcore/pp_webui.c', c)
# ---------------- app: commands and the "stremio" snapshot
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            else if (f[0] == "musicscan") { scan_music(); web_music_t_ = -10.0; }''', '''            else if (f[0] == "musicscan") { scan_music(); web_music_t_ = -10.0; }
            else if (f[0] == "shopreload") { shop_mem_.clear(); load_shop_catalogs(); PPL_I("shop", "catalogs reloaded for the web panel"); } // v8.97
            else if (f[0] == "sx" && f.size() > 2) // v8.97: sx|op|url (the URL may itself contain '|')
            {
                const std::size_t p2 = c.find('|', 3);
                web_sx(f[1], p2 == std::string::npos ? std::string() : c.substr(p2 + 1));
                web_sx_t_ = -10.0;
            }''')
s = rep(s, '''        if (ppw::wanted("games") && clock_ - web_games_t_ > 5.0)''', '''        if (ppw::wanted("stremio") && clock_ - web_sx_t_ > 1.5) // v8.97: the addons, for the panel's Streaming page
        {
            web_sx_t_ = clock_;
            if (!sx_init_) sx_init();
            std::string j = "{\\"active\\":" + std::to_string(sx_active_) + ",\\"addons\\":[";
            for (std::size_t i = 0; i < sx_addons_.size(); ++i)
            {
                const SxAddon &a = sx_addons_[i];
                j += (i ? "," : "") + std::string("{\\"url\\":\\"") + web_esc(a.url) + "\\",\\"base\\":\\"" + web_esc(a.base) + "\\",\\"name\\":\\"" + web_esc(a.name) +
                     "\\",\\"state\\":" + std::to_string(a.state) + ",\\"catalog\\":" + (a.has_catalog ? "true" : "false") + ",\\"stream\\":" + (a.has_stream ? "true" : "false") +
                     ",\\"subs\\":" + (a.has_subs ? "true" : "false") + ",\\"meta\\":" + (a.has_meta ? "true" : "false") + ",\\"cats\\":[";
                for (std::size_t k = 0; k < a.cats.size(); ++k)
                    j += (k ? "," : "") + std::string("{\\"type\\":\\"") + web_esc(a.cats[k].type) + "\\",\\"id\\":\\"" + web_esc(a.cats[k].id) + "\\",\\"name\\":\\"" + web_esc(a.cats[k].name) + "\\"}";
                j += "]}";
            }
            ppw::publish_json("stremio", j + "]}");
        }
        if (ppw::wanted("games") && clock_ - web_games_t_ > 5.0)''')
s = rep(s, '''    void web_tick(app::Feedback &feedback)
    {''', '''    // v8.97: the Stremio addons edited from the web panel (the app owns addons.txt / active.txt)
    double web_sx_t_ = -10.0;
    void web_sx(const std::string &op, const std::string &url)
    {
        if (!sx_init_) sx_init();
        std::vector<std::string> urls;
        for (const SxAddon &a : sx_addons_) urls.push_back(a.url);
        std::string active = sx_active_ >= 0 && sx_active_ < static_cast<int>(sx_addons_.size()) ? sx_addons_[static_cast<std::size_t>(sx_active_)].url : std::string();
        auto it = std::find(urls.begin(), urls.end(), url);
        if (op == "add") { if ((url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) && it == urls.end()) urls.push_back(url); }
        else if (op == "del") { if (it != urls.end()) urls.erase(it); }
        else if (op == "active") { if (it != urls.end()) active = url; }
        else if (op == "up") { if (it != urls.end() && it != urls.begin()) std::iter_swap(it, it - 1); }
        else if (op == "down") { if (it != urls.end() && it + 1 != urls.end()) std::iter_swap(it, it + 1); }
        else return;
        if (FILE *f = std::fopen((sx_dir() + "/addons.txt").c_str(), "wb"))
        {
            std::fputs("# Stremio addons: one manifest URL per line\\n", f);
            for (const std::string &u : urls) std::fprintf(f, "%s\\n", u.c_str());
            std::fclose(f);
        }
        if (FILE *f = std::fopen((sx_dir() + "/active.txt").c_str(), "wb")) { std::fprintf(f, "%s\\n", active.c_str()); std::fclose(f); }
        PPL_I("stremio", "web panel: %s %s", op.c_str(), url.c_str());
        sx_init();
    }
    void web_tick(app::Feedback &feedback)
    {''')
save('src/concepts/psplay.cpp', s)
print('patch_v897_b_backend: ok')
