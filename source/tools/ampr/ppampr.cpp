// SPDX-License-Identifier: GPL-3.0-or-later
// ppampr - PS Play's AMPR LZ4 game compression helper. A PS5 PAYLOAD (ps5-payload-sdk, its own process), the way
// LZ4 Game Compressor (gameboy829) runs the same backend: PS Play v1.005 linked the backend into the eboot and ran it
// there - C++17 exceptions, std::filesystem, std::regex, iostream redirection, many std::threads inside the native app's
// runtime - and the app closed as soon as a compression started. Here a failure ends this process, never PS Play.
//
// Protocol, all in <dir> (/data/ps_play/ampr, or $PPAMPR_DIR for host tests):
//   request.json  written by PS Play: {"id":"...","src":"...","out":"...","runtime":"...","level":7,"verify":1}
//   status.json   written here (tmp + rename), at least every 2 s while running:
//                 {"id":"...","state":"running|done|failed|cancelled","phase":"...","done":N,"total":N,
//                  "logical":N,"required":N,"msg":"...","pid":N,"hb":unix_seconds}
//   cancel        created by PS Play to stop (checked by the backend's cancellation hook)
//   ampr.log      the backend's log lines
#include "ampr_backend.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static std::string g_dir = "/data/ps_play/ampr";
static std::mutex g_mx;
struct Status {
    std::string id, state = "running", phase = "starting", msg;
    unsigned long long done = 0, total = 0, logical = 0, required = 0;
};
static Status g_st;
static std::atomic<bool> g_running{true};

static std::string path(const char *name) { return g_dir + "/" + name; }
static std::string esc(const std::string &s)
{
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += static_cast<char>(c);
    }
    return o;
}
// flat JSON object: "key":"string" (with \" \\ \n \t \uXXXX<0x80 escapes) or "key":integer
static bool jstr(const std::string &j, const char *k, std::string &out)
{
    const std::string key = std::string("\"") + k + "\"";
    size_t p = j.find(key);
    if (p == std::string::npos) return false;
    p = j.find(':', p + key.size());
    if (p == std::string::npos) return false;
    p = j.find('"', p);
    if (p == std::string::npos) return false;
    out.clear();
    for (++p; p < j.size() && j[p] != '"'; ++p) {
        char c = j[p];
        if (c == '\\' && p + 1 < j.size()) {
            const char e = j[++p];
            if (e == 'n') c = '\n';
            else if (e == 't') c = '\t';
            else if (e == 'u' && p + 4 < j.size()) { c = static_cast<char>(std::strtol(j.substr(p + 1, 4).c_str(), nullptr, 16)); p += 4; }
            else c = e;
        }
        out += c;
    }
    return p < j.size();
}
static long long jint(const std::string &j, const char *k, long long def)
{
    const std::string key = std::string("\"") + k + "\"";
    size_t p = j.find(key);
    if (p == std::string::npos) return def;
    p = j.find(':', p + key.size());
    if (p == std::string::npos) return def;
    return std::strtoll(j.c_str() + p + 1, nullptr, 10);
}
static void write_status_locked()
{
    const Status &s = g_st;
    char head[512];
    std::snprintf(head, sizeof head, "\"done\":%llu,\"total\":%llu,\"logical\":%llu,\"required\":%llu,\"pid\":%d,\"hb\":%lld",
                  s.done, s.total, s.logical, s.required, static_cast<int>(getpid()), static_cast<long long>(std::time(nullptr)));
    const std::string js = "{\"id\":\"" + esc(s.id) + "\",\"state\":\"" + s.state + "\",\"phase\":\"" + esc(s.phase) + "\",\"msg\":\"" +
                           esc(s.msg) + "\"," + head + "}\n";
    const std::string tmp = path("status.json.tmp");
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    std::fwrite(js.data(), 1, js.size(), f);
    std::fflush(f);
    fsync(fileno(f));
    std::fclose(f);
    std::rename(tmp.c_str(), path("status.json").c_str());
}
static void write_status(bool force)
{
    static long long last_ms = 0;
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const long long now = ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
    std::lock_guard<std::mutex> lk(g_mx);
    if (!force && now - last_ms < 250) return;
    last_ms = now;
    write_status_locked();
}
static void log_line(const char *line)
{
    FILE *f = std::fopen(path("ampr.log").c_str(), "ab");
    if (!f) return;
    std::fprintf(f, "%s%s", line, (*line && line[std::strlen(line) - 1] == '\n') ? "" : "\n");
    std::fclose(f);
}
static void *heartbeat(void *)
{
    while (g_running.load()) {
        for (int i = 0; i < 20 && g_running.load(); ++i) usleep(100 * 1000);
        if (g_running.load()) write_status(true);
    }
    return nullptr;
}
static int cb_cancelled(void *) { return access(path("cancel").c_str(), F_OK) == 0 ? 1 : 0; }
static void cb_phase(void *, const char *ph)
{
    { std::lock_guard<std::mutex> lk(g_mx); g_st.phase = ph ? ph : ""; }
    write_status(true);
    std::string l = std::string("phase: ") + (ph ? ph : "");
    log_line(l.c_str());
}
static void cb_progress(void *, uint64_t done, uint64_t total)
{
    { std::lock_guard<std::mutex> lk(g_mx); g_st.done = done; g_st.total = total; }
    write_status(false);
}
static void cb_log(void *, const char *line) { if (line && *line) log_line(line); }
static void finish(const char *state, const std::string &msg)
{
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_st.state = state;
        g_st.msg = msg;
        write_status_locked();
    }
    std::string l = std::string("end: ") + state + " " + msg;
    log_line(l.c_str());
}

