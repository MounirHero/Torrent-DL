// PS Play v9.57: YouTube "JS challenges" (signature + n parameter) solved like yt-dlp: the player JavaScript (base.js)
// is run through yt-dlp's EJS solver (github.com/yt-dlp/ejs, Unlicense: core = assets/yt/yt.solver.core.js, lib =
// yt.solver.lib.min.js downloaded once from the ejs 0.8.0 release) inside QuickJS-ng (already linked for NetSurf).
// The player is preprocessed once per player id and cached in /data/ps_play/cache/yt.
#pragma once
#include "psplay/quickjs_ng.h"
#include <map>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{
namespace ms
{
inline long yt_get_url(const std::string &url, std::string &body, const char *ua = nullptr)
{
    CURL *c = curl_easy_init();
    if (!c) return -1;
    body.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua ? ua : "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, yt_wr);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    long st = -1;
    if (curl_easy_perform(c) == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
    curl_easy_cleanup(c);
    return st;
}
inline std::string yt_file(const std::string &path)
{
    std::string out;
    if (FILE *f = std::fopen(path.c_str(), "rb")) { char b[65536]; size_t n; while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n); std::fclose(f); }
    return out;
}
inline void yt_save(const std::string &path, const std::string &data)
{
    if (FILE *f = std::fopen((path + ".part").c_str(), "wb")) { std::fwrite(data.data(), 1, data.size(), f); std::fclose(f); std::rename((path + ".part").c_str(), path.c_str()); }
}
inline const char *yt_cache_dir()
{
    ::mkdir("/data/ps_play/cache", 0777);
    ::mkdir("/data/ps_play/cache/yt", 0777);
    return "/data/ps_play/cache/yt";
}
/* current player id + its code (cached per id), signature timestamp */
inline bool yt_player_js(std::string &pid, std::string &code, int &sts, std::string &err)
{
    static std::string s_pid, s_code;
    static int s_sts = 0;
    static long s_when = 0;
    const long now = static_cast<long>(std::time(nullptr));
    if (!s_code.empty() && now - s_when < 3600) { pid = s_pid; code = s_code; sts = s_sts; return true; }
    std::string body;
    if (yt_get_url("https://www.youtube.com/iframe_api", body) != 200) { err = "iframe_api"; return false; }
    std::size_t p = body.find("player\\/");
    std::size_t skip = 8;
    if (p == std::string::npos) { p = body.find("player/"); skip = 7; }
    if (p == std::string::npos) { err = "player id not found"; return false; }
    std::string id;
    for (std::size_t i = p + skip; i < body.size() && std::isxdigit(static_cast<unsigned char>(body[i])) && id.size() < 16; ++i) id += body[i];
    if (id.size() < 8) { err = "bad player id"; return false; }
    const std::string path = std::string(yt_cache_dir()) + "/player_" + id + ".js";
    std::string js = yt_file(path);
    if (js.size() < 100000)
    {
        if (yt_get_url("https://www.youtube.com/s/player/" + id + "/player_ias.vflset/en_US/base.js", js) != 200 || js.size() < 100000)
        { err = "base.js download"; return false; }
        yt_save(path, js);
    }
    int st = 0;
    for (const char *k : { "signatureTimestamp:", "sts:" })
    {
        std::size_t q = js.find(k);
        while (q != std::string::npos && !st)
        {
            std::size_t a = q + std::strlen(k);
            while (a < js.size() && js[a] == ' ') ++a;
            int v = 0, d = 0;
            while (a < js.size() && std::isdigit(static_cast<unsigned char>(js[a])) && d < 6) { v = v * 10 + (js[a] - '0'); ++a; ++d; }
            if (d == 5) st = v;
            q = js.find(k, q + 1);
        }
        if (st) break;
    }
    s_pid = pid = id; s_code = code = js; s_sts = sts = st; s_when = now;
    PPL_I("services", "youtube player %s: %zu bytes, sts %d", id.c_str(), js.size(), st);
    return true;
}
struct YtSolveJob
{
    std::string script, result, err;
};
inline void *yt_solve_thread(void *p)
{
    YtSolveJob *j = static_cast<YtSolveJob *>(p);
    JSRuntime *rt = JS_NewRuntime();
    if (!rt) { j->err = "JS_NewRuntime"; return nullptr; }
    JS_SetMaxStackSize(rt, 14u << 20);
    JS_SetMemoryLimit(rt, 320u << 20); // v9.63: the app heap is ~200 MB; the log showed allocation failures
    JSContext *ctx = JS_NewContext(rt);
    if (!ctx) { JS_FreeRuntime(rt); j->err = "JS_NewContext"; return nullptr; }
    JSValue v = JS_Eval(ctx, j->script.c_str(), j->script.size(), "<yt-ejs>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        const char *s = JS_ToCString(ctx, e);
        j->err = s ? s : "exception";
        if (s) JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, e);
    }
    else
    {
        const char *s = JS_ToCString(ctx, v);
        if (s) { j->result = s; JS_FreeCString(ctx, s); }
    }
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return nullptr;
}
/* solves "n" and "sig" challenges for player pid; results challenge -> answer */
inline bool yt_solve(const std::string &pid, const std::string &code, const std::vector<std::string> &ns,
                     const std::vector<std::string> &sigs, std::map<std::string, std::string> &nout,
                     std::map<std::string, std::string> &sout, std::string &err)
{
    const std::string dir = yt_cache_dir();
    std::string lib = yt_file(dir + "/yt.solver.lib.min.js");
    if (lib.size() < 1000)
    {
        if (yt_get_url("https://github.com/yt-dlp/ejs/releases/download/0.8.0/yt.solver.lib.min.js", lib) != 200 || lib.size() < 1000)
        { err = "yt.solver.lib.min.js download"; return false; }
        yt_save(dir + "/yt.solver.lib.min.js", lib);
    }
    const std::string core = yt_file("/app0/assets/yt/yt.solver.core.js");
    if (core.empty()) { err = "yt.solver.core.js missing"; return false; }
    const std::string pre_path = dir + "/player_" + pid + ".pre.js";
    const std::string pre = yt_file(pre_path);
    auto list = [](const std::vector<std::string> &v) {
        std::string o = "[";
        for (std::size_t i = 0; i < v.size(); ++i) o += (i ? ",\"" : "\"") + yt_esc(v[i]) + "\"";
        return o + "]";
    };
    std::string req = "[";
    bool first = true;
    if (!ns.empty()) { req += "{\"type\":\"n\",\"challenges\":" + list(ns) + "}"; first = false; }
    if (!sigs.empty()) req += std::string(first ? "" : ",") + "{\"type\":\"sig\",\"challenges\":" + list(sigs) + "}";
    req += "]";
    const std::string data = pre.size() > 1000
        ? "{\"type\":\"preprocessed\",\"preprocessed_player\":\"" + yt_esc(pre) + "\",\"requests\":" + req + "}"
        : "{\"type\":\"player\",\"player\":\"" + yt_esc(code) + "\",\"requests\":" + req + ",\"output_preprocessed\":true}";
    YtSolveJob job;
    job.script = lib + "\n;Object.assign(globalThis, lib);\n" + core + "\n;JSON.stringify(jsc(" + data + "));\n";
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 16u << 20);
    pthread_t th;
    if (pthread_create(&th, &at, yt_solve_thread, &job) != 0) { pthread_attr_destroy(&at); err = "solver thread"; return false; }
    pthread_attr_destroy(&at);
    pthread_join(th, nullptr);
    if (!job.err.empty()) { err = "solver: " + job.err.substr(0, 200); return false; }
    cJSON *j = cJSON_Parse(job.result.c_str());
    if (!j) { err = "solver: bad output"; return false; }
    const std::string pp = js(j, "preprocessed_player");
    if (!pp.empty()) yt_save(pre_path, pp);
    const cJSON *rs = cJSON_GetObjectItemCaseSensitive(j, "responses"), *r;
    int idx = 0;
    cJSON_ArrayForEach(r, rs)
    {
        const bool is_n = !ns.empty() && idx == 0;
        if (js(r, "type") == "result")
        {
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(r, "data"), *kv;
            cJSON_ArrayForEach(kv, d)
                if (cJSON_IsString(kv)) (is_n ? nout : sout)[kv->string] = kv->valuestring;
        }
        else
            PPL_W("services", "youtube solver %s: %s", is_n ? "n" : "sig", js(r, "error").substr(0, 160).c_str());
        ++idx;
    }
    cJSON_Delete(j);
    return true;
}
inline std::string yt_qget(const std::string &q, const std::string &key)
{
    std::size_t p = 0;
    while (p < q.size())
    {
        std::size_t e = q.find('&', p);
        if (e == std::string::npos) e = q.size();
        const std::size_t eq = q.find('=', p);
        if (eq != std::string::npos && eq < e && q.compare(p, eq - p, key) == 0)
        {
            std::string v = q.substr(eq + 1, e - eq - 1), o;
            for (std::size_t i = 0; i < v.size(); ++i)
            {
                if (v[i] == '%' && i + 2 < v.size()) { o += static_cast<char>(std::strtol(v.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
                else if (v[i] == '+') o += ' ';
                else o += v[i];
            }
            return o;
        }
        p = e + 1;
    }
    return "";
}
/* every format of a player answer gets a playable "url": signatureCipher and the n parameter solved */
inline void yt_resolve_formats(cJSON *sd, std::string &why)
{
    std::vector<std::pair<cJSON *, std::string>> fl;
    for (const char *arr : { "formats", "adaptiveFormats" })
    {
        cJSON *a = cJSON_GetObjectItemCaseSensitive(sd, arr), *f;
        cJSON_ArrayForEach(f, a) fl.push_back({ f, "" });
    }
    std::vector<std::string> ns, sigs;
    struct P { std::string base, s, sp, n; };
    std::vector<P> ps(fl.size());
    for (std::size_t i = 0; i < fl.size(); ++i)
    {
        P &p = ps[i];
        const std::string url = js(fl[i].first, "url"), sc = js(fl[i].first, "signatureCipher").empty() ? js(fl[i].first, "cipher") : js(fl[i].first, "signatureCipher");
        if (!sc.empty()) { p.base = yt_qget(sc, "url"); p.s = yt_qget(sc, "s"); p.sp = yt_qget(sc, "sp"); if (p.sp.empty()) p.sp = "sig"; }
        else p.base = url;
        const std::size_t q = p.base.find('?');
        if (q != std::string::npos) p.n = yt_qget(p.base.substr(q + 1), "n");
        if (!p.s.empty()) sigs.push_back(p.s);
        if (!p.n.empty()) ns.push_back(p.n);
    }
    if (ns.empty() && sigs.empty()) return;
    std::sort(ns.begin(), ns.end()); ns.erase(std::unique(ns.begin(), ns.end()), ns.end());
    std::sort(sigs.begin(), sigs.end()); sigs.erase(std::unique(sigs.begin(), sigs.end()), sigs.end());
    std::string pid, code, err;
    int sts = 0;
    std::map<std::string, std::string> nout, sout;
    if (!yt_player_js(pid, code, sts, err) || !yt_solve(pid, code, ns, sigs, nout, sout, err)) { why = err; PPL_W("services", "youtube challenges: %s", err.c_str()); return; }
    PPL_I("services", "youtube challenges: n %zu/%zu sig %zu/%zu solved", nout.size(), ns.size(), sout.size(), sigs.size());
    for (std::size_t i = 0; i < fl.size(); ++i)
    {
        P &p = ps[i];
        if (p.base.empty()) continue;
        std::string u = p.base;
        if (!p.n.empty() && nout.count(p.n))
        {
            const std::size_t at = u.find("n=" + urlenc(p.n));
            const std::size_t at2 = at == std::string::npos ? u.find("n=" + p.n) : at;
            if (at2 != std::string::npos)
            {
                const std::size_t e = u.find('&', at2);
                u = u.substr(0, at2) + "n=" + urlenc(nout[p.n]) + (e == std::string::npos ? "" : u.substr(e));
            }
        }
        if (!p.s.empty())
        {
            if (!sout.count(p.s)) continue;
            u += "&" + p.sp + "=" + urlenc(sout[p.s]);
        }
        cJSON_DeleteItemFromObjectCaseSensitive(fl[i].first, "url");
        cJSON_AddStringToObject(fl[i].first, "url", u.c_str());
    }
}
} // namespace ms
} // namespace psplay
