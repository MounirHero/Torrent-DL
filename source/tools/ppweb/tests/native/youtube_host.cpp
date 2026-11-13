// YouTube through PS Play's web engine (ppweb: QuickJS + linkedom + litehtml) on the build machine, with real network
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <curl/curl.h>
extern "C" void ppcv_set_font_dir(const char *);
extern "C" { typedef int (*ff)(const char *, char **, int *); void ppweb_set_fetch(ff); int ppweb_next_image(char *, int); void ppweb_feed_image(const char *, const unsigned char *, int); void ppweb_relayout(unsigned char *, int, int, int); }
extern "C" {
struct ppjs_host { void (*nav)(const char *, int, const char *); void (*req)(int, const char *, const char *, const char *, const char *); int (*load)(const char *, char **, int *);
  int (*cookie_get)(const char *, char *, int); void (*cookie_set)(const char *, const char *); int (*store_get)(const char *, char **); void (*store_set)(const char *, const char *);
  void (*url_changed)(const char *); void (*media)(const char *); void (*log)(const char *); };
int ppjs_init(const char *, const ppjs_host *); void ppjs_load(const char *, const char *); char *ppjs_snapshot(void); void ppjs_tick(void); void ppjs_shutdown(void);
int ppjs_next_timer_ms(void); void ppjs_deliver(int, int, const char *, int, const char *, const char *); void ppjs_title(char *, int); void ppjs_eval(const char *);
void ppweb_container_init(const char *); void ppweb_render(const char *, const char *, unsigned char *, int, int, const char *); int ppweb_doc_height(void);
}
static const char *UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/1";
struct Resp { std::string body, headers, final_url; long status = 0; };
static size_t wr(char *p, size_t s, size_t n, void *u) { static_cast<std::string *>(u)->append(p, s * n); return s * n; }
static bool http(const std::string &method, const std::string &url, const std::string &body, const std::string &hdrs, Resp &r) {
    CURL *c = curl_easy_init(); if (!c) return false;
    curl_slist *hl = nullptr;
    size_t i = 0; while (i < hdrs.size()) { size_t e = hdrs.find('\n', i); if (e == std::string::npos) e = hdrs.size(); std::string l = hdrs.substr(i, e - i); if (!l.empty() && l.back() == '\r') l.pop_back(); if (!l.empty()) hl = curl_slist_append(hl, l.c_str()); i = e + 1; }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str()); curl_easy_setopt(c, CURLOPT_USERAGENT, UA); curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, ""); curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L); curl_easy_setopt(c, CURLOPT_COOKIEFILE, "/tmp/yt/cookies.txt"); curl_easy_setopt(c, CURLOPT_COOKIEJAR, "/tmp/yt/cookies.txt");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, wr); curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body); curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, wr); curl_easy_setopt(c, CURLOPT_HEADERDATA, &r.headers);
    if (method == "POST") { curl_easy_setopt(c, CURLOPT_POST, 1L); curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str()); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size()); }
    else if (method != "GET") curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    const bool ok = curl_easy_perform(c) == CURLE_OK;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status); char *fu = nullptr; curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &fu); if (fu) r.final_url = fu;
    curl_slist_free_all(hl); curl_easy_cleanup(c);
    return ok;
}
static int fetch_get(const char *url, char **b, int *n) { Resp r; if (!http("GET", url, "", "", r) || r.status >= 400) return 0; *b = (char *)malloc(r.body.size() + 1); memcpy(*b, r.body.data(), r.body.size()); (*b)[r.body.size()] = 0; *n = (int)r.body.size(); return 1; }
struct Req { int id; std::string m, u, b, h; };
static std::vector<Req> reqs; static int nlog = 0, nreq = 0, nscripts = 0;
static void h_nav(const char *u, int, const char *) { printf("NAV %s\n", u); }
static void h_req(int id, const char *m, const char *u, const char *b, const char *h) { reqs.push_back({id, m ? m : "GET", u ? u : "", b ? b : "", h ? h : ""}); }
// debug (harness only): PP_INJECT=file of "needle\treplacement" lines, applied to every script the page loads
static std::vector<std::pair<std::string, std::string>> g_inject;
static int h_load(const char *u, char **b, int *n) {
    ++nscripts; if (!fetch_get(u, b, n)) return 0;
    if (g_inject.empty()) return 1;
    std::string t(*b, (size_t)*n); int hits = 0;
    for (auto &kv : g_inject) { size_t p = 0; while ((p = t.find(kv.first, p)) != std::string::npos) { t.replace(p, kv.first.size(), kv.second); p += kv.second.size(); ++hits; } }
    if (hits) { free(*b); *b = (char *)malloc(t.size() + 1); memcpy(*b, t.data(), t.size()); (*b)[t.size()] = 0; *n = (int)t.size(); printf("  [inject] %d in %s\n", hits, u); }
    return 1;
}
static int h_ck(const char *, char *o, int) { o[0] = 0; return 0; } static void h_cks(const char *, const char *) {}
static int h_sg(const char *, char **j) { *j = strdup("{}"); return 1; } static void h_ss(const char *, const char *) {}
static void h_url(const char *) {} static void h_media(const char *m) { printf("  [media] %.160s\n", m); }
static void h_log(const char *l) { if (nlog++ < 80) printf("  [js] %.6000s\n", l); }
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
extern "C" void ppmedia_close_all(void);
int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string url = argc > 1 ? argv[1] : "https://www.youtube.com/watch?v=jNQXAC9IVRw";
    const int W = 1280, H = argc > 2 ? atoi(argv[2]) : 2400; const double secs = argc > 3 ? atof(argv[3]) : 20;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (const char *inj = getenv("PP_INJECT")) { FILE *f = fopen(inj, "rb"); char line[4096]; while (f && fgets(line, sizeof line, f)) { std::string l(line); while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back(); size_t tab = l.find('\t'); if (tab != std::string::npos) g_inject.push_back({l.substr(0, tab), l.substr(tab + 1)}); } if (f) fclose(f); }
    ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppweb_set_fetch(fetch_get); ppcv_set_font_dir("/home/claude/src46/assets/browser_fonts");
    ppjs_host h{h_nav, h_req, h_load, h_ck, h_cks, h_sg, h_ss, h_url, h_media, h_log};
    ppjs_init("/home/claude/src46/assets/ppweb/runtime.js", &h);
    if (getenv("PP_NETDEBUG")) ppjs_eval("globalThis.__ppNetDebug = true;");
    Resp page; double t0 = ms();
    if (!http("GET", url, "", "", page)) { printf("page fetch failed\n"); return 1; }
    printf("page: HTTP %ld, %zu bytes, %s\n", page.status, page.body.size(), page.final_url.c_str());
    ppjs_load(page.body.c_str(), page.final_url.c_str());
    printf("load + inline / external scripts: %.0f ms (%d script files)\n", ms() - t0, nscripts);
    const double end = ms() + secs * 1000;
    while (ms() < end) {
        ppjs_tick();
        std::vector<Req> todo; todo.swap(reqs);
        for (auto &q : todo) {
            Resp r; std::string u = q.u; ++nreq;
            const bool ok = http(q.m, u, q.b, q.h, r);
            if (nreq <= 400) printf("  [net] %s %.110s -> %ld (%zu bytes)\n", q.m.c_str(), u.c_str(), ok ? r.status : 0, r.body.size());
            if (getenv("PP_REQDUMP") && u.find(getenv("PP_REQDUMP")) != std::string::npos) printf("  [dump] headers:\n%s\n  [dump] body (%zu): %.600s\n  [dump] answer: %s\n", q.h.c_str(), q.b.size(), q.b.c_str(), r.body.c_str());
            ppjs_deliver(q.id, ok ? (int)r.status : 0, r.body.data(), (int)r.body.size(), r.headers.c_str(), r.final_url.empty() ? u.c_str() : r.final_url.c_str());
        }
        if (todo.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    if (getenv("PP_DIAG")) { FILE *df2 = fopen(getenv("PP_DIAG"), "rb"); if (df2) { std::string code; char bb[4096]; size_t nn; while ((nn = fread(bb, 1, sizeof bb, df2)) > 0) code.append(bb, nn); fclose(df2); printf("---- diagnostics\n"); ppjs_eval(code.c_str()); for (int k = 0; k < 20; ++k) ppjs_tick(); } }
    char title[512]; ppjs_title(title, sizeof title);
    double ts = ms(); char *s = ppjs_snapshot();
    printf("after %.0f s of scripts: %d requests, title \"%s\", DOM snapshot %zu chars (%.0f ms)\n", secs, nreq, title, s ? strlen(s) : 0, ms() - ts);
    FILE *df = fopen("/tmp/yt/dom.html", "wb"); if (df && s) { fwrite(s, 1, strlen(s), df); fclose(df); }
    static std::vector<unsigned char> buf((size_t)W * H * 4);
    auto clear = [&]() { for (int i = 0; i < W * H; i++) { buf[i * 4] = 0xff; buf[i * 4 + 1] = 0xff; buf[i * 4 + 2] = 0xff; buf[i * 4 + 3] = 255; } };
    clear(); double tr = ms(); ppweb_render(s ? s : "", page.final_url.c_str(), buf.data(), W, H, 0); printf("layout + paint %.0f ms, page height %d px\n", ms() - tr, ppweb_doc_height());
    int k = 0; char iu[4096];
    while (k < 120 && ppweb_next_image(iu, sizeof iu)) { char *ib = nullptr; int il = 0; if (fetch_get(iu, &ib, &il)) { ppweb_feed_image(iu, (unsigned char *)ib, il); free(ib); } k++; }
    clear(); ppweb_relayout(buf.data(), W, H, 0); printf("images fetched: %d\n", k);
    FILE *o = fopen("/tmp/yt/yt.ppm", "wb"); fprintf(o, "P6\n%d %d\n255\n", W, H); for (int i = 0; i < W * H; i++) fwrite(&buf[(size_t)i * 4], 1, 3, o); fclose(o);
    free(s); ppmedia_close_all(); ppjs_shutdown();
    return 0;
}