int main()
{
    if (const char *d = std::getenv("PPAMPR_DIR")) g_dir = d;
    ::mkdir("/data/ps_play", 0777);
    ::mkdir(g_dir.c_str(), 0777);
    std::string req;
    if (FILE *f = std::fopen(path("request.json").c_str(), "rb")) {
        char b[8192];
        const size_t n = std::fread(b, 1, sizeof b - 1, f);
        std::fclose(f);
        req.assign(b, n);
    }
    std::string id, src, out, runtime;
    if (req.empty() || !jstr(req, "id", id) || !jstr(req, "src", src) || !jstr(req, "out", out) || !jstr(req, "runtime", runtime)) {
        g_st.id = id;
        finish("failed", "ppampr: no valid request.json");
        return 1;
    }
    {   // one job at a time: another helper with a fresh heartbeat owns status.json
        std::string prev;
        if (FILE *f = std::fopen(path("status.json").c_str(), "rb")) {
            char b[2048];
            const size_t n = std::fread(b, 1, sizeof b - 1, f);
            std::fclose(f);
            prev.assign(b, n);
        }
        std::string st;
        if (!prev.empty() && jstr(prev, "state", st) && st == "running" && jint(prev, "pid", 0) != getpid() &&
            std::time(nullptr) - jint(prev, "hb", 0) < 10)
            return 0;
    }
    const int level = static_cast<int>(jint(req, "level", 7));
    const int verify = static_cast<int>(jint(req, "verify", 1));
    ::unlink(path("cancel").c_str());
    ::unlink(path("request.json").c_str());   // consumed: a second launch does nothing
    g_st.id = id;
    write_status(true);
    log_line(("start: " + src + " -> " + out).c_str());
    pthread_t hb;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    const bool hb_ok = pthread_create(&hb, &a, heartbeat, nullptr) == 0;
    pthread_attr_destroy(&a);

    char err[512] = "";
    uint64_t logical = 0, required = 0;
    { std::lock_guard<std::mutex> lk(g_mx); g_st.phase = "Measuring the game"; }
    write_status(true);
    if (ampr_backend_measure(src.c_str(), &logical, &required, err, sizeof err) != 0) {
        g_running = false;
        if (hb_ok) pthread_join(hb, nullptr);
        finish("failed", std::string("AMPR: ") + err);
        return 1;
    }
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_st.logical = logical; g_st.required = required; g_st.total = logical;
    }
    {   // free space where the new folder goes (the real libc here, unlike PS Play's statvfs stub)
        std::string parent = out.substr(0, out.find_last_of('/'));
        struct statvfs vf{};
        if (!parent.empty() && statvfs(parent.c_str(), &vf) == 0) {
            const unsigned long long freeb = static_cast<unsigned long long>(vf.f_bavail) * vf.f_frsize;
            if (freeb && freeb < required) {
                g_running = false;
                if (hb_ok) pthread_join(hb, nullptr);
                char m[200];
                std::snprintf(m, sizeof m, "Not enough space: needs %llu MB, free %llu MB", static_cast<unsigned long long>(required >> 20), freeb >> 20);
                finish("failed", m);
                return 1;
            }
        }
    }
    ampr_backend_callbacks cb{nullptr, &cb_cancelled, &cb_phase, &cb_progress, &cb_log};
    const int rc = ampr_backend_pack_game_options(src.c_str(), out.c_str(), level, runtime.c_str(), nullptr, verify, &cb, err, sizeof err);
    g_running = false;
    if (hb_ok) pthread_join(hb, nullptr);
    if (rc == 0) finish("done", verify ? "verified" : "verification skipped");
    else if (cb_cancelled(nullptr)) { ::unlink(path("cancel").c_str()); finish("cancelled", err[0] ? err : "cancelled"); }
    else finish("failed", err[0] ? err : "AMPR compression failed");
    return rc == 0 ? 0 : 1;
}
