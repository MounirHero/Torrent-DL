// ppweb_js.cpp - the JavaScript side of ppweb v2 (b51): one QuickJS runtime that holds the page's DOM (linkedom, a
// complete standard DOM written in JS) and runs its scripts; tools/ppweb/js/runtime.js is the browser around it.
// This file gives that runtime its natives (globalThis.__N), timers, ES modules (fetched + compiled on demand), a
// watchdog against runaway scripts, and the C API the bridge drives from the engine thread (ONLY that thread).
#include "psplay/quickjs_ng.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <algorithm>
#include <map>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

extern "C" {
// what the bridge provides (ppweb_bridge.c)
struct ppjs_host {
    void (*nav)(const char *url, int how, const char *body);                  // 0 go, 1 replace, 2 reload, 3 POST, 4 download
    void (*req)(int id, const char *method, const char *url, const char *body, const char *headers);   // async: answer with ppjs_deliver
    int (*load)(const char *url, char **body, int *len);                       // sync (a script / module), malloc'd body
    int (*cookie_get)(const char *url, char *out, int cap);
    void (*cookie_set)(const char *url, const char *cookie);
    int (*store_get)(const char *origin, char **json);
    void (*store_set)(const char *origin, const char *json);
    void (*url_changed)(const char *url);
    void (*media)(const char *url);
    void (*log)(const char *line);
    void (*scroll_to)(int y);   // b51: window.scrollTo / scrollIntoView
    void (*ws_open)(int id, const char *url, const char *protocols, const char *origin);   // b51: WebSocket
    void (*ws_send)(int id, const char *data, int len, int binary);
    void (*ws_close)(int id, int code);
    void (*req_bin)(int id, const char *method, const char *url, const char *body, int len, const char *headers);   // b51: uploads
    void (*nav_bin)(const char *url, const char *body, int len, const char *ctype);                                 // b51: a form with files
    void (*clip_set)(const char *text);                     // b51: the clipboard (shared with PS Play)
    int (*clip_get)(char *out, int cap);
    void (*pw_save)(const char *origin, const char *user, const char *pass);   // b51: saved logins
    int (*pw_get)(const char *origin, char *user, int ucap, char *pass, int pcap);
};
}

extern "C" {   // b51: <canvas> (ppweb_canvas.cpp)
double ppcv_op(int id, const char *op, const double *a, int na, const char *s1, const char *s2);
int ppcv_publish(void);
unsigned char *ppcv_get_pixels(int id, int x0, int y0, int w, int h);
void ppcv_put_pixels(int id, int x0, int y0, int w, int h, const unsigned char *rgba);
}
extern "C" JSValue ppweb_wasm_native(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv);   // b51: ppweb_wasm.cpp
extern "C" JSValue ppweb_webgl_native(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv);  // b51: ppweb_webgl.cpp
extern "C" int ppgl_publish(void);
extern "C" {   // b51: ppweb_media.cpp (<video> / <audio> in the page)
int ppmedia_open(const char *url); int ppmedia_add_source(int id); void ppmedia_append(int id, int src, const unsigned char *data, int len);
void ppmedia_end_source(int id, int src); void ppmedia_play(int id); void ppmedia_pause(int id); void ppmedia_seek(int id, double t);
void ppmedia_volume(int id, double v, int muted); int ppmedia_state(int id, double *t, double *dur, int *w, int *h, double *buf_end, char *err, int ecap);
int ppmedia_ranges(int id, int src, double *out, int max_pairs); void ppmedia_remove(int id, int src, double start, double end); void ppmedia_rate(int id, double r);
void ppmedia_close(int id);
}
extern "C" int ppweb_decode_image(const unsigned char *data, int len, unsigned char **rgba, int *w, int *h);   // ppweb_image.c
// b51: ppweb_pk.cpp (outside the anonymous namespace)
namespace pk {
bool generate(const std::string &kind, int bits, const std::string &curve, std::string &spki, std::string &pkcs8);
bool sign(const std::string &alg, const std::string &hash, const std::string &pkcs8, const std::string &data, int salt, std::string &sig);
int verify(const std::string &alg, const std::string &hash, const std::string &spki, const std::string &sig, const std::string &data, int salt);
bool oaep(bool enc, const std::string &hash, const std::string &der, const std::string &data, const std::string &label, std::string &out);
bool ecdh(const std::string &pkcs8, const std::string &spki, std::string &out);
bool to_jwk(const std::string &der, bool priv, std::string &json);
bool from_jwk(const std::string &j, bool &priv, std::string &der);
bool ec_raw_from_spki(const std::string &spki, std::string &raw);
bool spki_from_ec_raw(const std::string &curve, const std::string &raw, std::string &spki);
std::string describe(const std::string &der, bool priv, int &bits);
bool public_of(const std::string &pkcs8, std::string &spki);
}
namespace {
JSRuntime *g_rt = nullptr;
JSContext *g_ctx = nullptr;
ppjs_host g_h{};
bool g_dirty = true;
std::string g_url;
// b51: more than one context - the page and its iframes (each its own DOM, scripts, timers) in the same runtime
struct Ctx { bool frame = false, dirty = true; std::string url; int fid = 0; };
struct FrameNav { int fid; std::string url, post; };
std::vector<FrameNav> g_frame_navs;   // b51: navigations frames asked for (the bridge loads them into the frame)
Ctx g_main_ctx;
Ctx *cx(JSContext *c) { Ctx *x = c ? static_cast<Ctx *>(JS_GetContextOpaque(c)) : nullptr; return x ? x : &g_main_ctx; }
const std::string &url_of(JSContext *c) { Ctx *x = cx(c); return x->frame ? x->url : g_url; }
// requests and sockets: a global id the native side uses, routed back to the context and the page's own id
std::map<int, std::pair<JSContext *, int>> g_route;
std::map<std::pair<JSContext *, int>, int> g_route_back;
int g_nid = 0;
int route_new(JSContext *c, int jsid) { const int n = ++g_nid; g_route[n] = {c, jsid}; g_route_back[{c, jsid}] = n; return n; }
int route_back(JSContext *c, int jsid) { auto it = g_route_back.find({c, jsid}); return it == g_route_back.end() ? 0 : it->second; }
double g_t0 = 0;
double g_deadline = 0;        // the watchdog: a script that runs past this is stopped
struct Timer { int id; JSValue fn; double due, every; std::vector<JSValue> args; JSContext *ctx = nullptr; };
std::vector<Timer> g_timers;
int g_timer_seq = 1;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string str(JSContext *c, JSValueConst v) { const char *s = JS_ToCString(c, v); std::string r = s ? s : ""; if (s) JS_FreeCString(c, s); return r; }
std::string arg(JSContext *c, int argc, JSValueConst *argv, int i) { return i < argc ? str(c, argv[i]) : std::string(); }
void logf(const char *fmt, const std::string &a) { if (!g_h.log) return; char b[1200]; std::snprintf(b, sizeof b, fmt, a.c_str()); g_h.log(b); }
void log_exc(const char *where) {
    JSValue e = JS_GetException(g_ctx);
    std::string m = str(g_ctx, e);
    if (JS_IsObject(e)) { JSValue st = JS_GetPropertyStr(g_ctx, e, "stack"); if (!JS_IsUndefined(st)) m += " | " + str(g_ctx, st).substr(0, 4000); JS_FreeValue(g_ctx, st); }
    JS_FreeValue(g_ctx, e);
    if (g_h.log) { std::string l = std::string("JS ") + where + ": " + m; g_h.log(l.substr(0, 6000).c_str()); }
}
void run_jobs() { JSContext *c = nullptr; for (int i = 0; i < 4096; i++) { const int r = JS_ExecutePendingJob(g_rt, &c); if (r <= 0) { if (r < 0) log_exc("job"); break; } } }
#ifdef PPWEB_HOST_TEST   // a newer quickjs-ng on the test host passes the context
int interrupt(JSContext *, void *) { return g_deadline > 0 && now_ms() > g_deadline ? 1 : 0; }
#else
int interrupt(JSRuntime *, void *) { return g_deadline > 0 && now_ms() > g_deadline ? 1 : 0; }   // 1 = stop the script
#endif
void arm(double ms) { g_deadline = now_ms() + ms; }

// ---- b51: compiled scripts kept (memory + /data/ps_play/browser/jscache): a site's big bundles are parsed and
// compiled once - the next visit, even after PS Play restarts, loads the bytecode. Classic scripts of 16 KB and more.
#define JSC_DIR "/data/ps_play/browser/jscache"
std::map<unsigned long long, std::vector<uint8_t>> g_bc;
std::size_t g_bc_bytes = 0;
int g_bc_writes = 0;
unsigned long long fnv(const std::string &s) { unsigned long long h = 1469598103934665603ULL; for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } return h ^ (unsigned long long)s.size(); }
void jsc_trim() {   // the folder under 64 MB, oldest first
    DIR *d = opendir(JSC_DIR);
    if (!d) return;
    struct E { std::string p; long long t, sz; };
    std::vector<E> v; long long total = 0;
    while (dirent *e = readdir(d)) { if (e->d_name[0] == '.') continue; std::string p = std::string(JSC_DIR) + "/" + e->d_name; struct stat st {}; if (stat(p.c_str(), &st) == 0) { v.push_back({p, (long long)st.st_mtime, (long long)st.st_size}); total += st.st_size; } }
    closedir(d);
    if (total <= (64LL << 20)) return;
    std::sort(v.begin(), v.end(), [](const E &a, const E &b) { return a.t < b.t; });
    for (auto &e : v) { if (total <= (48LL << 20)) break; if (unlink(e.p.c_str()) == 0) total -= e.sz; }
}
JSValue eval_cached(JSContext *c, const std::string &code, const std::string &url) {
    if (code.size() < 16384) return JS_Eval(c, code.data(), code.size(), url.empty() ? "<script>" : url.c_str(), JS_EVAL_TYPE_GLOBAL);
    const unsigned long long k = fnv(code);
    char path[160]; std::snprintf(path, sizeof path, JSC_DIR "/%016llx.qbc", k);
    auto it = g_bc.find(k);
    if (it == g_bc.end()) {   // from the disk
        if (FILE *f = std::fopen(path, "rb")) {
            std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
            if (n > 0 && n < (32L << 20)) { std::vector<uint8_t> b((std::size_t)n); if (std::fread(b.data(), 1, b.size(), f) == b.size()) it = g_bc.emplace(k, std::move(b)).first; }
            std::fclose(f);
        }
    }
    if (it != g_bc.end()) {
        JSValue fn = JS_ReadObject(c, it->second.data(), it->second.size(), JS_READ_OBJ_BYTECODE);
        if (!JS_IsException(fn)) return JS_EvalFunction(c, fn);
        JS_FreeValue(c, JS_GetException(c));
        g_bc.erase(it); unlink(path);   // stale (another QuickJS build): compile again
    }
    JSValue fn = JS_Eval(c, code.data(), code.size(), url.empty() ? "<script>" : url.c_str(), JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(fn)) return fn;
    size_t sz = 0;
    uint8_t *buf = JS_WriteObject(c, &sz, fn, JS_WRITE_OBJ_BYTECODE);
    if (buf && sz > 0 && sz < (24u << 20)) {
        while (g_bc_bytes + sz > (96u << 20) && !g_bc.empty()) { g_bc_bytes -= g_bc.begin()->second.size(); g_bc.erase(g_bc.begin()); }
        std::vector<uint8_t> b(buf, buf + sz);
        mkdir("/data/ps_play/browser", 0777); mkdir(JSC_DIR, 0777);
        char tmp[176]; std::snprintf(tmp, sizeof tmp, "%s.part", path);
        if (FILE *f = std::fopen(tmp, "wb")) { const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size(); if (std::fclose(f) == 0 && ok) rename(tmp, path); else unlink(tmp); }
        if (++g_bc_writes % 20 == 0) jsc_trim();
        g_bc_bytes += b.size();
        g_bc.emplace(k, std::move(b));
    }
    if (buf) js_free(c, buf);
    return JS_EvalFunction(c, fn);
}

// ---- natives (__N)
JSValue n_nav(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int how = 0; if (argc > 1) JS_ToInt32(c, &how, argv[1]);
    if (cx(c)->frame) {   // b51: a frame navigates itself (a link in it, a form, location); a new tab is the page's
        if (how == 6) { if (g_h.nav) g_h.nav(arg(c, argc, argv, 0).c_str(), 6, ""); return JS_UNDEFINED; }
        g_frame_navs.push_back({cx(c)->fid, arg(c, argc, argv, 0), how == 3 ? arg(c, argc, argv, 2) : std::string()});
        return JS_UNDEFINED;
    }
    if (g_h.nav) g_h.nav(arg(c, argc, argv, 0).c_str(), how, arg(c, argc, argv, 2).c_str()); return JS_UNDEFINED; }
// a "binary string" (one char per byte) back to bytes
std::string latin1(JSContext *c, JSValueConst v) {
    size_t n = 0; const char *d = JS_ToCStringLen(c, &n, v); std::string b;
    if (!d) return b;
    b.reserve(n);
    const unsigned char *p = (const unsigned char *)d, *e = p + n;
    while (p < e) { unsigned cp = *p++; if (cp >= 0xC0 && p < e) cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F); b += (char)cp; }
    JS_FreeCString(c, d);
    return b;
}
JSValue n_req(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int jsid = 0; if (argc > 0) JS_ToInt32(c, &jsid, argv[0]);
    const int id = route_new(c, jsid);   // b51: routed back to this context
    if (argc > 5 && JS_ToBool(c, argv[5]) && g_h.req_bin) {   // b51: a binary body (multipart with files)
        const std::string b = latin1(c, argv[3]);
        g_h.req_bin(id, arg(c, argc, argv, 1).c_str(), arg(c, argc, argv, 2).c_str(), b.data(), (int)b.size(), arg(c, argc, argv, 4).c_str());
        return JS_UNDEFINED;
    }
    if (g_h.req) g_h.req(id, arg(c, argc, argv, 1).c_str(), arg(c, argc, argv, 2).c_str(), arg(c, argc, argv, 3).c_str(), arg(c, argc, argv, 4).c_str());
    return JS_UNDEFINED;
}
JSValue n_load(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    char *b = nullptr; int n = 0;
    if (!g_h.load || !g_h.load(arg(c, argc, argv, 0).c_str(), &b, &n) || !b) { std::free(b); return JS_NULL; }
    JSValue r = JS_NewStringLen(c, b, (size_t)n); std::free(b); return r;
}
JSValue n_eval_script(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string code = arg(c, argc, argv, 0), url = arg(c, argc, argv, 1);
    arm(std::min(30000.0, 4000.0 + (double)code.size() / 1e6 * 6000.0));   // b52: big apps (YouTube: MBs of script) get time in proportion
    JSValue r = eval_cached(c, code, url);   // b51: bytecode cache for the big ones
    g_deadline = 0;
    const bool ok = !JS_IsException(r);
    if (!ok) log_exc(url.c_str());
    JS_FreeValue(c, r);
    return JS_NewBool(c, ok);
}
JSValue n_eval_module(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string code = arg(c, argc, argv, 0), url = arg(c, argc, argv, 1);
    arm(std::min(30000.0, 6000.0 + (double)code.size() / 1e6 * 6000.0));
    JSValue r = JS_Eval(c, code.data(), code.size(), url.empty() ? "<module>" : url.c_str(), JS_EVAL_TYPE_MODULE);
    g_deadline = 0;
    const bool ok = !JS_IsException(r);
    if (!ok) log_exc(url.c_str());
    JS_FreeValue(c, r);   // a promise (top-level await): settled by the jobs
    return JS_NewBool(c, ok);
}
JSValue n_cookie_get(JSContext *c, JSValueConst, int, JSValueConst *) { char b[8192] = ""; if (g_h.cookie_get) g_h.cookie_get(url_of(c).c_str(), b, sizeof b); return JS_NewString(c, b); }
JSValue n_cookie_set(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (g_h.cookie_set) g_h.cookie_set(url_of(c).c_str(), arg(c, argc, argv, 0).c_str()); return JS_UNDEFINED; }
JSValue n_store_get(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { char *j = nullptr; if (!g_h.store_get || !g_h.store_get(arg(c, argc, argv, 0).c_str(), &j) || !j) { std::free(j); return JS_NewString(c, "{}"); } JSValue r = JS_NewString(c, j); std::free(j); return r; }
JSValue n_store_set(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (g_h.store_set) g_h.store_set(arg(c, argc, argv, 0).c_str(), arg(c, argc, argv, 1).c_str()); return JS_UNDEFINED; }
JSValue n_url_changed(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (cx(c)->frame) { cx(c)->url = arg(c, argc, argv, 0); return JS_UNDEFINED; } g_url = arg(c, argc, argv, 0); if (g_h.url_changed) g_h.url_changed(g_url.c_str()); return JS_UNDEFINED; }
JSValue n_media(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { const std::string u = arg(c, argc, argv, 0); if (!u.empty() && g_h.media) g_h.media(u.c_str()); return JS_UNDEFINED; }
JSValue n_log(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (g_h.log) { std::string l = "console: " + arg(c, argc, argv, 0); g_h.log(l.substr(0, 6000).c_str()); } return JS_UNDEFINED; }
JSValue n_dirty(JSContext *c, JSValueConst, int, JSValueConst *) { if (cx(c)->frame) cx(c)->dirty = true; else g_dirty = true; return JS_UNDEFINED; }
extern "C" JSValue ppweb_webaudio_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv);   // b52: ppweb_webaudio.cpp
// b52: the Gamepad API - [{ buttons: [17], axes: [4] }] or [] (the bridge has the controller; host tests: none)
extern "C" __attribute__((weak)) int ppweb_gamepad_state(float *, float *) { return 0; }
JSValue n_gamepads(JSContext *c, JSValueConst, int, JSValueConst *) {
    float b[17] = {0}, a[4] = {0};
    JSValue arr = JS_NewArray(c);
    if (ppweb_gamepad_state(b, a)) {
        JSValue o = JS_NewObject(c), bb = JS_NewArray(c), aa = JS_NewArray(c);
        for (uint32_t k = 0; k < 17; ++k) JS_SetPropertyUint32(c, bb, k, JS_NewFloat64(c, b[k]));
        for (uint32_t k = 0; k < 4; ++k) JS_SetPropertyUint32(c, aa, k, JS_NewFloat64(c, a[k]));
        JS_SetPropertyStr(c, o, "buttons", bb); JS_SetPropertyStr(c, o, "axes", aa);
        JS_SetPropertyUint32(c, arr, 0, o);
    }
    return arr;
}
// b52: only a canvas's picture changed (frames keep the full repaint)
bool g_canvas_dirty = false;
JSValue n_canvas_dirty(JSContext *c, JSValueConst, int, JSValueConst *) { if (cx(c)->frame) cx(c)->dirty = true; else g_canvas_dirty = true; return JS_UNDEFINED; }
JSValue n_now(JSContext *c, JSValueConst, int, JSValueConst *) { return JS_NewFloat64(c, now_ms() - g_t0); }
JSValue n_title(JSContext *, JSValueConst, int, JSValueConst *) { return JS_UNDEFINED; }
JSValue n_ws_open(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { int jsid = 0; if (argc > 0) JS_ToInt32(c, &jsid, argv[0]); const int id = route_new(c, jsid); if (g_h.ws_open) g_h.ws_open(id, arg(c, argc, argv, 1).c_str(), arg(c, argc, argv, 2).c_str(), arg(c, argc, argv, 3).c_str()); return JS_UNDEFINED; }
JSValue n_ws_send(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int jsid = 0, bin = 0; if (argc > 0) JS_ToInt32(c, &jsid, argv[0]); if (argc > 2) bin = JS_ToBool(c, argv[2]);
    const int id = route_back(c, jsid);
    size_t n = 0; const char *d = argc > 1 ? JS_ToCStringLen(c, &n, argv[1]) : nullptr;
    if (d) {
        if (bin) {   // a "binary string" (one char per byte, from the runtime): back to bytes
            std::string b; b.reserve(n);
            const unsigned char *p = (const unsigned char *)d, *e = p + n;
            while (p < e) { unsigned cp = *p++; if (cp >= 0xC0 && p < e) { cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F); } b += (char)cp; }
            if (g_h.ws_send) g_h.ws_send(id, b.data(), (int)b.size(), 1);
        } else if (g_h.ws_send) g_h.ws_send(id, d, (int)n, 0);
        JS_FreeCString(c, d);
    }
    return JS_UNDEFINED;
}
JSValue n_ws_close(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { int jsid = 0, code = 1000; if (argc > 0) JS_ToInt32(c, &jsid, argv[0]); if (argc > 1) JS_ToInt32(c, &code, argv[1]); if (g_h.ws_close) g_h.ws_close(route_back(c, jsid), code); return JS_UNDEFINED; }
// b51: canvas - cv(id, op, [numbers], s1, s2) -> number; cvGet(id, x, y, w, h) -> ArrayBuffer; cvPut(id, x, y, w, h, buffer)
JSValue n_cv(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int id = 0; if (argc > 0) JS_ToInt32(c, &id, argv[0]);
    const std::string op = arg(c, argc, argv, 1), s1 = arg(c, argc, argv, 3), s2 = arg(c, argc, argv, 4);
    double nums[64]; int n = 0;
    if (argc > 2 && JS_IsArray(argv[2])) {
        int64_t len = 0; JSValue L = JS_GetPropertyStr(c, argv[2], "length"); JS_ToInt64(c, &len, L); JS_FreeValue(c, L);
        for (int64_t i = 0; i < len && n < 64; i++) { JSValue v = JS_GetPropertyUint32(c, argv[2], (uint32_t)i); double d = 0; JS_ToFloat64(c, &d, v); JS_FreeValue(c, v); nums[n++] = d; }
    }
    return JS_NewFloat64(c, ppcv_op(id, op.c_str(), nums, n, s1.c_str(), s2.c_str()));
}
JSValue n_cv_get(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int v[5] = {0}; for (int i = 0; i < 5 && i < argc; i++) JS_ToInt32(c, &v[i], argv[i]);
    if (v[3] <= 0 || v[4] <= 0 || (long long)v[3] * v[4] > (16LL << 20)) return JS_NULL;
    unsigned char *p = ppcv_get_pixels(v[0], v[1], v[2], v[3], v[4]);
    if (!p) return JS_NULL;
    JSValue r = JS_NewArrayBufferCopy(c, p, (size_t)v[3] * v[4] * 4); std::free(p); return r;
}
JSValue n_cv_put(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int v[5] = {0}; for (int i = 0; i < 5 && i < argc; i++) JS_ToInt32(c, &v[i], argv[i]);
    if (argc < 6) return JS_UNDEFINED;
    size_t n = 0; uint8_t *buf = JS_GetArrayBuffer(c, &n, argv[5]);
    if (!buf) { JS_FreeValue(c, JS_GetException(c)); return JS_UNDEFINED; }
    if (n >= (size_t)v[3] * v[4] * 4) ppcv_put_pixels(v[0], v[1], v[2], v[3], v[4], buf);
    return JS_UNDEFINED;
}
// ---- b51: crypto.subtle on OpenSSL (the app links libcrypto): digest, HMAC, AES-GCM / CBC, PBKDF2
const EVP_MD *md_of(const std::string &a) {
    std::string u; for (char ch : a) if (ch != '-') u += (char)std::toupper((unsigned char)ch);
    if (u == "SHA1") return EVP_sha1(); if (u == "SHA256") return EVP_sha256(); if (u == "SHA384") return EVP_sha384(); if (u == "SHA512") return EVP_sha512();
    return nullptr;
}
bool bytes(JSContext *c, JSValueConst v, std::vector<unsigned char> &out) {
    size_t n = 0;
    uint8_t *p = JS_GetArrayBuffer(c, &n, v);
    if (p) { out.assign(p, p + n); return true; }
    JS_FreeValue(c, JS_GetException(c));
    // a typed array: its buffer, offset, length
    JSValue buf = JS_GetPropertyStr(c, v, "buffer"), off = JS_GetPropertyStr(c, v, "byteOffset"), len = JS_GetPropertyStr(c, v, "byteLength");
    int64_t o = 0, l = 0; JS_ToInt64(c, &o, off); JS_ToInt64(c, &l, len);
    p = JS_GetArrayBuffer(c, &n, buf);
    bool ok = false;
    if (p && o >= 0 && l >= 0 && (size_t)(o + l) <= n) { out.assign(p + o, p + o + l); ok = true; } else JS_FreeValue(c, JS_GetException(c));
    JS_FreeValue(c, buf); JS_FreeValue(c, off); JS_FreeValue(c, len);
    return ok;
}
JSValue ab(JSContext *c, const unsigned char *p, size_t n) { return JS_NewArrayBufferCopy(c, p, n); }
JSValue n_digest(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const EVP_MD *md = md_of(arg(c, argc, argv, 0)); std::vector<unsigned char> d;
    if (!md || argc < 2 || !bytes(c, argv[1], d)) return JS_NULL;
    unsigned char h[EVP_MAX_MD_SIZE]; unsigned int hl = 0;
    if (EVP_Digest(d.data(), d.size(), h, &hl, md, nullptr) != 1) return JS_NULL;
    return ab(c, h, hl);
}
JSValue n_hmac(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const EVP_MD *md = md_of(arg(c, argc, argv, 0)); std::vector<unsigned char> k, d;
    if (!md || argc < 3 || !bytes(c, argv[1], k) || !bytes(c, argv[2], d)) return JS_NULL;
    unsigned char h[EVP_MAX_MD_SIZE]; unsigned int hl = 0;
    if (!HMAC(md, k.data(), (int)k.size(), d.data(), d.size(), h, &hl)) return JS_NULL;
    return ab(c, h, hl);
}
// aes(mode "GCM"|"CBC", encrypt 1|0, key, iv, data, aad, tagBits) -> ArrayBuffer (GCM: ciphertext + tag) or null
JSValue n_aes(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string mode = arg(c, argc, argv, 0); int enc = 1, tagbits = 128;
    if (argc > 1) enc = JS_ToBool(c, argv[1]); if (argc > 6) JS_ToInt32(c, &tagbits, argv[6]);
    std::vector<unsigned char> k, iv, d, aad;
    if (argc < 5 || !bytes(c, argv[2], k) || !bytes(c, argv[3], iv) || !bytes(c, argv[4], d)) return JS_NULL;
    if (argc > 5 && !JS_IsUndefined(argv[5]) && !JS_IsNull(argv[5])) bytes(c, argv[5], aad);
    const bool gcm = mode == "GCM";
    const EVP_CIPHER *ci = gcm ? (k.size() == 16 ? EVP_aes_128_gcm() : k.size() == 24 ? EVP_aes_192_gcm() : EVP_aes_256_gcm())
                               : (k.size() == 16 ? EVP_aes_128_cbc() : k.size() == 24 ? EVP_aes_192_cbc() : EVP_aes_256_cbc());
    if (k.size() != 16 && k.size() != 24 && k.size() != 32) return JS_NULL;
    const int tl = tagbits / 8;
    EVP_CIPHER_CTX *x = EVP_CIPHER_CTX_new();
    std::vector<unsigned char> out(d.size() + 64);
    int n1 = 0, n2 = 0; bool ok = false;
    if (gcm) {
        if (EVP_CipherInit_ex(x, ci, nullptr, nullptr, nullptr, enc) == 1 && EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_GCM_SET_IVLEN, (int)iv.size(), nullptr) == 1 &&
            EVP_CipherInit_ex(x, nullptr, nullptr, k.data(), iv.data(), enc) == 1) {
            if (!aad.empty()) { int t = 0; EVP_CipherUpdate(x, nullptr, &t, aad.data(), (int)aad.size()); }
            if (enc) {
                if (EVP_CipherUpdate(x, out.data(), &n1, d.data(), (int)d.size()) == 1 && EVP_CipherFinal_ex(x, out.data() + n1, &n2) == 1 &&
                    EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_GCM_GET_TAG, tl, out.data() + n1 + n2) == 1) { n2 += tl; ok = true; }
            } else if ((int)d.size() >= tl) {
                const int cl = (int)d.size() - tl;
                std::vector<unsigned char> tag(d.begin() + cl, d.end());
                if (EVP_CipherUpdate(x, out.data(), &n1, d.data(), cl) == 1 && EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_GCM_SET_TAG, tl, tag.data()) == 1 &&
                    EVP_CipherFinal_ex(x, out.data() + n1, &n2) == 1) ok = true;
            }
        }
    } else if (EVP_CipherInit_ex(x, ci, nullptr, k.data(), iv.data(), enc) == 1 && EVP_CipherUpdate(x, out.data(), &n1, d.data(), (int)d.size()) == 1 &&
               EVP_CipherFinal_ex(x, out.data() + n1, &n2) == 1) ok = true;
    EVP_CIPHER_CTX_free(x);
    return ok ? ab(c, out.data(), (size_t)(n1 + n2)) : JS_NULL;
}
JSValue n_pbkdf2(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const EVP_MD *md = md_of(arg(c, argc, argv, 0)); std::vector<unsigned char> p, salt; int iter = 1, bits = 256;
    if (!md || argc < 5 || !bytes(c, argv[1], p) || !bytes(c, argv[2], salt)) return JS_NULL;
    JS_ToInt32(c, &iter, argv[3]); JS_ToInt32(c, &bits, argv[4]);
    if (iter < 1 || iter > 2000000 || bits <= 0 || bits > 4096) return JS_NULL;
    std::vector<unsigned char> out((size_t)bits / 8);
    if (PKCS5_PBKDF2_HMAC((const char *)p.data(), (int)p.size(), salt.data(), (int)salt.size(), iter, md, (int)out.size(), out.data()) != 1) return JS_NULL;
    return ab(c, out.data(), out.size());
}
// b51: public-key crypto (ppweb_pk.cpp) - __N.pk(op, ...): gen / sign / verify / oaep / ecdh / tojwk / fromjwk / rawfrom /
// rawto / describe / pubof; keys as DER ArrayBuffers (SPKI public, PKCS#8 private)
JSValue n_pk(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string op = arg(c, argc, argv, 0);
    auto B = [&](int i) { std::vector<unsigned char> v; if (i < argc) bytes(c, argv[i], v); return std::string(v.begin(), v.end()); };
    auto S = [&](int i) { return arg(c, argc, argv, i); };
    auto I = [&](int i) { int v = 0; if (i < argc) JS_ToInt32(c, &v, argv[i]); return v; };
    auto AB = [&](const std::string &x) { return JS_NewArrayBufferCopy(c, (const uint8_t *)x.data(), x.size()); };
    std::string o, o2;
    if (op == "gen") {
        if (!pk::generate(S(1), I(2), S(3), o, o2)) return JS_NULL;
        JSValue a = JS_NewArray(c); JS_SetPropertyUint32(c, a, 0, AB(o)); JS_SetPropertyUint32(c, a, 1, AB(o2)); return a;
    }
    if (op == "sign") return pk::sign(S(1), S(2), B(3), B(4), I(5), o) ? AB(o) : JS_NULL;
    if (op == "verify") { const int r = pk::verify(S(1), S(2), B(3), B(4), B(5), I(6)); return r < 0 ? JS_NULL : JS_NewBool(c, r == 1); }
    if (op == "oaep") return pk::oaep(argc > 1 && JS_ToBool(c, argv[1]), S(2), B(3), B(4), B(5), o) ? AB(o) : JS_NULL;
    if (op == "ecdh") return pk::ecdh(B(1), B(2), o) ? AB(o) : JS_NULL;
    if (op == "tojwk") return pk::to_jwk(B(1), argc > 2 && JS_ToBool(c, argv[2]), o) ? JS_NewString(c, o.c_str()) : JS_NULL;
    if (op == "fromjwk") { bool priv = false; if (!pk::from_jwk(S(1), priv, o)) return JS_NULL; JSValue a = JS_NewArray(c); JS_SetPropertyUint32(c, a, 0, AB(o)); JS_SetPropertyUint32(c, a, 1, JS_NewBool(c, priv)); return a; }
    if (op == "rawfrom") return pk::ec_raw_from_spki(B(1), o) ? AB(o) : JS_NULL;
    if (op == "rawto") return pk::spki_from_ec_raw(S(1), B(2), o) ? AB(o) : JS_NULL;
    if (op == "describe") { int bits = 0; const std::string d = pk::describe(B(1), argc > 2 && JS_ToBool(c, argv[2]), bits); return d.empty() ? JS_NULL : JS_NewString(c, (d + "|" + std::to_string(bits)).c_str()); }
    if (op == "pubof") return pk::public_of(B(1), o) ? AB(o) : JS_NULL;
    return JS_NULL;
}
// b51: a picture's bytes -> {w, h, data (RGBA ArrayBuffer)} (images that scripts load: new Image(), WebGL textures)
JSValue n_img_decode(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    std::vector<unsigned char> b;
    if (argc < 1 || !bytes(c, argv[0], b) || b.empty()) return JS_NULL;
    unsigned char *px = nullptr; int w = 0, h = 0;
    if (!ppweb_decode_image(b.data(), (int)b.size(), &px, &w, &h) || !px || w <= 0 || h <= 0) { std::free(px); return JS_NULL; }
    JSValue o = JS_NewObject(c);
    JS_SetPropertyStr(c, o, "w", JS_NewInt32(c, w)); JS_SetPropertyStr(c, o, "h", JS_NewInt32(c, h));
    JS_SetPropertyStr(c, o, "data", JS_NewArrayBufferCopy(c, px, (size_t)w * h * 4));
    std::free(px);
    return o;
}
// b51: __N.av(op, ...) - open (url | "") / source / append / end / play / pause / seek / volume / state / close
JSValue n_av(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string op = arg(c, argc, argv, 0);
    auto I = [&](int i) { int v = 0; if (i < argc) JS_ToInt32(c, &v, argv[i]); return v; };
    auto D = [&](int i) { double v = 0; if (i < argc) JS_ToFloat64(c, &v, argv[i]); return v; };
    if (op == "open") return JS_NewInt32(c, ppmedia_open(arg(c, argc, argv, 1).c_str()));
    if (op == "source") return JS_NewInt32(c, ppmedia_add_source(I(1)));
    if (op == "append") { std::vector<unsigned char> b; if (argc > 3 && bytes(c, argv[3], b) && !b.empty()) ppmedia_append(I(1), I(2), b.data(), (int)b.size()); return JS_UNDEFINED; }
    if (op == "end") { ppmedia_end_source(I(1), I(2)); return JS_UNDEFINED; }
    if (op == "play") { ppmedia_play(I(1)); return JS_UNDEFINED; }
    if (op == "pause") { ppmedia_pause(I(1)); return JS_UNDEFINED; }
    if (op == "seek") { ppmedia_seek(I(1), D(2)); return JS_UNDEFINED; }
    if (op == "volume") { ppmedia_volume(I(1), D(2), I(3)); return JS_UNDEFINED; }
    if (op == "rate") { ppmedia_rate(I(1), D(2)); return JS_UNDEFINED; }   // b52
    if (op == "remove") { ppmedia_remove(I(1), I(2), D(3), D(4)); return JS_UNDEFINED; }
    if (op == "ranges") {   // [[start, end], ...] of one SourceBuffer
        double r[128]; const int n = ppmedia_ranges(I(1), I(2), r, 64);
        JSValue a = JS_NewArray(c);
        for (int k = 0; k < n; ++k) { JSValue p2 = JS_NewArray(c); JS_SetPropertyUint32(c, p2, 0, JS_NewFloat64(c, r[k * 2])); JS_SetPropertyUint32(c, p2, 1, JS_NewFloat64(c, r[k * 2 + 1])); JS_SetPropertyUint32(c, a, (uint32_t)k, p2); }
        return a;
    }
    if (op == "close") { ppmedia_close(I(1)); return JS_UNDEFINED; }
    if (op == "state") {
        double t = 0, dur = 0, be = 0; int w = 0, h = 0; char err[160] = "";
        const int f = ppmedia_state(I(1), &t, &dur, &w, &h, &be, err, sizeof err);
        if (f < 0) return JS_NULL;
        JSValue o = JS_NewObject(c);
        JS_SetPropertyStr(c, o, "t", JS_NewFloat64(c, t)); JS_SetPropertyStr(c, o, "dur", JS_NewFloat64(c, dur)); JS_SetPropertyStr(c, o, "w", JS_NewInt32(c, w));
        JS_SetPropertyStr(c, o, "h", JS_NewInt32(c, h)); JS_SetPropertyStr(c, o, "buf", JS_NewFloat64(c, be)); JS_SetPropertyStr(c, o, "f", JS_NewInt32(c, f)); JS_SetPropertyStr(c, o, "err", JS_NewString(c, err));
        return o;
    }
    return JS_UNDEFINED;
}
JSValue n_nav_bin(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {   // b51: navigate with a binary POST body
    if (argc < 3 || !g_h.nav_bin) return JS_UNDEFINED;
    const std::string b = latin1(c, argv[1]);
    g_h.nav_bin(arg(c, argc, argv, 0).c_str(), b.data(), (int)b.size(), arg(c, argc, argv, 2).c_str());
    return JS_UNDEFINED;
}
// b51: the file picker - a folder's entries ("name\td|f\tsize\n", folders first) and a file's bytes
JSValue n_fs_list(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string dir = arg(c, argc, argv, 0);
    DIR *d = opendir(dir.c_str());
    if (!d) return JS_NULL;
    std::vector<std::string> ds, fs;
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        const std::string p = dir + (dir.size() && dir.back() == '/' ? "" : "/") + e->d_name;
        struct stat st {};
        if (stat(p.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) ds.push_back(std::string(e->d_name) + "\td\t0");
        else if (S_ISREG(st.st_mode)) fs.push_back(std::string(e->d_name) + "\tf\t" + std::to_string((long long)st.st_size));
        if (ds.size() + fs.size() > 400) break;
    }
    closedir(d);
    std::sort(ds.begin(), ds.end()); std::sort(fs.begin(), fs.end());
    std::string out;
    for (auto &x : ds) out += x + "\n";
    for (auto &x : fs) out += x + "\n";
    return JS_NewString(c, out.c_str());
}
JSValue n_fs_read(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const std::string path = arg(c, argc, argv, 0);
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return JS_NULL;
    std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (64L << 20)) { std::fclose(f); return JS_NULL; }   // 64 MB at most
    std::vector<uint8_t> b((std::size_t)n);
    const bool ok = n == 0 || std::fread(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    return ok ? JS_NewArrayBufferCopy(c, b.data(), b.size()) : JS_NULL;
}
JSValue n_clip_set(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (g_h.clip_set) g_h.clip_set(arg(c, argc, argv, 0).c_str()); return JS_UNDEFINED; }
JSValue n_clip_get(JSContext *c, JSValueConst, int, JSValueConst *) { static char b[16384]; b[0] = 0; if (g_h.clip_get) g_h.clip_get(b, sizeof b); return JS_NewString(c, b); }
JSValue n_pw_save(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (g_h.pw_save) g_h.pw_save(arg(c, argc, argv, 0).c_str(), arg(c, argc, argv, 1).c_str(), arg(c, argc, argv, 2).c_str()); return JS_UNDEFINED; }
JSValue n_pw_get(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    char u[512] = "", pw[512] = "";
    if (!g_h.pw_get || !g_h.pw_get(arg(c, argc, argv, 0).c_str(), u, sizeof u, pw, sizeof pw)) return JS_NULL;
    JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "user", JS_NewString(c, u)); JS_SetPropertyStr(c, o, "pass", JS_NewString(c, pw)); return o;
}
JSValue n_scroll_to(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { if (cx(c)->frame) return JS_UNDEFINED; double y = 0; if (argc > 0) JS_ToFloat64(c, &y, argv[0]); if (g_h.scroll_to && y == y) g_h.scroll_to(y < 0 ? 0 : (int)y); return JS_UNDEFINED; }

// ---- timers
JSValue timer(JSContext *c, int argc, JSValueConst *argv, bool repeat) {
    if (argc < 1) return JS_NewInt32(c, 0);
    double ms = 0; if (argc > 1) JS_ToFloat64(c, &ms, argv[1]);
    if (!(ms >= 0)) ms = 0;
    Timer t; t.id = g_timer_seq++;
    if (JS_IsFunction(c, argv[0])) t.fn = JS_DupValue(c, argv[0]);
    else { const std::string code = str(c, argv[0]); t.fn = JS_Eval(c, ("(function(){" + code + "\n})").c_str(), code.size() + 14, "<timer>", JS_EVAL_TYPE_GLOBAL); if (JS_IsException(t.fn)) { log_exc("timer"); return JS_NewInt32(c, 0); } }
    for (int i = 2; i < argc; i++) t.args.push_back(JS_DupValue(c, argv[i]));
    t.due = now_ms() + ms; t.every = repeat ? (ms < 10 ? 10 : ms) : -1;
    t.ctx = c;
    g_timers.push_back(std::move(t));
    return JS_NewInt32(c, g_timers.back().id);
}
void timer_free(Timer &t) { JSContext *c = t.ctx ? t.ctx : g_ctx; JS_FreeValue(c, t.fn); for (auto &a : t.args) JS_FreeValue(c, a); }
JSValue n_set_timeout(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { return timer(c, argc, argv, false); }
JSValue n_set_interval(JSContext *c, JSValueConst, int argc, JSValueConst *argv) { return timer(c, argc, argv, true); }
JSValue n_clear(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    int id = 0; if (argc > 0) JS_ToInt32(c, &id, argv[0]);
    for (auto it = g_timers.begin(); it != g_timers.end(); ++it) if (it->id == id) { timer_free(*it); g_timers.erase(it); break; }
    return JS_UNDEFINED;
}

// ---- ES modules: "import x from './a.js'" -> resolved against the importer, fetched, compiled
// b51: import maps - bare specifiers like "react" resolve through the page's <script type="importmap">.
// g_importmap holds the "imports" pairs (longest-prefix match wins, as the spec says); g_importmap_base is the page URL.
std::vector<std::pair<std::string, std::string>> g_importmap;
std::string g_importmap_base;
static std::string json_find_string(const std::string &j, std::size_t &i);
static void parse_import_map(const std::string &j) {
    g_importmap.clear();
    std::size_t p = j.find("\"imports\"");
    if (p == std::string::npos) return;
    p = j.find('{', p);
    if (p == std::string::npos) return;
    std::size_t i = p + 1;
    int depth = 1;
    while (i < j.size() && depth > 0) {
        while (i < j.size() && j[i] != '"' && j[i] != '}') { if (j[i] == '{') depth++; if (j[i] == '}') { depth--; if (depth == 0) break; } i++; }
        if (i >= j.size() || j[i] == '}') break;
        const std::string key = json_find_string(j, i);   // advances i past the key string
        while (i < j.size() && j[i] != ':') i++;
        if (i < j.size()) i++;
        while (i < j.size() && (j[i] == ' ' || j[i] == '\n' || j[i] == '\t')) i++;
        if (i < j.size() && j[i] == '"') { const std::string val = json_find_string(j, i); if (!key.empty()) g_importmap.emplace_back(key, val); }
    }
    // longest key first, so "react-dom/" beats "react"
    std::sort(g_importmap.begin(), g_importmap.end(), [](const auto &a, const auto &b2){ return a.first.size() > b2.first.size(); });
}
static std::string json_find_string(const std::string &j, std::size_t &i) {
    while (i < j.size() && j[i] != '"') i++;
    if (i >= j.size()) return "";
    i++; std::string out;
    while (i < j.size() && j[i] != '"') { if (j[i] == '\\' && i + 1 < j.size()) { i++; out += j[i]; } else out += j[i]; i++; }
    if (i < j.size()) i++;
    return out;
}
JSValue n_import_map(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    std::string j, base;
    if (argc > 0) { const char *x = JS_ToCString(c, argv[0]); if (x) { j = x; JS_FreeCString(c, x); } }
    if (argc > 1) { const char *x = JS_ToCString(c, argv[1]); if (x) { base = x; JS_FreeCString(c, x); } }
    g_importmap_base = base;
    parse_import_map(j);
    return JS_UNDEFINED;
}
// resolve a bare specifier through the import map (exact, then a "prefix/" trailing-slash match)
static bool import_map_apply(const std::string &name, std::string &out) {
    for (const auto &kv : g_importmap) {
        if (kv.first == name) { out = kv.second; return true; }
        if (!kv.first.empty() && kv.first.back() == '/' && name.rfind(kv.first, 0) == 0) { out = kv.second + name.substr(kv.first.size()); return true; }
    }
    return false;
}
char *mod_normalize(JSContext *c, const char *base, const char *name, void *) {
    std::string n = name, b = base ? base : "";
    // b51: an import-map entry replaces the specifier first (then the usual URL resolution runs on the result)
    { std::string mapped; if (import_map_apply(n, mapped)) { n = mapped; if (b.empty() || b == "<module>") b = g_importmap_base; } }
    std::string r;
    if (n.rfind("http://", 0) == 0 || n.rfind("https://", 0) == 0) r = n;
    else if (n.rfind("//", 0) == 0) r = b.substr(0, b.find(':') + 1) + n;
    else if (!n.empty() && n[0] == '/') { const std::size_t p = b.find("://"); const std::size_t s = p == std::string::npos ? std::string::npos : b.find('/', p + 3); r = (s == std::string::npos ? b : b.substr(0, s)) + n; }
    else {   // ./x, ../x, x
        std::string dir = b.substr(0, b.find_first_of("?#"));
        dir = dir.substr(0, dir.rfind('/') + 1);
        std::string rest = n;
        while (true) {
            if (rest.rfind("./", 0) == 0) rest = rest.substr(2);
            else if (rest.rfind("../", 0) == 0) { rest = rest.substr(3); if (dir.size() > 1) { dir.pop_back(); dir = dir.substr(0, dir.rfind('/') + 1); } }
            else break;
        }
        r = dir + rest;
    }
    char *o = static_cast<char *>(js_malloc(c, r.size() + 1));
    if (o) std::memcpy(o, r.c_str(), r.size() + 1);
    return o;
}
JSModuleDef *mod_load(JSContext *c, const char *name, void *) {
    char *b = nullptr; int n = 0;
    if (!g_h.load || !g_h.load(name, &b, &n) || !b) { std::free(b); JS_ThrowReferenceError(c, "could not load module %s", name); return nullptr; }
    JSValue f = JS_Eval(c, b, (size_t)n, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    std::free(b);
    if (JS_IsException(f)) return nullptr;
    JSModuleDef *m = static_cast<JSModuleDef *>(JS_VALUE_GET_PTR(f));
    JS_FreeValue(c, f);
    return m;
}
JSContext *g_defctx = nullptr;   // b51: the context def() fills
void def(JSValue o, const char *name, JSCFunction *fn, int n) { JSContext *c = g_defctx ? g_defctx : g_ctx; JS_SetPropertyStr(c, o, name, JS_NewCFunction(c, fn, name, n)); }
JSValue call_pp_in(JSContext *c, const char *fn, int argc, JSValue *argv, double budget_ms = 3000) {
    JSValue g = JS_GetGlobalObject(c), pp = JS_GetPropertyStr(c, g, "__pp"), f = JS_GetPropertyStr(c, pp, fn);
    arm(budget_ms);
    JSValue r = JS_IsFunction(c, f) ? JS_Call(c, f, pp, argc, argv) : JS_UNDEFINED;
    g_deadline = 0;
    if (JS_IsException(r)) {   // the exception of THIS context
        JSValue e = JS_GetException(c); std::string m = str(c, e); JS_FreeValue(c, e);
        if (g_h.log) { std::string l = std::string("JS ") + fn + (c == g_ctx ? "" : " (frame)") + ": " + m; g_h.log(l.substr(0, 6000).c_str()); }
        r = JS_UNDEFINED;
    }
    JS_FreeValue(c, f); JS_FreeValue(c, pp); JS_FreeValue(c, g);
    for (int i = 0; i < argc; i++) JS_FreeValue(c, argv[i]);
    run_jobs();
    return r;
}
JSValue call_pp(const char *fn, int argc, JSValue *argv, double budget_ms = 3000) { return call_pp_in(g_ctx, fn, argc, argv, budget_ms); }
}

// b51: natives + timers + console + the runtime into a context
std::vector<uint8_t> g_rt_bc;
bool setup_ctx(JSContext *c) {
    g_defctx = c;
    JSValue g = JS_GetGlobalObject(c);
    JSValue N = JS_NewObject(c);
    def(N, "nav", n_nav, 3); def(N, "req", n_req, 6); def(N, "load", n_load, 1); def(N, "evalScript", n_eval_script, 2); def(N, "evalModule", n_eval_module, 2); def(N, "importMap", n_import_map, 2);
    def(N, "cookieGet", n_cookie_get, 0); def(N, "cookieSet", n_cookie_set, 1); def(N, "storeGet", n_store_get, 1); def(N, "storeSet", n_store_set, 2);
    def(N, "urlChanged", n_url_changed, 1); def(N, "media", n_media, 1); def(N, "log", n_log, 1); def(N, "dirty", n_dirty, 0); def(N, "canvasDirty", n_canvas_dirty, 0); def(N, "gamepads", n_gamepads, 0); def(N, "webaudio", ppweb_webaudio_native, 13); def(N, "now", n_now, 0); def(N, "title", n_title, 1); def(N, "scrollTo", n_scroll_to, 1); def(N, "wsOpen", n_ws_open, 4); def(N, "cv", n_cv, 5); def(N, "digest", n_digest, 2); def(N, "navBin", n_nav_bin, 3); def(N, "fsList", n_fs_list, 1); def(N, "fsRead", n_fs_read, 1); def(N, "clipSet", n_clip_set, 1); def(N, "pk", n_pk, 7); def(N, "wasm", ppweb_wasm_native, 4); def(N, "gl", ppweb_webgl_native, 12); def(N, "imgDecode", n_img_decode, 1); def(N, "av", n_av, 4); def(N, "clipGet", n_clip_get, 0); def(N, "pwSave", n_pw_save, 3); def(N, "pwGet", n_pw_get, 1); def(N, "hmac", n_hmac, 3); def(N, "aes", n_aes, 7); def(N, "pbkdf2", n_pbkdf2, 5); def(N, "cvGet", n_cv_get, 5); def(N, "cvPut", n_cv_put, 6); def(N, "wsSend", n_ws_send, 3); def(N, "wsClose", n_ws_close, 2);
    JS_SetPropertyStr(c, g, "__N", N);
    def(g, "setTimeout", n_set_timeout, 2); def(g, "setInterval", n_set_interval, 2); def(g, "clearTimeout", n_clear, 1); def(g, "clearInterval", n_clear, 1);
    JSValue con = JS_NewObject(c);
    for (const char *k : {"log", "info", "warn", "error", "debug", "trace"}) def(con, k, n_log, 1);
    JS_SetPropertyStr(c, con, "group", JS_NewCFunction(c, n_now, "group", 0));
    JS_SetPropertyStr(c, con, "groupEnd", JS_NewCFunction(c, n_now, "groupEnd", 0));
    JS_SetPropertyStr(c, con, "time", JS_NewCFunction(c, n_now, "time", 0));
    JS_SetPropertyStr(c, con, "timeEnd", JS_NewCFunction(c, n_now, "timeEnd", 0));
    JS_SetPropertyStr(c, con, "table", JS_NewCFunction(c, n_log, "table", 1));
    JS_SetPropertyStr(c, con, "assert", JS_NewCFunction(c, n_now, "assert", 0));
    JS_SetPropertyStr(c, con, "count", JS_NewCFunction(c, n_now, "count", 0));
    JS_SetPropertyStr(c, con, "dir", JS_NewCFunction(c, n_log, "dir", 1));
    JS_SetPropertyStr(c, g, "console", con);
    JS_FreeValue(c, g);
    g_defctx = nullptr;
    JSValue fn = JS_ReadObject(c, g_rt_bc.data(), g_rt_bc.size(), JS_READ_OBJ_BYTECODE);
    if (JS_IsException(fn)) { JS_FreeValue(c, JS_GetException(c)); return false; }
    JSValue r = JS_EvalFunction(c, fn);
    if (JS_IsException(r)) { JSValue e = JS_GetException(c); if (g_h.log) g_h.log(("JS runtime: " + str(c, e)).c_str()); JS_FreeValue(c, e); return false; }
    JS_FreeValue(c, r);
    run_jobs();
    return true;
}
extern "C" {
// the runtime: shim + URL + linkedom + runtime.js in one file (assets/ppweb/runtime.js); 0 = could not start
void ppjs_frames_close(void);   // b51: defined below, used by ppjs_shutdown
void ppjs_shutdown(void);
static void ppjs_shutdown_atexit(void) { ppjs_shutdown(); }
int ppjs_init(const char *runtime_path, const ppjs_host *host) {
    if (g_ctx) return 1;
    g_h = *host;
    g_t0 = now_ms();
    FILE *f = std::fopen(runtime_path, "rb");
    if (!f) { logf("ppweb runtime missing: %s", runtime_path); return 0; }
    std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
    std::string src(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    src.resize(std::fread(&src[0], 1, src.size(), f));
    std::fclose(f);
    g_rt = JS_NewRuntime();
    JS_SetMemoryLimit(g_rt, 640u << 20);
    JS_SetMaxStackSize(g_rt, 6u << 20);   // the engine thread has 8 MB
    JS_SetGCThreshold(g_rt, 64u << 20);
    JS_SetInterruptHandler(g_rt, interrupt, nullptr);
    JS_SetModuleLoaderFunc(g_rt, mod_normalize, mod_load, nullptr);
    g_ctx = JS_NewContext(g_rt);
    // b51: the runtime compiled once; every context (the page, each iframe) loads the bytecode
    {
        JSValue fn = JS_Eval(g_ctx, src.data(), src.size(), "ppweb-runtime.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(fn)) { log_exc("runtime"); return 0; }
        size_t sz = 0;
        uint8_t *bc = JS_WriteObject(g_ctx, &sz, fn, JS_WRITE_OBJ_BYTECODE);
        if (bc) { g_rt_bc.assign(bc, bc + sz); js_free(g_ctx, bc); }
        JS_FreeValue(g_ctx, fn);
    }
    if (!setup_ctx(g_ctx)) return 0;
    run_jobs();
    std::atexit(ppjs_shutdown_atexit);   // b51: free the runtime on a normal exit (no JS_FreeRuntime assert)
    return 1;
}
// b51: a clean teardown so QuickJS's JS_FreeRuntime does not assert on live objects (the log showed
// "list_empty(&rt->gc_obj_list)" on shutdown). Frees the frames, the page's timers and routes, runs the GC, then the
// context and the runtime, in that order. Safe to call more than once.
extern "C" void ppwasm_free_all(JSContext *c);
void ppjs_shutdown(void) {
    if (!g_rt) return;
    if (g_ctx) ppwasm_free_all(g_ctx);   // b51: release wasm instances' retained JS functions first
    ppjs_frames_close();
    for (auto &t : g_timers) timer_free(t);
    g_timers.clear();
    g_route.clear(); g_route_back.clear();
    g_frame_navs.clear();
    if (g_ctx) { run_jobs(); JS_RunGC(g_rt); JS_FreeContext(g_ctx); g_ctx = nullptr; }
    JS_FreeRuntime(g_rt);
    g_rt = nullptr;
    g_rt_bc.clear();
}
void ppjs_frames_close(void);
void ppjs_load(const char *html, const char *url) {
    if (!g_ctx) return;
    ppjs_frames_close();   // b51: the old page's frames (their contexts, timers, routes)
    for (auto it = g_timers.begin(); it != g_timers.end();) { if (!it->ctx || it->ctx == g_ctx) { timer_free(*it); it = g_timers.erase(it); } else ++it; }   // the old page's timers go
    for (auto it = g_route.begin(); it != g_route.end();) { if (it->second.first == g_ctx) { g_route_back.erase({it->second.first, it->second.second}); it = g_route.erase(it); } else ++it; }
    g_url = url ? url : "";
    JSValue a[2] = {JS_NewString(g_ctx, html ? html : ""), JS_NewString(g_ctx, g_url.c_str())};
    JSValue r = call_pp("load", 2, a, 20000);
    JS_FreeValue(g_ctx, r);
    JS_RunGC(g_rt);
    g_dirty = true;
}
// the DOM as HTML for litehtml (malloc'd), and clears the dirty flag
char *ppjs_snapshot(void) {
    if (!g_ctx) return nullptr;
    JSValue r = call_pp("snapshot", 0, nullptr, 5000);
    size_t n = 0;
    const char *s = JS_ToCStringLen(g_ctx, &n, r);
    char *o = nullptr;
    if (s) { o = static_cast<char *>(std::malloc(n + 1)); if (o) { std::memcpy(o, s, n); o[n] = 0; } JS_FreeCString(g_ctx, s); }
    JS_FreeValue(g_ctx, r);
    g_dirty = false;
    g_canvas_dirty = false;
    ppcv_publish();   // b51: canvases drawn since the last layout -> their pictures
    ppgl_publish();   // b51: WebGL canvases too
    return o;
}
int ppjs_dirty(void) { return g_dirty ? 1 : 0; }
// b52: canvases drawn since the last publish -> their pictures (no snapshot / layout); how many changed
int ppjs_canvas_dirty(void) { return g_canvas_dirty ? 1 : 0; }
int ppjs_canvas_publish(void) { g_canvas_dirty = false; return ppcv_publish() + ppgl_publish(); }
int ppjs_has_timers(void) { return g_timers.empty() ? 0 : 1; }
// b51: milliseconds until the next timer is due (-1: none) - the engine sleeps until then
int ppjs_next_timer_ms(void) {
    if (g_timers.empty()) return -1;
    double due = 1e18; for (auto &t : g_timers) due = std::min(due, t.due);
    const double d = due - now_ms();
    return d <= 0 ? 0 : d > 60000 ? 60000 : (int)d;
}
// run the timers that are due and the promise jobs
void ppjs_tick(void) {
    if (!g_ctx) return;
    const double t = now_ms();
    for (int guard = 0; guard < 64; guard++) {
        int k = -1;
        for (int i = 0; i < (int)g_timers.size(); i++) if (g_timers[i].due <= t && (k < 0 || g_timers[i].due < g_timers[k].due)) k = i;
        if (k < 0) break;
        Timer tm = g_timers[k];   // copy (the handles are shared)
        const bool repeat = tm.every > 0;
        if (repeat) g_timers[k].due = t + tm.every; else g_timers.erase(g_timers.begin() + k);
        JSContext *tc = tm.ctx ? tm.ctx : g_ctx;   // b51: the context it belongs to (the page or a frame)
        arm(8000);   // b52: (was 3 s) an app's deferred start-up runs in timers
        JSValue r = JS_Call(tc, tm.fn, JS_UNDEFINED, (int)tm.args.size(), tm.args.data());
        g_deadline = 0;
        if (JS_IsException(r)) { JSValue e = JS_GetException(tc); if (g_h.log) g_h.log(("JS timer" + std::string(tc == g_ctx ? "" : " (frame)") + ": " + str(tc, e)).substr(0, 600).c_str()); JS_FreeValue(tc, e); }
        JS_FreeValue(tc, r);
        if (!repeat) timer_free(tm);
        run_jobs();
    }
    run_jobs();
}
void ppjs_deliver(int nid, int status, const char *body, int len, const char *headers, const char *final_url) {
    if (!g_ctx) return;
    auto it = g_route.find(nid);   // b51: who asked (a page that has gone: nobody)
    if (it == g_route.end()) return;
    JSContext *c = it->second.first; const int id = it->second.second;
    g_route_back.erase({c, id}); g_route.erase(it);
    // b51: the body as bytes (an ArrayBuffer) - a string would have been read as UTF-8 and broken every binary answer
    JSValue a[5] = {JS_NewInt32(c, id), JS_NewInt32(c, status), JS_NewArrayBufferCopy(c, reinterpret_cast<const uint8_t *>(body ? body : ""), body ? (size_t)len : 0), JS_NewString(c, headers ? headers : ""), JS_NewString(c, final_url ? final_url : "")};
    JSValue r = call_pp_in(c, "deliver", 5, a);
    JS_FreeValue(c, r);
}
void ppjs_click(int ppid) { if (!g_ctx || ppid <= 0) return; JSValue a[1] = {JS_NewInt32(g_ctx, ppid)}; JSValue r = call_pp("click", 1, a); JS_FreeValue(g_ctx, r); }
int ppjs_focus_info(char *out, int cap) {
    if (!g_ctx) { if (cap) out[0] = 0; return 0; }
    JSValue r = call_pp("focusInfo", 0, nullptr);
    const std::string s = str(g_ctx, r);
    JS_FreeValue(g_ctx, r);
    std::snprintf(out, (size_t)cap, "%s", s.c_str());
    return s.find("\"editable\":true") != std::string::npos ? 1 : 0;
}
void ppjs_type(const char *text, int submit) { if (!g_ctx) return; JSValue a[2] = {JS_NewString(g_ctx, text ? text : ""), JS_NewBool(g_ctx, submit != 0)}; JSValue r = call_pp("type", 2, a); JS_FreeValue(g_ctx, r); }
void ppjs_key(const char *k) { if (!g_ctx) return; JSValue a[1] = {JS_NewString(g_ctx, k ? k : "")}; JSValue r = call_pp("key", 1, a); JS_FreeValue(g_ctx, r); }
int ppjs_back(void) { if (!g_ctx) return 0; JSValue r = call_pp("back", 0, nullptr); const int b = JS_ToBool(g_ctx, r); JS_FreeValue(g_ctx, r); return b; }
int ppjs_forward(void) { if (!g_ctx) return 0; JSValue r = call_pp("forward", 0, nullptr); const int b = JS_ToBool(g_ctx, r); JS_FreeValue(g_ctx, r); return b; }
void ppjs_title(char *out, int cap) { if (!g_ctx) { if (cap) out[0] = 0; return; } JSValue r = call_pp("title", 0, nullptr); std::snprintf(out, (size_t)cap, "%s", str(g_ctx, r).c_str()); JS_FreeValue(g_ctx, r); }
void ppjs_eval(const char *code) { if (!g_ctx || !code) return; arm(3000); JSValue r = JS_Eval(g_ctx, code, std::strlen(code), "<console>", JS_EVAL_TYPE_GLOBAL); g_deadline = 0; if (JS_IsException(r)) log_exc("eval"); JS_FreeValue(g_ctx, r); run_jobs(); }
}
extern "C" {
// b51: the layout's geometry ("id:x,y,w,h;...") and the page height, after every layout
void ppjs_set_geometry(const char *geo, int page_h) {
    if (!g_ctx || !geo) return;
    JSValue a[2] = {JS_NewString(g_ctx, geo), JS_NewInt32(g_ctx, page_h)};
    JSValue r = call_pp("setGeom", 2, a);
    JS_FreeValue(g_ctx, r);
}
// b51: the scroll position and the viewport, whenever they change
void ppjs_set_scroll(int y, int vw, int vh) {
    if (!g_ctx) return;
    JSValue a[3] = {JS_NewInt32(g_ctx, y), JS_NewInt32(g_ctx, vw), JS_NewInt32(g_ctx, vh)};
    JSValue r = call_pp("setScroll", 3, a);
    JS_FreeValue(g_ctx, r);
}
}
extern "C" {
// b51: a WebSocket event (kind 1 open, 2 text, 3 binary, 4 close, 5 error)
void ppjs_ws_event(int nid, int kind, const char *data, int len, int code) {
    if (!g_ctx) return;
    auto it = g_route.find(nid);   // b51: the socket's context and its own id
    if (it == g_route.end()) return;
    JSContext *c = it->second.first; const int id = it->second.second;
    if (kind == 4) { g_route_back.erase({c, id}); g_route.erase(it); }   // closed: the route goes
    JSValue payload;
    if (kind == 3) {   // binary: an ArrayBuffer
        payload = JS_NewArrayBufferCopy(c, reinterpret_cast<const uint8_t *>(data ? data : ""), data ? (size_t)len : 0);
    } else payload = JS_NewStringLen(c, data ? data : "", data ? (size_t)len : 0);
    JSValue a[4] = {JS_NewInt32(c, id), JS_NewInt32(c, kind), payload, JS_NewInt32(c, code)};
    JSValue r = call_pp_in(c, "wsEvent", 4, a);
    JS_FreeValue(c, r);
}
// ---- b51: iframes with their own JavaScript - a context each (at most 4 a page), its DOM, its scripts, its timers;
// the bridge renders its snapshot into the frame's picture and asks again when the frame's DOM changed
struct Frame { JSContext *c = nullptr; Ctx *x = nullptr; int fid = 0; };
std::vector<Frame> g_frames;
int g_fid = 0;
void ppjs_frames_close(void) {
    for (auto &f : g_frames) {
        for (auto it = g_timers.begin(); it != g_timers.end();) { if (it->ctx == f.c) { timer_free(*it); it = g_timers.erase(it); } else ++it; }
        for (auto it = g_route.begin(); it != g_route.end();) { if (it->second.first == f.c) { g_route_back.erase({it->second.first, it->second.second}); it = g_route.erase(it); } else ++it; }
        run_jobs();
        JS_FreeContext(f.c);
        delete f.x;
    }
    g_frames.clear();
    if (g_rt) JS_RunGC(g_rt);
}
int ppjs_frame_open(const char *html, const char *url) {
    if (!g_ctx || g_frames.size() >= 4) return 0;
    Frame f;
    f.c = JS_NewContext(g_rt);
    if (!f.c) return 0;
    f.x = new Ctx(); f.x->frame = true; f.x->url = url ? url : ""; f.x->fid = ++g_fid; f.fid = f.x->fid;
    JS_SetContextOpaque(f.c, f.x);
    if (!setup_ctx(f.c)) { JS_FreeContext(f.c); delete f.x; return 0; }
    g_frames.push_back(f);
    JSValue a[2] = {JS_NewString(f.c, html ? html : ""), JS_NewString(f.c, f.x->url.c_str())};
    JSValue r = call_pp_in(f.c, "load", 2, a, 10000);
    JS_FreeValue(f.c, r);
    f.x->dirty = true;
    return f.fid;
}
static Frame *frame_by(int fid) { for (auto &f : g_frames) if (f.fid == fid) return &f; return nullptr; }
// b51: interactive frames - the input of the page goes to the frame's own runtime
void ppjs_frame_click(int fid, int ppid) { Frame *f = frame_by(fid); if (!f || ppid <= 0) return; JSValue a[1] = {JS_NewInt32(f->c, ppid)}; JSValue r = call_pp_in(f->c, "click", 1, a); JS_FreeValue(f->c, r); }
int ppjs_frame_focus_info(int fid, char *out, int cap) {
    Frame *f = frame_by(fid); if (!f) { if (cap) out[0] = 0; return 0; }
    JSValue r = call_pp_in(f->c, "focusInfo", 0, nullptr);
    const std::string s2 = str(f->c, r); JS_FreeValue(f->c, r);
    std::snprintf(out, (size_t)cap, "%s", s2.c_str());
    return s2.find("\"editable\":true") != std::string::npos ? 1 : 0;
}
void ppjs_frame_type(int fid, const char *text, int submit) { Frame *f = frame_by(fid); if (!f) return; JSValue a[2] = {JS_NewString(f->c, text ? text : ""), JS_NewBool(f->c, submit != 0)}; JSValue r = call_pp_in(f->c, "type", 2, a); JS_FreeValue(f->c, r); }
void ppjs_frame_key(int fid, const char *k) { Frame *f = frame_by(fid); if (!f) return; JSValue a[1] = {JS_NewString(f->c, k ? k : "")}; JSValue r = call_pp_in(f->c, "key", 1, a); JS_FreeValue(f->c, r); }
// a navigation a frame asked for: 1 with its frame id, url and (POST) body; 0 = none
int ppjs_frame_take_nav(int *fid, char *url, int ucap, char *post, int pcap) {
    if (g_frame_navs.empty()) return 0;
    FrameNav n = g_frame_navs.front(); g_frame_navs.erase(g_frame_navs.begin());
    *fid = n.fid; std::snprintf(url, (size_t)ucap, "%s", n.url.c_str()); std::snprintf(post, (size_t)pcap, "%s", n.post.c_str());
    return 1;
}
// the frame shows another page: its timers / requests go, the new DOM and scripts come in the same context
void ppjs_frame_reload(int fid, const char *html, const char *url) {
    Frame *f = frame_by(fid); if (!f) return;
    for (auto it = g_timers.begin(); it != g_timers.end();) { if (it->ctx == f->c) { timer_free(*it); it = g_timers.erase(it); } else ++it; }
    for (auto it = g_route.begin(); it != g_route.end();) { if (it->second.first == f->c) { g_route_back.erase({it->second.first, it->second.second}); it = g_route.erase(it); } else ++it; }
    f->x->url = url ? url : "";
    JSValue a[2] = {JS_NewString(f->c, html ? html : ""), JS_NewString(f->c, f->x->url.c_str())};
    JSValue r = call_pp_in(f->c, "load", 2, a, 10000);
    JS_FreeValue(f->c, r);
    f->x->dirty = true;
}
int ppjs_frame_dirty(int fid) { Frame *f = frame_by(fid); return f && f->x->dirty ? 1 : 0; }
char *ppjs_frame_snapshot(int fid) {
    Frame *f = frame_by(fid);
    if (!f) return nullptr;
    JSValue r = call_pp_in(f->c, "snapshot", 0, nullptr, 5000);
    size_t n = 0; const char *s2 = JS_ToCStringLen(f->c, &n, r);
    char *o = nullptr;
    if (s2) { o = static_cast<char *>(std::malloc(n + 1)); if (o) { std::memcpy(o, s2, n); o[n] = 0; } JS_FreeCString(f->c, s2); }
    JS_FreeValue(f->c, r);
    f->x->dirty = false;
    return o;
}
}
