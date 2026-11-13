#include <string>
#include <vector>
#include <algorithm>
// PS Play Native GL - Sistema di log diagnostico (v7.8). Vedi plog.hpp.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "psplay/plog.hpp"
#include <pthread.h>
#include <setjmp.h>

#include <atomic>
#include <cctype>
#include <mutex>
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>
#include <utility>

extern "C" void hui_heap_more(std::size_t *total_mb, std::size_t *big_mb, std::size_t *grow_failures); // v8.99
extern "C" void hui_heap_stats(std::size_t *live_bytes, std::size_t *peak_bytes,
                               std::size_t *blocks, std::size_t *failures);
extern "C" int hui_heap_arenas(void);
extern "C" std::size_t hui_heap_sys_fallback_count(void);

extern "C" int hui_heap_direct_count(void);                                      // v9.64 (app_heap.c)
extern "C" void hui_mem_budgets(std::size_t *flex_free, std::size_t *direct_total); // v9.64
// b83: "last library call" note + module map for crashes inside system libraries (WebKit). Written by wk_probe.c /
// matrix code BEFORE every call into libSceNKWebKit, printed by on_crash: a trap inside WebKit then names the call.
extern "C" {
char pp_crash_note[200] = "";
struct pp_crash_mod { char name[40]; std::uintptr_t lo, hi; };
pp_crash_mod pp_crash_mods[24];
int pp_crash_nmods = 0;
void pp_crash_altstack_here();
void pp_crash_set_note(const char *note);
void pp_crash_add_module(const char *name, std::uintptr_t lo, std::uintptr_t hi);
}

namespace psplay::log
{
namespace
{

constexpr std::size_t kRing = 2048;      // righe tenute in RAM (viewer + crash dump)
constexpr std::size_t kCrumbs = 256;     // breadcrumb anti-crash (v8.30: 64 -> 256)
constexpr std::size_t kCtxLen = 192;
constexpr off_t kMainRotate = 4 << 20;   // 4 MB -> YYYYMMDD.1.log
constexpr off_t kTagRotate = 512 << 10;  // 512 KB -> <tag>.old.log
constexpr off_t kErrRotate = 1 << 20;    // 1 MB -> errors.old.log
constexpr int kKeepDays = 7;

pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
Entry g_ring[kRing];
std::uint64_t g_seq = 0;            // ultima seq assegnata (sotto g_mtx)
std::uint64_t g_persisted_seq = 0;  // righe gia' su file (backlog pre-root)

char g_root[256] = "";
char g_logdir[300] = "";
char g_version[64] = "?";
int g_fd_main = -1;
char g_main_day[40] = "";
unsigned g_main_writes = 0;

std::atomic<int> g_level {static_cast<int>(Level::debug)};
std::atomic<bool> g_inited {false};
std::uint64_t g_t0_ms = 0;

struct Crumb
{
    std::uint64_t ms;
    char text[120];
};
Crumb g_crumbs[kCrumbs];
std::atomic<std::uint32_t> g_crumb_next {0};

char g_ctx[static_cast<int>(Ctx::count)][kCtxLen];

// contatori
std::atomic<std::uint64_t> c_lines {0}, c_warn {0}, c_err {0}, c_wstart {0}, c_wfail {0},
    c_stalls {0}, c_slow {0};
std::atomic<int> c_wactive {0}, c_markers {0};

// watchdog / frame pacing
std::atomic<std::uint64_t> g_hb_ms {0};
std::uint64_t g_last_frame_ms = 0;
std::atomic<unsigned long long> g_phase_us[2] = {{0}, {0}}; // v9.13: update, draw
std::uint64_t g_last_slow_log_ms = 0;
std::atomic<bool> g_wd_run {false};
int g_wd_stall_ms = 2500;

// crash
char g_crash_last[320] = "";
char g_crash_hist[320] = "";
std::uintptr_t g_image_base = 0;
std::uintptr_t g_text_end = 0; // limite superiore prudente (indirizzo in .rodata)
volatile sig_atomic_t g_in_crash = 0;
bool g_ps5_layout = false; // v7.39
const char kRodataAnchor[] = "psplay-rodata-anchor";

thread_local char t_name[16] = "";
// ---- v8.30: flight recorder ----
constexpr std::size_t kTrace = 4096;
struct TraceEv
{
    std::uint32_t ms;
    std::uint8_t tid;
    char phase; // '>' enter, '<' leave, '*' mark
    const char *name;
};
TraceEv g_trace[kTrace];
std::atomic<std::uint32_t> g_trace_next {0};
char g_tnames[64][16];
std::atomic<int> g_tcount {1}; // 0 = main
thread_local int t_tid = -1;
pthread_t g_main_pt; // v8.30/31: the thread that called log::init()
bool g_main_pt_set = false;
// v1.005 b39: the crumbs are ONE ring for every thread, so the watchdog's "ultimo crumb" was the last thing ANY thread did
// (a download's TLS handshake...) and not what blocked the main thread - the main thread's own last crumb is kept here
char g_main_crumb[120] = "-";
std::atomic<std::uint32_t> g_frame_mark {0};
thread_local std::uint64_t t_start_ms = 0;
thread_local std::uintptr_t t_stack_hi = 0; // limite alto noto dello stack del thread

// ------------------------------------------------------------------ utilita'

void copy_str(char *dst, std::size_t cap, const char *src)
{
    if (!cap)
        return;
    std::size_t i = 0;
    if (src)
        for (; i + 1 < cap && src[i]; ++i)
            dst[i] = src[i];
    dst[i] = 0;
}

std::int64_t wall_ms()
{
    timeval tv {};
    ::gettimeofday(&tv, nullptr);
    return static_cast<std::int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void sanitize(const char *in, char *out, std::size_t cap)
{
    std::size_t o = 0;
    for (const char *p = in ? in : ""; *p && o + 1 < cap; ++p)
    {
        char c = *p;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + 32);
        out[o++] = ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
                       ? c
                       : '_';
    }
    out[o] = 0;
    if (!o)
        copy_str(out, cap, "misc");
}

const char *base_name(const char *path)
{
    if (!path)
        return "";
    const char *b = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    return b;
}

void write_all(int fd, const char *data, std::size_t len)
{
    while (fd >= 0 && len > 0)
    {
        const ssize_t w = ::write(fd, data, len);
        if (w <= 0)
        {
            if (w < 0 && errno == EINTR)
                continue;
            return;
        }
        data += w;
        len -= static_cast<std::size_t>(w);
    }
}

int open_append(const char *path) { return ::open(path, O_WRONLY | O_CREAT | O_APPEND, 0666); }

off_t fd_size(int fd)
{
    struct stat st {};
    return ::fstat(fd, &st) == 0 ? st.st_size : 0;
}

// Appende a un file con rotazione semplice (path -> old_path).
void append_rotating(const char *path, const char *old_path, off_t limit, const char *data,
                     std::size_t len)
{
    int fd = open_append(path);
    if (fd < 0)
        return;
    if (fd_size(fd) > limit)
    {
        ::close(fd);
        ::rename(path, old_path);
        fd = open_append(path);
        if (fd < 0)
            return;
    }
    write_all(fd, data, len);
    ::close(fd);
}

void day_string(std::int64_t wms, char *out, std::size_t cap, char *hms, std::size_t hcap)
{
    const time_t s = static_cast<time_t>(wms / 1000);
    tm tmv {};
    ::localtime_r(&s, &tmv);
    if (out)
        std::snprintf(out, cap, "%04d%02d%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    if (hms)
        std::snprintf(hms, hcap, "%02d:%02d:%02d.%03d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                      static_cast<int>(wms % 1000));
}

// Sotto g_mtx: apre (o riapre al cambio giorno) il log principale.
void ensure_main_fd(std::int64_t wms)
{
    if (!g_logdir[0])
        return;
    char day[40];
    day_string(wms, day, sizeof(day), nullptr, 0);
    if (g_fd_main >= 0 && std::strcmp(day, g_main_day) == 0)
    {
        if ((++g_main_writes & 127u) == 0 && fd_size(g_fd_main) > kMainRotate)
        {
            char a[340], b[340];
            std::snprintf(a, sizeof(a), "%s/%s.log", g_logdir, day);
            std::snprintf(b, sizeof(b), "%s/%s.1.log", g_logdir, day);
            ::close(g_fd_main);
            ::rename(a, b);
            g_fd_main = open_append(a);
        }
        return;
    }
    if (g_fd_main >= 0)
        ::close(g_fd_main);
    copy_str(g_main_day, sizeof(g_main_day), day);
    char path[340];
    std::snprintf(path, sizeof(path), "%s/%s.log", g_logdir, day);
    g_fd_main = open_append(path);
}

// Sotto g_mtx: scrive una riga gia' formattata su tutti i sink.
void persist(Level level, const char *tag, const char *line, std::size_t len)
{
    if (!g_logdir[0])
        return;
    ensure_main_fd(wall_ms());
    write_all(g_fd_main, line, len);
    if (level >= Level::warn)
    {
        char a[340], b[340];
        std::snprintf(a, sizeof(a), "%s/errors.log", g_logdir);
        std::snprintf(b, sizeof(b), "%s/errors.old.log", g_logdir);
        append_rotating(a, b, kErrRotate, line, len);
    }
    if (level >= Level::debug)
    {
        char safe[40], a[360], b[360];
        sanitize(tag, safe, sizeof(safe));
        std::snprintf(a, sizeof(a), "%s/tags/%s.log", g_logdir, safe);
        std::snprintf(b, sizeof(b), "%s/tags/%s.old.log", g_logdir, safe);
        append_rotating(a, b, kTagRotate, line, len);
    }
}

std::size_t format_line(const Entry &e, const char *func, const char *file, int line,
                        const char *msg, char *out, std::size_t cap)
{
    char hms[24];
    day_string(e.wall_ms, nullptr, 0, hms, sizeof(hms));
    int n;
    if (func && *func)
        n = std::snprintf(out, cap, "%s +%llu.%03llu %c [%s] [%s] %s:%d  %s\n", hms,
                          static_cast<unsigned long long>(e.uptime_ms / 1000),
                          static_cast<unsigned long long>(e.uptime_ms % 1000),
                          level_char(e.level), e.thread, e.tag, func, line, msg);
    else
        n = std::snprintf(out, cap, "%s +%llu.%03llu %c [%s] [%s] %s\n", hms,
                          static_cast<unsigned long long>(e.uptime_ms / 1000),
                          static_cast<unsigned long long>(e.uptime_ms % 1000),
                          level_char(e.level), e.thread, e.tag, msg);
    (void)file;
    if (n < 0)
        return 0;
    if (static_cast<std::size_t>(n) >= cap)
    {
        out[cap - 2] = '\n';
        out[cap - 1] = 0;
        return cap - 1;
    }
    return static_cast<std::size_t>(n);
}

void prune_old_days()
{
    DIR *d = ::opendir(g_logdir);
    if (!d)
        return;
    std::vector<std::string> days;
    while (dirent *de = ::readdir(d))
    {
        const char *n = de->d_name;
        if (std::strlen(n) >= 12 && std::strncmp(n, "20", 2) == 0 &&
            std::strstr(n, ".log") != nullptr)
            days.emplace_back(n);
    }
    ::closedir(d);
    std::vector<std::string> uniq;
    for (const std::string &n : days)
    {
        const std::string day = n.substr(0, 8);
        bool seen = false;
        for (const std::string &u : uniq)
            seen = seen || u == day;
        if (!seen)
            uniq.push_back(day);
    }
    // ordine decrescente (stringhe YYYYMMDD)
    for (std::size_t i = 0; i < uniq.size(); ++i)
        for (std::size_t j = i + 1; j < uniq.size(); ++j)
            if (uniq[j] > uniq[i])
                std::swap(uniq[i], uniq[j]);
    for (std::size_t i = kKeepDays; i < uniq.size(); ++i)
        for (const std::string &n : days)
            if (n.compare(0, 8, uniq[i]) == 0)
                ::unlink((std::string(g_logdir) + "/" + n).c_str());
}

void ensure_thread_name()
{
    if (!t_name[0])
    {
        const unsigned long id =
            static_cast<unsigned long>(reinterpret_cast<std::uintptr_t>(&t_name) >> 12);
        std::snprintf(t_name, sizeof(t_name), "t%04lx", id & 0xffff);
    }
}

// ------------------------------------------------------------ crash handler
// Solo funzioni async-signal-safe: niente malloc, niente stdio.

struct SigWriter
{
    int fd[2] {-1, -1};
    char buf[512];
    std::size_t len = 0;

    void flush()
    {
        for (int f : fd)
            if (f >= 0)
                write_all(f, buf, len);
        len = 0;
    }
    void ch(char c)
    {
        if (len == sizeof(buf))
            flush();
        buf[len++] = c;
    }
    void s(const char *t)
    {
        for (; t && *t; ++t)
            ch(*t);
    }
    void sn(const char *t, std::size_t max)
    {
        for (std::size_t i = 0; t && i < max && t[i]; ++i)
            ch(t[i] == '\n' ? ' ' : t[i]);
    }
    void hex(std::uint64_t v)
    {
        s("0x");
        char tmp[16];
        int n = 0;
        do
        {
            tmp[n++] = "0123456789abcdef"[v & 15];
            v >>= 4;
        } while (v && n < 16);
        while (n)
            ch(tmp[--n]);
    }
    void dec(std::uint64_t v)
    {
        char tmp[24];
        int n = 0;
        do
        {
            tmp[n++] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v && n < 24);
        while (n)
            ch(tmp[--n]);
    }
    void nl() { ch('\n'); }
};

const char *sig_name(int sig)
{
    switch (sig)
    {
    case SIGSEGV:
        return "SIGSEGV (accesso memoria non valido)";
    case SIGBUS:
        return "SIGBUS (bus error / allineamento)";
    case SIGILL:
        return "SIGILL (istruzione illegale)";
    case SIGFPE:
        return "SIGFPE (divisione per zero / aritmetica)";
    case SIGABRT:
        return "SIGABRT (abort / assert)";
    case SIGTRAP: // b83: int3/ud2 of a RELEASE_ASSERT in a system library (WebKit/bmalloc) - was uncaught before b83
        return "SIGTRAP (trap: assert di una libreria di sistema, es. WebKit/bmalloc)";
    case SIGSYS:
        return "SIGSYS (syscall non permessa in questo processo)";
    case SIGQUIT:
        return "SIGQUIT (terminazione richiesta dal sistema)";
    default:
        return "segnale";
    }
}

bool in_text(std::uintptr_t a)
{
    // v8.10: the app is linked at a fixed address (base 0): the old "g_image_base &&" check
    // rejected every address and the backtrace was always empty
    return a > g_image_base + 0x1000 && a < g_text_end;
}

// Euristica: l'indirizzo e' preceduto da un'istruzione CALL?
bool looks_like_return(std::uintptr_t a)
{
    if (!in_text(a) || a < g_image_base + 8)
        return false;
    const auto *p = reinterpret_cast<const unsigned char *>(a);
    if (p[-5] == 0xE8)
        return true; // call rel32
    if (p[-2] == 0xFF && ((p[-1] >> 3) & 7) == 2)
        return true; // call *%reg
    if (p[-3] == 0xFF && ((p[-2] >> 3) & 7) == 2)
        return true; // call *disp8(%reg)
    if (p[-6] == 0xFF && ((p[-5] >> 3) & 7) == 2)
        return true; // call *disp32(%rip|reg)
    if (p[-7] == 0xFF && ((p[-6] >> 3) & 7) == 2)
        return true; // call *disp32(sib)
    return false;
}

// v8.75: crash guard - a code region (an emulator core) can catch its own crash on its own thread
extern "C" {
sigjmp_buf *volatile pp_guard_jmp = nullptr;
volatile int pp_guard_sig = 0;
void *volatile pp_guard_addr = nullptr;
pthread_t pp_guard_thread;
}
static char g_stderr_path[340]; // v9.99: the crash report copies stderr's last lines (abort / assert messages)
extern "C" volatile std::size_t hui_last_fail_size; // v9.96: runtime/app_heap.c
extern "C" volatile long long hui_last_fail_ms;
void on_crash(int sig, siginfo_t *si, void *ucv)
{
    if (pp_guard_jmp && sig != SIGABRT && pthread_equal(pthread_self(), pp_guard_thread))
    {
        sigjmp_buf *j = pp_guard_jmp;
        pp_guard_jmp = nullptr;
        pp_guard_sig = sig;
        pp_guard_addr = si ? si->si_addr : nullptr;
        siglongjmp(*j, 1);
    }
    if (g_in_crash)
        ::_exit(128 + sig);
    g_in_crash = 1;
    std::fflush(stderr); // v9.96: the abort/assert message is the first thing to save (stderr is buffered, see set_root)
    // un secondo fault dentro l'handler termina subito invece di ciclare
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS, SIGQUIT})
        ::signal(s, SIG_DFL);

    SigWriter w;
    w.fd[0] = g_crash_last[0] ? ::open(g_crash_last, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    w.fd[1] = g_crash_hist[0] ? open_append(g_crash_hist) : -1;
    if (w.fd[0] < 0 && w.fd[1] < 0)
        w.fd[0] = 2; // almeno su stderr

    std::uint64_t rip = 0, rsp = 0, rbp = 0;
    std::uint64_t regs[16] {};
    static const char *const kRegNames[16] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi",
                                              "r8",  "r9",  "r10", "r11", "r12", "r13",
                                              "r14", "r15", "rbp", "rsp"};
    if (ucv)
    {
        auto *uc = static_cast<ucontext_t *>(ucv);
#if defined(__linux__)
        const greg_t *g = uc->uc_mcontext.gregs;
        rip = static_cast<std::uint64_t>(g[REG_RIP]);
        rsp = static_cast<std::uint64_t>(g[REG_RSP]);
        rbp = static_cast<std::uint64_t>(g[REG_RBP]);
        const int idx[16] = {REG_RAX, REG_RBX, REG_RCX, REG_RDX, REG_RSI, REG_RDI,
                             REG_R8,  REG_R9,  REG_R10, REG_R11, REG_R12, REG_R13,
                             REG_R14, REG_R15, REG_RBP, REG_RSP};
        for (int i = 0; i < 16; ++i)
            regs[i] = static_cast<std::uint64_t>(g[idx[i]]);
#else
        const mcontext_t &m = uc->uc_mcontext;
        rip = static_cast<std::uint64_t>(m.mc_rip);
        rsp = static_cast<std::uint64_t>(m.mc_rsp);
        rbp = static_cast<std::uint64_t>(m.mc_rbp);
        const std::uint64_t v[16] = {
            static_cast<std::uint64_t>(m.mc_rax), static_cast<std::uint64_t>(m.mc_rbx),
            static_cast<std::uint64_t>(m.mc_rcx), static_cast<std::uint64_t>(m.mc_rdx),
            static_cast<std::uint64_t>(m.mc_rsi), static_cast<std::uint64_t>(m.mc_rdi),
            static_cast<std::uint64_t>(m.mc_r8),  static_cast<std::uint64_t>(m.mc_r9),
            static_cast<std::uint64_t>(m.mc_r10), static_cast<std::uint64_t>(m.mc_r11),
            static_cast<std::uint64_t>(m.mc_r12), static_cast<std::uint64_t>(m.mc_r13),
            static_cast<std::uint64_t>(m.mc_r14), static_cast<std::uint64_t>(m.mc_r15),
            static_cast<std::uint64_t>(m.mc_rbp), static_cast<std::uint64_t>(m.mc_rsp)};
        for (int i = 0; i < 16; ++i)
            regs[i] = v[i];
        // v7.39: sulla PS5 rip/cs/rflags/rsp/ss stanno 6 posizioni dopo lo schema FreeBSD
        // (indici 26-30 del contesto): li riconosco dai selettori di segmento (cs, ss piccoli)
        {
            const auto *q = reinterpret_cast<const std::uint64_t *>(&uc->uc_mcontext);
            if (q[27] != 0 && q[27] < 0x100 && q[30] != 0 && q[30] < 0x100 && (q[28] & 0x2) != 0)
            {
                rip = q[26];
                rsp = q[29];
                regs[15] = rsp;
                g_ps5_layout = true;
            }
        }
#endif
    }

    w.s("==================== CRASH ====================\n");
    w.s("app: ");
    w.s(g_version);
    w.nl();
    w.s("segnale: ");
    w.s(sig_name(sig));
    w.s(" [");
    w.dec(static_cast<std::uint64_t>(sig));
    w.s("] code ");
    w.dec(si ? static_cast<std::uint64_t>(static_cast<unsigned>(si->si_code)) : 0);
    w.nl();
    w.s("indirizzo fault: ");
    w.hex(si ? reinterpret_cast<std::uint64_t>(si->si_addr) : 0);
    if (si && reinterpret_cast<std::uintptr_t>(si->si_addr) < 4096)
        w.s("  <- puntatore NULL (o quasi) dereferenziato");
    w.nl();
    w.s("thread: ");
    w.sn(t_name[0] ? t_name : "?", sizeof(t_name));
    w.s("   uptime ms: ");
    w.dec(now_ms() - g_t0_ms);
    w.nl();
    timespec ts {};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    w.s("epoch: ");
    w.dec(static_cast<std::uint64_t>(ts.tv_sec));
    w.nl();
    w.s("image base: ");
    w.hex(g_image_base);
    w.s("   text<: ");
    w.hex(g_text_end);
    w.nl();
    // v7.16: contesto grezzo (ordine dei registri sulla PS5 da verificare)
    if (ucv)
    {
        const auto *q = reinterpret_cast<const std::uint64_t *>(&static_cast<ucontext_t *>(ucv)->uc_mcontext);
        w.s("mcontext grezzo:");
        for (int i = 0; i < 40; ++i)
        {
            w.s(i % 4 == 0 ? "\n  " : " ");
            w.dec(static_cast<std::uint64_t>(i));
            w.s("=");
            w.hex(q[i]);
        }
        w.nl();
    }
    w.s(g_ps5_layout ? "registri: schema PS5 (rip/rsp agli indici 26/29)\n" : "registri: schema FreeBSD\n");
    w.s("rip: ");
    w.hex(rip);
    if (in_text(rip))
    {
        w.s("   OFFSET ");
        w.hex(rip - g_image_base);
        w.s("   (llvm-addr2line -f -C -e <elf non strippato> <OFFSET>)");
    }
    w.nl();
    for (int i = 0; i < 16; ++i)
    {
        w.s(kRegNames[i]);
        w.s("=");
        w.hex(regs[i]);
        w.s((i % 4 == 3) ? "\n" : "  ");
    }

    w.s("\n-- contesto --\n");
    static const char *const kCtxNames[] = {"pagina", "media", "rete", "azione"};
    for (int i = 0; i < static_cast<int>(Ctx::count); ++i)
    {
        w.s(kCtxNames[i]);
        w.s(": ");
        w.sn(g_ctx[i], kCtxLen);
        w.nl();
    }
    if (pp_crash_note[0]) // b83: the library call in progress (WebKit)
    {
        w.s("libreria: ");
        w.sn(pp_crash_note, sizeof(pp_crash_note));
        w.nl();
    }
    { // b83: which module holds rip (system libraries loaded at run time are outside the app's text)
        bool found = false;
        for (int i = 0; i < pp_crash_nmods && i < 24; ++i)
            if (rip >= pp_crash_mods[i].lo && rip < pp_crash_mods[i].hi)
            {
                w.s("rip dentro: ");
                w.sn(pp_crash_mods[i].name, sizeof(pp_crash_mods[i].name));
                w.s(" +");
                w.hex(rip - pp_crash_mods[i].lo);
                w.nl();
                found = true;
            }
        if (!found && !in_text(rip) && rip)
            w.s("rip fuori dall'app e da ogni modulo registrato (libreria di sistema non mappata o trampolino)\n");
        if (pp_crash_nmods)
        {
            w.s("moduli registrati:\n");
            for (int i = 0; i < pp_crash_nmods && i < 24; ++i)
            {
                w.s("  ");
                w.sn(pp_crash_mods[i].name, sizeof(pp_crash_mods[i].name));
                w.s(" ");
                w.hex(pp_crash_mods[i].lo);
                w.s("-");
                w.hex(pp_crash_mods[i].hi);
                w.nl();
            }
        }
    }

    { // v9.96: a library that cannot get memory usually calls abort() - say so when it happened shortly before
        if (hui_last_fail_size)
        {
            w.s("memoria: ultima allocazione FALLITA ");
            w.dec(hui_last_fail_size);
            w.s(" byte, ");
            w.dec(static_cast<std::uint64_t>(now_ms() - hui_last_fail_ms));
            w.s(" ms prima del crash\n");
        }
    }

    if (g_stderr_path[0]) // v9.99: the last lines of stderr (an assert or abort says why there) - async-signal-safe calls only
    {
        const int fd = ::open(g_stderr_path, O_RDONLY);
        if (fd >= 0)
        {
            const off_t end = ::lseek(fd, 0, SEEK_END);
            static char tail[3072];
            const off_t from = end > static_cast<off_t>(sizeof(tail)) ? end - static_cast<off_t>(sizeof(tail)) : 0;
            ::lseek(fd, from, SEEK_SET);
            const ssize_t n = ::read(fd, tail, sizeof(tail));
            ::close(fd);
            if (n > 0)
            {
                w.s("\n-- stderr (ultime righe) --\n");
                for (ssize_t i = 0; i < n; ++i) { char c[2] = {tail[i], 0}; if (tail[i]) w.s(c); }
                w.nl();
            }
        }
    }
    w.s("\n-- backtrace (frame pointer) --\n");
    {
        std::uintptr_t fp = static_cast<std::uintptr_t>(rbp);
        const std::uintptr_t lo = static_cast<std::uintptr_t>(rsp);
        for (int i = 0; i < 32; ++i)
        {
            if (!fp || (fp & 7) || fp < lo || fp > lo + (8u << 20))
                break;
            const std::uintptr_t ret = reinterpret_cast<const std::uintptr_t *>(fp)[1];
            const std::uintptr_t next = reinterpret_cast<const std::uintptr_t *>(fp)[0];
            if (!in_text(ret))
                break;
            w.s("  #");
            w.dec(static_cast<std::uint64_t>(i));
            w.s(" OFFSET ");
            w.hex(ret - g_image_base);
            w.nl();
            if (next <= fp)
                break;
            fp = next;
        }
    }

    // v8.10: stack scan: values pointing into our code (likely callers), even when the
    // crash happened inside a system library and the frame-pointer walk stops at once
    w.s("\n-- stack scan --\n");
    {
        const std::uintptr_t lo = static_cast<std::uintptr_t>(rsp);
        std::uintptr_t hi = lo + 2048;
        if (t_stack_hi > lo && t_stack_hi < hi)
            hi = t_stack_hi;
        int shown = 0;
        if (lo && !(lo & 7))
            for (std::uintptr_t a = lo; a + 8 <= hi && shown < 24; a += 8)
            {
                const std::uintptr_t v = *reinterpret_cast<const std::uintptr_t *>(a);
                if (!in_text(v))
                    continue;
                w.s("  STACK ");
                w.hex(v - g_image_base);
                w.nl();
                ++shown;
            }
    }

    {
        // v8.30: flight recorder - scopes entered and never left, per thread (the crash path)
        const std::uint32_t n = g_trace_next.load();
        const std::uint32_t start = n > kTrace ? n - kTrace : 0;
        static const char *open_n[64][24];
        static std::uint32_t open_ms[64][24];
        static int depth[64];
        for (int t = 0; t < 64; ++t) depth[t] = 0;
        for (std::uint32_t i = start; i < n; ++i)
        {
            const TraceEv &e = g_trace[i % kTrace];
            const int t = e.tid < 64 ? e.tid : 63;
            if (e.phase == '>') { if (depth[t] < 24) { open_n[t][depth[t]] = e.name; open_ms[t][depth[t]] = e.ms; } ++depth[t]; }
            else if (e.phase == '<' && depth[t] > 0) --depth[t];
        }
        w.s("\n-- flight recorder: functions entered and not left (crash path) --\n");
        for (int t = 0; t < 64; ++t)
        {
            if (depth[t] <= 0) continue;
            w.s("  thread ");
            w.sn(g_tnames[t][0] ? g_tnames[t] : "?", sizeof(g_tnames[0]));
            w.s(":");
            w.nl();
            for (int d = 0; d < depth[t] && d < 24; ++d)
            {
                w.s("    +");
                w.dec(open_ms[t][d]);
                w.s("ms > ");
                w.s(open_n[t][d] ? open_n[t][d] : "?");
                w.nl();
            }
        }
        w.s("\n-- flight recorder: last events (ms thread phase function) --\n");
        const std::uint32_t from = n > 400 ? n - 400 : 0;
        for (std::uint32_t i = from > start ? from : start; i < n; ++i)
        {
            const TraceEv &e = g_trace[i % kTrace];
            w.s("  +");
            w.dec(e.ms);
            w.s(" ");
            w.sn(g_tnames[e.tid < 64 ? e.tid : 63][0] ? g_tnames[e.tid < 64 ? e.tid : 63] : "?", sizeof(g_tnames[0]));
            const char ph[4] = {' ', e.phase, ' ', 0};
            w.s(ph);
            w.s(e.name ? e.name : "?");
            w.nl();
        }
    }
    w.s("\n-- ultimi breadcrumb (vecchio -> recente) --\n");
    {
        const std::uint32_t n = g_crumb_next.load();
        const std::uint32_t start = n > kCrumbs ? n - kCrumbs : 0;
        for (std::uint32_t i = start; i < n; ++i)
        {
            const Crumb &c = g_crumbs[i % kCrumbs];
            w.s("  +");
            w.dec(c.ms);
            w.s("ms ");
            w.sn(c.text, sizeof(c.text));
            w.nl();
        }
    }

    w.s("\n-- ultime righe di log --\n");
    {
        const std::uint64_t last = g_seq;
        const std::uint64_t first = last > 80 ? last - 80 + 1 : 1;
        for (std::uint64_t s = first; s <= last && s > 0; ++s)
        {
            const Entry &e = g_ring[s % kRing];
            if (e.seq != s)
                continue;
            w.s("  +");
            w.dec(e.uptime_ms);
            w.s(" ");
            w.ch(level_char(e.level));
            w.s(" [");
            w.sn(e.thread, sizeof(e.thread));
            w.s("] [");
            w.sn(e.tag, sizeof(e.tag));
            w.s("] ");
            w.sn(e.text, sizeof(e.text));
            w.nl();
        }
    }
    w.flush();

    // Ultima sezione, la piu' rischiosa: scansione euristica dello stack.
    // Se fallisse, tutto quello sopra e' gia' su disco.
    w.s("\n-- stack scan (indirizzi di ritorno candidati) --\n");
    w.flush();
    if (rsp)
    {
        const auto *sp = reinterpret_cast<const std::uintptr_t *>(rsp);
        // mai oltre la cima nota dello stack del thread: leggere oltre = nuovo fault
        std::uintptr_t words = 64; // thread sconosciuto: solo 512 byte
        if (t_stack_hi > rsp)
            words = (t_stack_hi - rsp) / 8;
        if (words > 4096)
            words = 4096;
        int found = 0;
        for (std::uintptr_t i = 0; i < words && found < 40; ++i)
        {
            const std::uintptr_t v = sp[i];
            if (looks_like_return(v))
            {
                w.s("  sp+");
                w.dec(static_cast<std::uint64_t>(i) * 8);
                w.s(" OFFSET ");
                w.hex(v - g_image_base);
                w.nl();
                ++found;
                if ((found & 7) == 0)
                    w.flush();
            }
        }
    }
    w.s("================== FINE CRASH ==================\n\n");
    w.flush();
    for (int f : w.fd)
        if (f > 2)
            ::close(f);
    ::_exit(128 + sig);
}

void *watchdog_main(void *)
{
    thread_enter("watchdog");
    bool reported = false;
    std::uint64_t stall_start = 0;
    std::uint64_t last_stats = now_ms();
    while (g_wd_run.load())
    {
        timespec req {0, 250 * 1000 * 1000};
        ::nanosleep(&req, nullptr);
        { // v9.96: stderr.log once a second (a hard kill skips the crash handler's flush)
            static unsigned se_tick = 0;
            if (++se_tick % 4 == 0) std::fflush(stderr);
        }
        const std::uint64_t hb = g_hb_ms.load();
        const std::uint64_t now = now_ms();
        // v10.01: a gap > 8 s between heartbeats means the console slept (suspend-resume);
        // it is NOT a stall: the watchdog's poll also freezes during sleep, so "now-hb" is
        // wall-clock gap, not CPU time.  Reset the baseline so the next real stall is detected fresh.
        static std::uint64_t g_prev_hb = 0;
        if (hb != g_prev_hb) {
            if (g_prev_hb && hb > g_prev_hb + 8000) { reported = false; /* resume after sleep */ }
            g_prev_hb = hb;
        }
        if (hb && now > hb + static_cast<std::uint64_t>(g_wd_stall_ms))
        {
            if (!reported)
            {
                reported = true;
                stall_start = hb;
                c_stalls.fetch_add(1);
                char crumb_copy[120];
                const std::uint32_t n = g_crumb_next.load();
                copy_str(crumb_copy, sizeof(crumb_copy),
                         n ? g_crumbs[(n - 1) % kCrumbs].text : "-");
                char main_copy[120];
                copy_str(main_copy, sizeof(main_copy), g_main_crumb);
                writef(Level::warn, "watchdog", "", "", 0,
                       "MAIN THREAD BLOCCATO da %llu ms | pagina=%s | ultimo crumb (main)=%s | ultimo crumb (tutti)=%s | "
                       "azione=%s | rete=%s",
                       static_cast<unsigned long long>(now - hb), g_ctx[0], main_copy, crumb_copy,
                       g_ctx[3], g_ctx[2]);
                {
                    // v8.30: where the main thread is stuck (open scopes)
                    const std::uint32_t tn = g_trace_next.load();
                    const std::uint32_t ts = tn > kTrace ? tn - kTrace : 0;
                    const char *stk[32];
                    int dep = 0;
                    for (std::uint32_t i = ts; i < tn; ++i)
                    {
                        const TraceEv &e = g_trace[i % kTrace];
                        if (e.tid != 0) continue;
                        if (e.phase == '>') { if (dep < 32) stk[dep] = e.name; ++dep; }
                        else if (e.phase == '<' && dep > 0) --dep;
                    }
                    for (int d = 0; d < dep && d < 32; ++d)
                        writef(Level::warn, "watchdog", "", "", 0, "  stuck in: %*s%s", d * 2, "", stk[d] ? stk[d] : "?");
                }
            }
        }
        else if (reported && hb > stall_start)
        {
            reported = false;
            writef(Level::warn, "watchdog", "", "", 0, "main thread ripreso dopo %llu ms",
                   static_cast<unsigned long long>(hb - stall_start));
        }
        {   // v7.25: heap - avviso immediato se si amplia o se un'allocazione fallisce
            static int last_ar = 0;
            static std::size_t last_fail = 0, last_sys = 0;
            std::size_t live = 0, peak = 0, blocks = 0, fail = 0;
            hui_heap_stats(&live, &peak, &blocks, &fail);
            const int ar = hui_heap_arenas();
            const std::size_t sys = hui_heap_sys_fallback_count();
            if (ar > last_ar && last_ar > 0)
                writef(Level::warn, "heap", "", "", 0, "heap ampliato: %d aree (%d da memoria diretta) (in uso %zu MB, picco %zu MB)",
                       ar, hui_heap_direct_count(), live >> 20, peak >> 20);
            {   // v9.64: memory budgets once, at the first watchdog pass
                static bool told = false;
                if (!told)
                {
                    told = true;
                    std::size_t flex = 0, direct = 0;
                    hui_mem_budgets(&flex, &direct);
                    writef(Level::info, "heap", "", "", 0, "memoria: flessibile libera %zu MB, diretta totale %zu MB", flex >> 20, direct >> 20);
                }
            }
            // v9.32: an allocation served by the system heap is not a failure (the fallback works): warn at most once a
            // minute with the new count; an error only when an allocation really failed
            static unsigned long long last_sys_report = 0;
            const bool really_failed = fail != last_fail;
            if (really_failed || (sys != last_sys && now - last_sys_report >= 60000))
            {
                std::size_t total_mb = 0, big_mb = 0, grow_fail = 0; // v8.99
                hui_heap_more(&total_mb, &big_mb, &grow_fail);
                writef(really_failed ? Level::error : Level::warn, "heap", "", "", 0,
                       "MEMORIA: %zu allocazioni fallite, %zu servite dal heap di sistema (+%zu; in uso %zu MB, aree %d = %zu MB, "
                       "blocchi grandi %zu MB, ampliamenti falliti %zu)",
                       fail, sys, sys - last_sys, live >> 20, ar, total_mb, big_mb, grow_fail);
                last_sys_report = now;
                last_sys = sys;
            }
            last_ar = ar;
            last_fail = fail;
        }
        if (now - last_stats >= 60000)
        {
            last_stats = now;
            {
                std::size_t live = 0, peak = 0, blocks = 0, fail = 0;
                hui_heap_stats(&live, &peak, &blocks, &fail);
                writef(Level::debug, "heap", "", "", 0, "memoria: in uso %zu MB, picco %zu MB, blocchi %zu, aree %d, falliti %zu",
                       live >> 20, peak >> 20, blocks, hui_heap_arenas(), fail);
            }
            const Counters c = counters();
            writef(Level::debug, "stats", "", "", 0,
                   "righe=%llu warn=%llu err=%llu worker attivi=%d avviati=%llu falliti=%llu "
                   "stalli=%llu frame_lenti=%llu pagina=%s",
                   static_cast<unsigned long long>(c.lines),
                   static_cast<unsigned long long>(c.warnings),
                   static_cast<unsigned long long>(c.errors), c.workers_active,
                   static_cast<unsigned long long>(c.workers_started),
                   static_cast<unsigned long long>(c.workers_failed),
                   static_cast<unsigned long long>(c.stalls),
                   static_cast<unsigned long long>(c.slow_frames), g_ctx[0]);
        }
    }
    thread_exit();
    return nullptr;
}

void json_escape_into(std::string &out, const char *s, std::size_t max)
{
    for (std::size_t i = 0; i < max && s[i]; ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c)
        {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20)
            {
                char b[8];
                std::snprintf(b, sizeof(b), "\\u%04x", c);
                out += b;
            }
            else
                out += static_cast<char>(c);
        }
    }
}

bool safe_log_name(const char *n)
{
    if (!n || !*n || std::strstr(n, ".."))
        return false;
    const char *p = n;
    if (std::strncmp(p, "tags/", 5) == 0)
        p += 5;
    for (; *p; ++p)
    {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-'))
            return false;
    }
    return true;
}

} // namespace

// ================================================================ API pubblica

std::uint64_t now_ms()
{
    timespec ts {};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000u +
           static_cast<std::uint64_t>(ts.tv_nsec) / 1000000u;
}

const char *level_name(Level l)
{
    switch (l)
    {
    case Level::trace:
        return "trace";
    case Level::debug:
        return "debug";
    case Level::info:
        return "info";
    case Level::warn:
        return "warn";
    case Level::error:
        return "error";
    case Level::fatal:
        return "fatal";
    default:
        return "off";
    }
}

char level_char(Level l) { return "TDIWEF-"[static_cast<int>(l) < 7 ? static_cast<int>(l) : 6]; }

Level parse_level(const char *t)
{
    if (!t)
        return Level::info;
    while (*t == ' ' || *t == '\t')
        ++t;
    switch (*t | 0x20)
    {
    case 't':
        return Level::trace;
    case 'd':
        return Level::debug;
    case 'i':
        return Level::info;
    case 'w':
        return Level::warn;
    case 'e':
        return Level::error;
    case 'f':
        return Level::fatal;
    case 'o':
        return Level::off;
    default:
        return Level::info;
    }
}

const char *app_version() { return g_version; } // v8.10

void init(const char *app_version)
{
    g_main_pt = pthread_self(); // v8.31: the flight recorder recognises the main thread
    g_main_pt_set = true;
    if (g_inited.exchange(true))
        return;
    g_t0_ms = now_ms();
    copy_str(g_version, sizeof(g_version), app_version);
    copy_str(t_name, sizeof(t_name), "main");
    {
        volatile char probe = 0;
        t_stack_hi = reinterpret_cast<std::uintptr_t>(&probe);
    }
    Dl_info di {};
    if (::dladdr(reinterpret_cast<void *>(&on_crash), &di) && di.dli_fbase)
        g_image_base = reinterpret_cast<std::uintptr_t>(di.dli_fbase);
    g_text_end = reinterpret_cast<std::uintptr_t>(&kRodataAnchor[0]);
    if (g_text_end <= g_image_base)
        g_text_end = g_image_base + (64u << 20);
    for (auto &c : g_ctx)
        c[0] = 0;
    writef(Level::info, "boot", "", "", 0,
           "==================== SESSIONE %s ==================== build %s %s", g_version,
           __DATE__, __TIME__);
    writef(Level::info, "boot", "", "", 0, "image base %p, text< %p, pid %d",
           reinterpret_cast<void *>(g_image_base), reinterpret_cast<void *>(g_text_end),
           static_cast<int>(::getpid()));
}

void set_root(const std::string &data_root)
{
    if (data_root.empty())
        return;
    pthread_mutex_lock(&g_mtx);
    const bool changed = std::strcmp(g_root, data_root.c_str()) != 0;
    if (!changed)
    {
        pthread_mutex_unlock(&g_mtx);
        return;
    }
    copy_str(g_root, sizeof(g_root), data_root.c_str());
    std::snprintf(g_logdir, sizeof(g_logdir), "%s/logs", g_root);
    ::mkdir(g_root, 0755);
    ::mkdir(g_logdir, 0755);
    char tags[340];
    std::snprintf(tags, sizeof(tags), "%s/tags", g_logdir);
    ::mkdir(tags, 0755);
    std::snprintf(g_crash_last, sizeof(g_crash_last), "%s/crash_last.log", g_logdir);
    std::snprintf(g_crash_hist, sizeof(g_crash_hist), "%s/crash.log", g_logdir);
    { // v9.96: stderr always in a file - abort()/assert messages (GGML, GLib, QuickJS, libc) were lost since NetSurf
      // (which redirected it) is no longer started, and browser crashes arrived without their reason
        char se[340], sp[340];
        std::snprintf(se, sizeof(se), "%s/stderr.log", g_logdir);
        std::snprintf(sp, sizeof(sp), "%s/stderr.prev.log", g_logdir); // v9.99: the crashed session's stderr survives the next start
        ::rename(se, sp);
        std::snprintf(g_stderr_path, sizeof(g_stderr_path), "%s", se);
        if (std::freopen(se, "w", stderr) != nullptr)
            std::setvbuf(stderr, nullptr, _IOFBF, 64 * 1024); // flushed by the crash handler and once a second
    }
    if (g_fd_main >= 0)
        ::close(g_fd_main);
    g_fd_main = -1;
    g_main_day[0] = 0;

    // livello persistito
    char lvp[340];
    std::snprintf(lvp, sizeof(lvp), "%s/level.txt", g_logdir);
    if (FILE *f = std::fopen(lvp, "rb"))
    {
        char b[16] = {};
        if (std::fgets(b, sizeof(b), f))
            g_level.store(static_cast<int>(parse_level(b)));
        std::fclose(f);
    }

    // backlog: righe scritte prima che la root fosse nota
    const std::uint64_t last = g_seq;
    std::uint64_t from = g_persisted_seq + 1;
    if (last >= kRing && from + kRing <= last)
        from = last - kRing + 1;
    for (std::uint64_t s = from; s <= last && s > 0; ++s)
    {
        const Entry &e = g_ring[s % kRing];
        if (e.seq != s)
            continue;
        char line[512];
        const std::size_t n = format_line(e, nullptr, nullptr, 0, e.text, line, sizeof(line));
        persist(e.level, e.tag, line, n);
    }
    g_persisted_seq = last;
    pthread_mutex_unlock(&g_mtx);

    prune_old_days();
    writef(Level::info, "log", "", "", 0, "cartella log: %s (livello file: %s)", g_logdir,
           level_name(file_level()));
}

void install_crash_handler()
{
    struct sigaction sa {};
    sa.sa_sigaction = &on_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK; // b83: always on the alternate stack (see pp_crash_altstack_here)
    pp_crash_altstack_here();
    ::sigemptyset(&sa.sa_mask);
    // b83: SIGTRAP/SIGSYS/SIGQUIT added. A RELEASE_ASSERT inside a Sony system library (bmalloc/WTF in libSceNKWebKit)
    // ends in a trap instruction = SIGTRAP: with the default action the kernel core-dumps the whole process (~13 s for
    // PS Play's 500 MB) and kills it - no handler, no crash.log, no stderr. That is the "silent death ~15 s after the
    // first WebKit call" seen from b52 to b82. Now it is reported like any other crash, with the library note above.
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS, SIGQUIT})
        ::sigaction(s, &sa, nullptr);
    writef(Level::debug, "log", "", "", 0, "crash handler installato (altstack, +SIGTRAP/SIGSYS/SIGQUIT)");
}

void start_watchdog(int stall_ms)
{
    if (g_wd_run.exchange(true))
        return;
    g_wd_stall_ms = stall_ms > 500 ? stall_ms : 500;
    pthread_attr_t a;
    ::pthread_attr_init(&a);
    ::pthread_attr_setstacksize(&a, 128 * 1024);
    pthread_t th;
    if (::pthread_create(&th, &a, &watchdog_main, nullptr) == 0)
        ::pthread_detach(th);
    else
        g_wd_run.store(false);
    ::pthread_attr_destroy(&a);
}

void shutdown()
{
    g_wd_run.store(false);
    writef(Level::info, "boot", "", "", 0, "chiusura app (uptime %llu s)",
           static_cast<unsigned long long>((now_ms() - g_t0_ms) / 1000));
    pthread_mutex_lock(&g_mtx);
    if (g_fd_main >= 0)
        ::close(g_fd_main);
    g_fd_main = -1;
    pthread_mutex_unlock(&g_mtx);
}

void set_file_level(Level level)
{
    g_level.store(static_cast<int>(level));
    pthread_mutex_lock(&g_mtx);
    if (g_logdir[0])
    {
        char p[340];
        std::snprintf(p, sizeof(p), "%s/level.txt", g_logdir);
        if (FILE *f = std::fopen(p, "wb"))
        {
            std::fputs(level_name(level), f);
            std::fclose(f);
        }
    }
    pthread_mutex_unlock(&g_mtx);
    writef(Level::info, "log", "", "", 0, "livello log -> %s", level_name(level));
}

Level file_level() { return static_cast<Level>(g_level.load()); }

bool enabled(Level level)
{
    // warning ed errori non si possono spegnere: servono sempre
    return level >= Level::warn || static_cast<int>(level) >= g_level.load();
}

void vwritef(Level level, const char *tag, const char *func, const char *file, int line,
             const char *fmt, va_list ap)
{
    char stackbuf[1024];
    std::string big;
    const char *msg = stackbuf;
    va_list cp;
    va_copy(cp, ap);
    const int n = std::vsnprintf(stackbuf, sizeof(stackbuf), fmt ? fmt : "", cp);
    va_end(cp);
    if (n >= static_cast<int>(sizeof(stackbuf)))
    {
        const std::size_t cap = static_cast<std::size_t>(n < 16384 ? n : 16384) + 1;
        big.resize(cap);
        std::vsnprintf(&big[0], cap, fmt, ap);
        big.resize(cap - 1);
        msg = big.c_str();
    }
    write(level, tag, func, file, line, msg);
}

static std::atomic<bool> g_verbose{true};   // b100: Settings > Logs & support > Detailed logs
void set_verbose(bool on) { g_verbose = on; }
void writef(Level level, const char *tag, const char *func, const char *file, int line,
            const char *fmt, ...)
{
    if (level == Level::debug && !g_verbose.load(std::memory_order_relaxed)) return;
    va_list ap;
    va_start(ap, fmt);
    vwritef(level, tag, func, file, line, fmt, ap);
    va_end(ap);
}


// ---- v10.02: secrets never reach the logs --------------------------------------------------------------
// Every line goes through scrub(): the values of the keys / tokens / passwords saved by PS Play (config/ and
// services/ files, and those typed in a password field this session) become "***", as do URL credentials,
// query parameters such as token= or api_key=, Authorization values and JSON password / token fields.
namespace
{
std::mutex g_sec_mx;
std::vector<std::string> g_secrets;
bool g_sec_loaded = false;

bool sec_name(const std::string &k)
{
    std::string l;
    for (char c : k) l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *w : {"key", "token", "secret", "pass", "session", "sid", "mk", "access", "refresh", "verifier", "sk"})
        if (l.find(w) != std::string::npos) return true;
    return false;
}
void sec_add_locked(std::string v)
{
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
    if (v.size() < 6) return;
    if (std::find(g_secrets.begin(), g_secrets.end(), v) == g_secrets.end()) g_secrets.push_back(v);
}
void sec_scan_dir(const std::string &dir)
{
    DIR *d = ::opendir(dir.c_str());
    if (!d) return;
    while (dirent *e = ::readdir(d))
    {
        if (e->d_name[0] == '.') continue;
        const std::string name = e->d_name, path = dir + "/" + name;
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) continue;
        const bool raw = sec_name(name); // *.key, *.token: the whole content is the secret
        char ln[4096];
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string l = ln;
            const std::size_t eq = l.find('=');
            if (eq != std::string::npos && sec_name(l.substr(0, eq))) sec_add_locked(l.substr(eq + 1));
            else if (raw && eq == std::string::npos) sec_add_locked(l);
        }
        std::fclose(f);
    }
    ::closedir(d);
}
void sec_load_locked()
{
    if (g_sec_loaded) return;
    g_sec_loaded = true;
    for (const char *r : {"/data/ps_play", "/user/data/ps_play"})
    {
        sec_scan_dir(std::string(r) + "/config");
        sec_scan_dir(std::string(r) + "/services");
    }
    if (g_root[0])
    {
        sec_scan_dir(std::string(g_root) + "/config");
        sec_scan_dir(std::string(g_root) + "/services");
    }
}
// the value after "name=" (or "name: "), until a separator
void mask_after(std::string &s, const char *name, const char *stops, bool url_only = false)
{
    const std::size_t n = std::strlen(name);
    std::size_t pos = 0;
    while ((pos = s.find(name, pos)) != std::string::npos)
    {
        if (url_only && pos > 0 && s[pos - 1] != '?' && s[pos - 1] != '&') { pos += n; continue; } // a query parameter only
        const std::size_t v = pos + n;
        std::size_t e = s.find_first_of(stops, v);
        if (e == std::string::npos) e = s.size();
        if (e > v && s.compare(v, 3, "***") != 0) s.replace(v, e - v, "***");
        pos = v + 3;
    }
}
} // namespace

void add_secret(const std::string &value)
{
    std::lock_guard<std::mutex> lk(g_sec_mx);
    sec_load_locked();
    sec_add_locked(value);
}
void rescan_secrets()
{
    std::lock_guard<std::mutex> lk(g_sec_mx);
    g_sec_loaded = false;
    sec_load_locked();
}
std::string scrub(const std::string &in)
{
    std::string s = in;
    {
        std::lock_guard<std::mutex> lk(g_sec_mx);
        sec_load_locked();
        for (const std::string &v : g_secrets)
            for (std::size_t p = s.find(v); p != std::string::npos; p = s.find(v, p + 3)) s.replace(p, v.size(), "***");
    }
    // credentials inside URLs: scheme://user:pass@host
    for (std::size_t p = s.find("://"); p != std::string::npos; p = s.find("://", p + 3))
    {
        const std::size_t at = s.find('@', p + 3), end = s.find_first_of("/ \"'", p + 3);
        if (at != std::string::npos && (end == std::string::npos || at < end) && s.compare(p + 3, 3, "***") != 0)
            s.replace(p + 3, at - (p + 3), "***");
    }
    static const char *kParams[] = {"password=", "passwd=", "token=", "apikey=", "apiKey=", "api_key=", "secret=", "client_secret=",
                                    "access_token=", "refresh_token=", "auth_token=", "code_verifier=", "device_code=", "X-Plex-Token=", "session="};
    for (const char *k : kParams) mask_after(s, k, "& \"'\r\n,;)");
    static const char *kShort[] = {"pass=", "pwd=", "key=", "code=", "sid=", "_sid=", "sig=", "sk=", "uh=", "p=", "u="}; // URL parameters only
    for (const char *k : kShort) mask_after(s, k, "& \"'\r\n,;)", true);
    for (const char *h : {"Bearer ", "Basic ", "Token ", "X-Api-Key: ", "x-api-key: ", "X-Emby-Token: ", "simkl-api-key: "})
        mask_after(s, h, " \"'\r\n,;");
    for (const char *j : {"\"password\":\"", "\"access_token\":\"", "\"refresh_token\":\"", "\"token\":\"", "\"key\":\"", "\"secret\":\""})
        mask_after(s, j, "\"");
    return s;
}

void write(Level level, const char *tag, const char *func, const char *file, int line,
           const std::string &msg_in)
{
    if (!enabled(level))
        return;
    ensure_thread_name();
    if (!tag || !*tag)
        tag = "app";

    // messaggi multi-riga: una sola riga di log, separatori visibili
    const std::string clean = scrub(msg_in); // v10.02: no key, token or password in the logs
    std::string msg;
    msg.reserve(clean.size());
    for (char c : clean)
    {
        if (c == '\n')
            msg += " \xE2\x8F\x8E ";
        else if (c != '\r')
            msg += c;
    }

    Entry e;
    e.uptime_ms = now_ms() - g_t0_ms;
    e.wall_ms = wall_ms();
    e.level = level;
    copy_str(e.tag, sizeof(e.tag), tag);
    copy_str(e.thread, sizeof(e.thread), t_name);
    if (func && *func)
        std::snprintf(e.text, sizeof(e.text), "%s:%d  %s", func, line, msg.c_str());
    else
        copy_str(e.text, sizeof(e.text), msg.c_str());
    (void)file;

    std::string out;
    out.resize(msg.size() + 160);
    const std::size_t len =
        format_line(e, func, base_name(file), line, msg.c_str(), &out[0], out.size());

    c_lines.fetch_add(1);
    if (level == Level::warn)
        c_warn.fetch_add(1);
    else if (level >= Level::error)
        c_err.fetch_add(1);

    pthread_mutex_lock(&g_mtx);
    e.seq = ++g_seq;
    g_ring[e.seq % kRing] = e;
    if (g_logdir[0])
    {
        persist(level, tag, out.data(), len);
        g_persisted_seq = e.seq;
    }
    pthread_mutex_unlock(&g_mtx);

    if (level >= Level::info)
        write_all(1, out.data(), len); // stdout: visibile con il log server di elfldr/klog
}

void hexdump(Level level, const char *tag, const char *label, const void *data,
             std::size_t size, std::size_t max_bytes)
{
    if (!enabled(level) || !data)
        return;
    const auto *p = static_cast<const unsigned char *>(data);
    const std::size_t n = size < max_bytes ? size : max_bytes;
    std::string s;
    char b[8];
    for (std::size_t i = 0; i < n; ++i)
    {
        std::snprintf(b, sizeof(b), "%02x", p[i]);
        s += b;
        if ((i & 15) == 15)
            s += '\n';
        else if ((i & 3) == 3)
            s += ' ';
    }
    writef(level, tag, "", "", 0, "%s (%zu byte%s):\n%s", label ? label : "dump", size,
           n < size ? ", troncato" : "", s.c_str());
}

}

// b83: alternate signal stack. A stack overflow (WebKit's init on a small stack, deep recursion) delivers SIGSEGV on the
// overflowed stack: without an alternate stack the handler cannot run and the process just vanishes - no crash.log at
// all, which is exactly what every WebKit death looked like up to b82. sigaltstack is PER THREAD: the main thread gets
// one here, worker threads that call into system libraries call pp_crash_altstack_here().
extern "C" void pp_crash_altstack_here()
{
    stack_t cur {};
    if (::sigaltstack(nullptr, &cur) == 0 && !(cur.ss_flags & SS_DISABLE) && cur.ss_sp)
        return; // this thread already has one
    static constexpr std::size_t kAlt = 256 * 1024;
    void *mem = std::malloc(kAlt); // deliberately never freed: the thread may crash at any time
    if (!mem)
        return;
    stack_t ss {};
    ss.ss_sp = mem;
    ss.ss_size = kAlt;
    ::sigaltstack(&ss, nullptr);
}
extern "C" void pp_crash_set_note(const char *note)
{
    if (!note) { pp_crash_note[0] = 0; return; }
    std::size_t n = std::strlen(note);
    if (n >= sizeof(pp_crash_note)) n = sizeof(pp_crash_note) - 1;
    std::memcpy(pp_crash_note, note, n);
    pp_crash_note[n] = 0;
}
extern "C" void pp_crash_add_module(const char *name, std::uintptr_t lo, std::uintptr_t hi)
{
    if (pp_crash_nmods >= 24 || !name || hi <= lo)
        return;
    pp_crash_mod &m = pp_crash_mods[pp_crash_nmods];
    std::size_t n = std::strlen(name);
    if (n >= sizeof(m.name)) n = sizeof(m.name) - 1;
    std::memcpy(m.name, name, n);
    m.name[n] = 0;
    m.lo = lo; m.hi = hi;
    ++pp_crash_nmods;
}

// v7.53: marcatore richiamabile dal codice C (il motore dei download e' in C)
extern "C" void pp_crumb(const char *s) { psplay::log::crumb(s); }

namespace psplay::log
{

// ---- v8.30: flight recorder ----
static inline int trace_tid()
{
    if (t_tid < 0)
    {
        if (g_main_pt_set && pthread_equal(pthread_self(), g_main_pt))
        {
            t_tid = 0;
            if (!g_tnames[0][0]) copy_str(g_tnames[0], sizeof(g_tnames[0]), "main");
        }
        else // v8.31: an unnamed thread gets its own slot
        {
            const int id = g_tcount.fetch_add(1);
            t_tid = id < 64 ? id : 63;
            std::snprintf(g_tnames[t_tid], sizeof(g_tnames[0]), "thread-%d", id);
        }
    }
    return t_tid;
}
static inline void trace_push(char phase, const char *name)
{
    const std::uint32_t i = g_trace_next.fetch_add(1, std::memory_order_relaxed);
    TraceEv &e = g_trace[i % kTrace];
    e.ms = static_cast<std::uint32_t>(g_t0_ms ? now_ms() - g_t0_ms : 0);
    e.tid = static_cast<std::uint8_t>(trace_tid());
    e.phase = phase;
    e.name = name;
}
void trace_enter(const char *name) { trace_push('>', name); }
void trace_leave(const char *name) { trace_push('<', name); }
void trace_mark(const char *name)
{
    trace_push('*', name);
    if (name && trace_tid() == 0 && std::strcmp(name, "frame") == 0)
        g_frame_mark.store(g_trace_next.load() - 1);
}
// events of the frame that just ended, with durations, when it took too long
void trace_frame_report(unsigned frame_ms)
{
    // v9.26: the caller's dt is clamped to 50 ms - measure the real time since the previous frame instead
    static std::uint64_t prev_t = 0;
    const std::uint64_t now_t = now_ms();
    if (prev_t != 0 && now_t > prev_t && now_t - prev_t > frame_ms)
        frame_ms = static_cast<unsigned>(now_t - prev_t);
    prev_t = now_t;
    static std::uint32_t prev_mark = 0;
    const std::uint32_t cur = g_frame_mark.load();
    const std::uint32_t from = prev_mark;
    prev_mark = cur;
    if (frame_ms < 100 || cur <= from || cur - from > kTrace / 2) return;
    writef(Level::warn, "trace", "", "", 0, "slow frame: %u ms - what ran (main thread):", frame_ms);
    struct Open { const char *n; std::uint32_t ms; };
    Open st[48];
    int depth = 0, lines = 0;
    for (std::uint32_t i = from; i < cur && lines < 60; ++i)
    {
        const TraceEv &e = g_trace[i % kTrace];
        if (e.tid != 0 || !e.name) continue;
        if (e.phase == '>') { if (depth < 48) st[depth++] = {e.name, e.ms}; }
        else if (e.phase == '<')
        {
            if (depth > 0) --depth;
            const std::uint32_t took = depth >= 0 && st[depth].n == e.name ? e.ms - st[depth].ms : 0;
            if (took >= 5) { writef(Level::warn, "trace", "", "", 0, "  %*s%s  %u ms", depth * 2, "", e.name, took); ++lines; }
        }
    }
}

void crumb(const char *s)
{
    const std::uint32_t i = g_crumb_next.fetch_add(1);
    Crumb &c = g_crumbs[i % kCrumbs];
    c.ms = g_t0_ms ? now_ms() - g_t0_ms : 0;
    copy_str(c.text, sizeof(c.text), s ? s : "");
    if (g_main_pt_set && pthread_equal(pthread_self(), g_main_pt)) copy_str(g_main_crumb, sizeof(g_main_crumb), s ? s : "");
    if (enabled(Level::trace))
        writef(Level::trace, "crumb", "", "", 0, "%s", c.text);
}

void set_ctx(Ctx slot, const char *value)
{
    const int i = static_cast<int>(slot);
    if (i < 0 || i >= static_cast<int>(Ctx::count))
        return;
    copy_str(g_ctx[i], kCtxLen, value ? value : "");
}

void set_ctx(Ctx slot, const std::string &value) { set_ctx(slot, value.c_str()); }

int marker(const char *why)
{
    const int n = c_markers.fetch_add(1) + 1;
    char b[160];
    std::snprintf(b, sizeof(b), "MARKER #%d %s", n, why ? why : "");
    crumb(b);
    writef(Level::warn, "marker", "", "", 0,
           "==================== MARKER #%d: %s | pagina=%s ====================", n,
           why ? why : "", g_ctx[0]);
    return n;
}

void phase_add(int which, unsigned long long us)
{
    if (which == 0 || which == 1)
        g_phase_us[which].fetch_add(us);
}

void heartbeat()
{
    const std::uint64_t now = now_ms();
    g_hb_ms.store(now);
    if (g_last_frame_ms && now - g_t0_ms > 8000)
    {
        const std::uint64_t dt = now - g_last_frame_ms;
        if (dt >= 120)
        {
            c_slow.fetch_add(1);
            if (now - g_last_slow_log_ms >= 2000)
            {
                g_last_slow_log_ms = now;
                const unsigned long long lu = g_phase_us[0].load() / 1000ull, dr = g_phase_us[1].load() / 1000ull;
                const unsigned long long rest = dt > lu + dr ? dt - lu - dr : 0ull;
                writef(Level::warn, "frame", "", "", 0,
                       "frame lento: %llu ms (pagina=%s, azione=%s) [logica %llu ms, disegno %llu ms, GPU/sistema %llu ms]",
                       static_cast<unsigned long long>(dt), g_ctx[0], g_ctx[3], lu, dr, rest);
            }
        }
    }
    g_last_frame_ms = now;
    g_phase_us[0].store(0);
    g_phase_us[1].store(0);
}

// v1.005 b38: the "worker attivi" count went up at every thread_enter and down only on an explicit thread_exit, which
// almost no thread calls (build 36: 239 started, 34 exits logged -> "205 active"). A thread_local guard ends the count
// when the thread ends, so the figure is real again (and a real thread leak would show).
// b51: on this console the thread_local destructor does not always run for a detached thread that ends with a plain
// return (79 "avvio bck_resolve" with 0 "fine" in the logs: the "attivi" count climbed forever, which would hide a
// real leak). thread_enter now joins a per-thread cleanup via pthread_cleanup / a key so the count drops and a "fine"
// line is written whichever way the thread ends.
void thread_exit();
static pthread_key_t g_thread_key;
static pthread_once_t g_thread_key_once = PTHREAD_ONCE_INIT;
static void thread_key_dtor(void *v) { if (v) thread_exit(); }
static void make_thread_key(void) { pthread_key_create(&g_thread_key, thread_key_dtor); }
static thread_local struct ThreadCountGuard
{
    bool counted = false;
    ~ThreadCountGuard() { if (counted) { counted = false; c_wactive.fetch_sub(1); } }
} t_count_guard;
void thread_enter(const char *name)
{
    copy_str(t_name, sizeof(t_name), name && *name ? name : "worker");
    {
        // v8.30: a slot in the trace's thread table
        const int id = g_tcount.fetch_add(1);
        t_tid = id < 64 ? id : 63;
        copy_str(g_tnames[t_tid], sizeof(g_tnames[0]), t_name);
    }
    t_start_ms = now_ms();
    {
        volatile char probe = 0;
        t_stack_hi = reinterpret_cast<std::uintptr_t>(&probe);
    }
#if defined(PPLOG_ALTSTACK)
    {
        stack_t ss {};
        ss.ss_sp = std::malloc(64 * 1024);
        ss.ss_size = 64 * 1024;
        if (ss.ss_sp)
            ::sigaltstack(&ss, nullptr);
    }
#endif
    c_wstart.fetch_add(1);
    if (!t_count_guard.counted) { c_wactive.fetch_add(1); t_count_guard.counted = true; }
    pthread_once(&g_thread_key_once, make_thread_key);   // b51: its destructor runs when the thread ends, even detached
    pthread_setspecific(g_thread_key, (void *)1);
    writef(Level::debug, "thread", "", "", 0, "avvio %s (attivi %d)", t_name, c_wactive.load());
}

void thread_exit()
{
    static thread_local bool exited = false;
    if (exited) return;   // b51: the pthread-key destructor and an explicit call must not both log / decrement
    exited = true;
    pthread_setspecific(g_thread_key, nullptr);   // do not run the key destructor again
    if (t_count_guard.counted) { c_wactive.fetch_sub(1); t_count_guard.counted = false; }
    writef(Level::debug, "thread", "", "", 0, "fine %s dopo %llu ms (attivi %d)", t_name,
           static_cast<unsigned long long>(now_ms() - t_start_ms), c_wactive.load());
}

const char *thread_name()
{
    ensure_thread_name();
    return t_name;
}

void note_worker_failed(const char *name)
{
    c_wfail.fetch_add(1);
    writef(Level::error, "thread", "", "", 0, "pthread_create FALLITO per %s (errno %d)",
           name ? name : "?", errno);
}

Counters counters()
{
    Counters c;
    c.lines = c_lines.load();
    c.warnings = c_warn.load();
    c.errors = c_err.load();
    c.workers_started = c_wstart.load();
    c.workers_failed = c_wfail.load();
    c.workers_active = c_wactive.load();
    c.stalls = c_stalls.load();
    c.slow_frames = c_slow.load();
    c.markers = c_markers.load();
    return c;
}

std::uint64_t last_seq()
{
    pthread_mutex_lock(&g_mtx);
    const std::uint64_t s = g_seq;
    pthread_mutex_unlock(&g_mtx);
    return s;
}

std::size_t recent(std::vector<Entry> &out, std::size_t max, Level min_level,
                   std::uint64_t since_seq, const char *tag)
{
    out.clear();
    if (!max)
        return 0;
    pthread_mutex_lock(&g_mtx);
    const std::uint64_t last = g_seq;
    std::uint64_t first = last >= kRing ? last - kRing + 1 : 1;
    if (since_seq + 1 > first)
        first = since_seq + 1;
    // dal piu' recente all'indietro, poi si rovescia
    for (std::uint64_t s = last; s >= first && s > 0 && out.size() < max; --s)
    {
        const Entry &e = g_ring[s % kRing];
        if (e.seq != s || e.level < min_level)
            continue;
        if (tag && *tag && std::strncmp(e.tag, tag, sizeof(e.tag)) != 0)
            continue;
        out.push_back(e);
    }
    pthread_mutex_unlock(&g_mtx);
    for (std::size_t i = 0, j = out.size(); i + 1 < j; ++i, --j)
        std::swap(out[i], out[j - 1]);
    return out.size();
}

std::string json_since(std::uint64_t since_seq, std::size_t max, Level min_level,
                       const char *tag)
{
    std::vector<Entry> v;
    recent(v, max, min_level, since_seq, tag);
    const Counters c = counters();
    std::string j;
    j.reserve(v.size() * 200 + 256);
    char head[320];
    std::snprintf(head, sizeof(head),
                  "{\"ok\":true,\"seq\":%llu,\"level\":\"%s\",\"errors\":%llu,\"warnings\":%llu,"
                  "\"workers\":%d,\"stalls\":%llu,\"markers\":%d,\"lines\":[",
                  static_cast<unsigned long long>(last_seq()), level_name(file_level()),
                  static_cast<unsigned long long>(c.errors),
                  static_cast<unsigned long long>(c.warnings), c.workers_active,
                  static_cast<unsigned long long>(c.stalls), c.markers);
    j += head;
    bool first = true;
    for (const Entry &e : v)
    {
        char hms[24];
        day_string(e.wall_ms, nullptr, 0, hms, sizeof(hms));
        char b[96];
        std::snprintf(b, sizeof(b), "%s{\"s\":%llu,\"t\":\"%s\",\"l\":\"%c\",\"g\":\"",
                      first ? "" : ",", static_cast<unsigned long long>(e.seq), hms,
                      level_char(e.level));
        j += b;
        json_escape_into(j, e.tag, sizeof(e.tag));
        j += "\",\"h\":\"";
        json_escape_into(j, e.thread, sizeof(e.thread));
        j += "\",\"m\":\"";
        json_escape_into(j, e.text, sizeof(e.text));
        j += "\"}";
        first = false;
    }
    j += "]}";
    return j;
}

std::string dir()
{
    pthread_mutex_lock(&g_mtx);
    std::string d = g_logdir;
    pthread_mutex_unlock(&g_mtx);
    return d;
}

std::string files_json()
{
    const std::string d = dir();
    std::string j = "{\"ok\":true,\"dir\":\"";
    json_escape_into(j, d.c_str(), d.size());
    j += "\",\"files\":[";
    bool first = true;
    for (const char *sub : {"", "tags/"})
    {
        const std::string path = d + "/" + sub;
        DIR *dd = ::opendir(path.c_str());
        if (!dd)
            continue;
        while (dirent *de = ::readdir(dd))
        {
            if (de->d_name[0] == '.' || !std::strstr(de->d_name, ".log"))
                continue;
            struct stat st {};
            if (::stat((path + de->d_name).c_str(), &st) != 0 || S_ISDIR(st.st_mode))
                continue;
            char b[64];
            j += first ? "{\"n\":\"" : ",{\"n\":\"";
            j += sub;
            json_escape_into(j, de->d_name, sizeof(de->d_name));
            std::snprintf(b, sizeof(b), "\",\"b\":%lld}", static_cast<long long>(st.st_size));
            j += b;
            first = false;
        }
        ::closedir(dd);
    }
    j += "]}";
    return j;
}

std::string read_file(const char *name, std::size_t max_bytes)
{
    if (!safe_log_name(name))
        return std::string();
    const std::string path = dir() + "/" + name;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return std::string();
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    long from = 0;
    if (size > 0 && static_cast<std::size_t>(size) > max_bytes)
        from = size - static_cast<long>(max_bytes); // coda del file: la parte utile
    std::fseek(f, from, SEEK_SET);
    std::string out;
    out.resize(static_cast<std::size_t>(size - from > 0 ? size - from : 0));
    const std::size_t got = out.empty() ? 0 : std::fread(&out[0], 1, out.size(), f);
    out.resize(got);
    std::fclose(f);
    return out;
}

void clear_all()
{
    const std::string d = dir();
    if (d.empty())
        return;
    pthread_mutex_lock(&g_mtx);
    if (g_fd_main >= 0)
        ::close(g_fd_main);
    g_fd_main = -1;
    g_main_day[0] = 0;
    for (const char *sub : {"", "tags/"})
    {
        const std::string path = d + "/" + sub;
        if (DIR *dd = ::opendir(path.c_str()))
        {
            while (dirent *de = ::readdir(dd))
                if (de->d_name[0] != '.' && std::strstr(de->d_name, ".log"))
                    ::unlink((path + de->d_name).c_str());
            ::closedir(dd);
        }
    }
    pthread_mutex_unlock(&g_mtx);
    writef(Level::info, "log", "", "", 0, "log svuotati dall'utente");
}

Scope::Scope(const char *tag, const char *name, const char *file, int line, int warn_ms)
    : tag_(tag), name_(name), file_(file), line_(line), warn_ms_(warn_ms), t0_(now_ms())
{
    if (enabled(Level::trace))
        writef(Level::trace, tag_, name_, file_, line_, "-> inizio");
}

Scope::~Scope()
{
    const std::uint64_t dt = now_ms() - t0_;
    const bool main_thread = std::strcmp(thread_name(), "main") == 0;
    if (main_thread && dt >= static_cast<std::uint64_t>(warn_ms_))
        writef(Level::warn, tag_, name_, file_, line_,
               "<- %llu ms SUL MAIN THREAD (blocca la UI: spostare in un worker)",
               static_cast<unsigned long long>(dt));
    else
        writef(Level::debug, tag_, name_, file_, line_, "<- %llu ms",
               static_cast<unsigned long long>(dt));
}

} // namespace psplay::log

// ===================================================================
// Compatibilita' con il logcat dell'ELF (net/pp_log.h): i moduli C
// dell'ELF possono essere compilati nell'app nativa senza modifiche e
// finiscono nello stesso sistema di log.
// ===================================================================
extern "C"
{
using psplay::log::Level;

void pp_log_write(const char *page, const char *fn, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    psplay::log::vwritef(Level::info, page, fn, "elf", 0, fmt, ap);
    va_end(ap);
}

void pp_log_level(const char *page, const char *fn, char level, const char *fmt, ...)
{
    const char s[2] = {level, 0};
    const Level l = psplay::log::parse_level(s);
    if (!psplay::log::enabled(l))
        return;
    va_list ap;
    va_start(ap, fmt);
    psplay::log::vwritef(l, page, fn, "elf", 0, fmt, ap);
    va_end(ap);
}

void pp_log_fn_enter(const char *page, const char *fn)
{
    psplay::log::writef(Level::trace, page, fn, "elf", 0, "-> enter");
}

void pp_log_fn_exit(const char *page, const char *fn)
{
    psplay::log::writef(Level::trace, page, fn, "elf", 0, "<- exit");
}

void pp_log_screen(const char *from, const char *to)
{
    psplay::log::writef(Level::info, "ui", "", "", 0, "schermata %s -> %s", from ? from : "?",
                        to ? to : "?");
}

void pp_log_clear_all(void) { psplay::log::clear_all(); }
}


// ---- v8.10: crash symbolization on the next start --------------------------------------
namespace psplay
{
namespace log
{
namespace
{
// collects hex addresses after "rip: 0x", "OFFSET 0x" and "STACK 0x"
void crash_addrs(const std::string &txt, std::vector<std::uint64_t> &out)
{
    for (const char *key : {"rip: 0x", "OFFSET 0x", "STACK 0x"})
    {
        std::size_t at = 0;
        while ((at = txt.find(key, at)) != std::string::npos)
        {
            at += std::strlen(key);
            const std::uint64_t v = std::strtoull(txt.c_str() + at, nullptr, 16);
            if (v && std::find(out.begin(), out.end(), v) == out.end())
                out.push_back(v);
        }
    }
}
} // namespace


// ---- v8.31: crash history summary ----
namespace
{
struct CrashRec
{
    std::string when, version, sig, thread, page, action, where;
};
std::string field_after(const std::string &blk, const char *key)
{
    const std::size_t a = blk.find(key);
    if (a == std::string::npos) return "";
    const std::size_t b = blk.find('\n', a);
    std::string v = blk.substr(a + std::strlen(key), b == std::string::npos ? std::string::npos : b - a - std::strlen(key));
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
    while (!v.empty() && v.front() == ' ') v.erase(0, 1);
    return v;
}
void parse_crashes(const std::string &txt, std::vector<CrashRec> &out)
{
    static const char kHead[] = "==================== CRASH ====================";
    std::size_t at = txt.find(kHead);
    while (at != std::string::npos)
    {
        const std::size_t next = txt.find(kHead, at + 10);
        const std::string blk = txt.substr(at, next == std::string::npos ? std::string::npos : next - at);
        at = next;
        CrashRec r;
        r.version = field_after(blk, "app: ");
        r.sig = field_after(blk, "segnale: ");
        const std::size_t paren = r.sig.find(" (");
        if (paren != std::string::npos) r.sig.erase(paren);
        r.thread = field_after(blk, "thread: ");
        const std::size_t sp = r.thread.find(' ');
        if (sp != std::string::npos) r.thread.erase(sp);
        r.page = field_after(blk, "pagina: ");
        r.action = field_after(blk, "azione: ");
        const std::string ep = field_after(blk, "epoch: ");
        if (!ep.empty())
        {
            const std::time_t t = static_cast<std::time_t>(std::atoll(ep.c_str()));
            std::tm lt {};
            localtime_r(&t, &lt);
            char b[32];
            std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &lt);
            r.when = b;
        }
        // where: innermost open scope of the crashing thread (flight recorder, v8.30+)
        const std::size_t fr = blk.find("functions entered and not left");
        if (fr != std::string::npos)
        {
            const std::string want = "  thread " + r.thread + ":";
            std::size_t th = blk.find(want, fr);
            if (th == std::string::npos) th = blk.find("  thread ", fr);
            if (th != std::string::npos)
            {
                std::size_t ln = blk.find('\n', th);
                while (ln != std::string::npos && blk.compare(ln + 1, 4, "    ") == 0)
                {
                    const std::size_t e = blk.find('\n', ln + 1);
                    const std::string row = blk.substr(ln + 1, e == std::string::npos ? std::string::npos : e - ln - 1);
                    const std::size_t gt = row.find("> ");
                    if (gt != std::string::npos) r.where = row.substr(gt + 2);
                    ln = e;
                }
            }
        }
        if (r.where.empty()) // otherwise the first named function (added at the next start)
        {
            const std::size_t fn = blk.find("-- functions");
            if (fn != std::string::npos)
            {
                const std::size_t l1 = blk.find('\n', fn);
                if (l1 != std::string::npos)
                {
                    const std::size_t l2 = blk.find('\n', l1 + 1);
                    std::string row = blk.substr(l1 + 1, l2 == std::string::npos ? std::string::npos : l2 - l1 - 1);
                    const std::size_t two = row.find("  ", 4);
                    if (two != std::string::npos) row = row.substr(two + 2);
                    if (row.size() > 90) row.resize(90);
                    r.where = row;
                }
            }
        }
        if (r.where.empty()) // v8.31: same instruction address = same place
        {
            const std::string rip = field_after(blk, "rip: ");
            r.where = rip.empty() ? "(unknown)" : "rip " + rip.substr(0, rip.find(' '));
        }
        out.push_back(r);
    }
}
std::string slurp(const char *path)
{
    std::string s;
    if (FILE *f = std::fopen(path, "rb"))
    {
        char b[65536];
        std::size_t n;
        while ((n = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
        std::fclose(f);
    }
    return s;
}
} // namespace

void write_crash_summary()
{
    if (!g_logdir[0]) return;
    char hist[360], old[360], sum[360];
    std::snprintf(hist, sizeof(hist), "%s/crash.log", g_logdir);
    std::snprintf(old, sizeof(old), "%s/crash.old.log", g_logdir);
    std::snprintf(sum, sizeof(sum), "%s/crash_summary.txt", g_logdir);
    struct stat st {};
    if (::stat(hist, &st) == 0 && st.st_size > (8 << 20)) // keep the history readable
    {
        ::remove(old);
        ::rename(hist, old);
    }
    std::vector<CrashRec> all;
    parse_crashes(slurp(old), all);
    parse_crashes(slurp(hist), all);
    // group by cause: signal + thread + where
    std::vector<std::pair<std::string, std::vector<std::size_t>>> groups;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const std::string key = all[i].sig + " | thread " + all[i].thread + " | in " + all[i].where;
        std::size_t g = 0;
        while (g < groups.size() && groups[g].first != key) ++g;
        if (g == groups.size()) groups.push_back({key, {}});
        groups[g].second.push_back(i);
    }
    std::sort(groups.begin(), groups.end(), [](const auto &a, const auto &b) { return a.second.size() > b.second.size(); });
    FILE *f = std::fopen(sum, "wb");
    if (!f) return;
    std::fprintf(f, "PS Play crash summary - %zu crashes, %zu different causes\n\n", all.size(), groups.size());
    std::fprintf(f, "== Grouped by cause (most frequent first) ==\n");
    for (const auto &g : groups)
    {
        std::string versions, pages;
        for (std::size_t i : g.second)
        {
            const std::string v = all[i].version.substr(all[i].version.rfind(' ') + 1);
            if (versions.find(v) == std::string::npos) versions += (versions.empty() ? "" : ", ") + v;
            if (!all[i].page.empty() && pages.find(all[i].page) == std::string::npos) pages += (pages.empty() ? "" : ", ") + all[i].page;
        }
        const CrashRec &last = all[g.second.back()];
        std::fprintf(f, "[%zux] %s\n      versions: %s | pages: %s | last: %s | last action: %s\n",
                     g.second.size(), g.first.c_str(), versions.c_str(), pages.c_str(), last.when.c_str(), last.action.c_str());
    }
    std::fprintf(f, "\n== Every crash, oldest first ==\n");
    for (std::size_t i = 0; i < all.size(); ++i)
        std::fprintf(f, "#%-3zu %s  %-28s %-8s thread %-12s page %-10s action %-22s in %s\n", i + 1, all[i].when.c_str(),
                     all[i].version.c_str(), all[i].sig.c_str(), all[i].thread.c_str(), all[i].page.c_str(),
                     all[i].action.c_str(), all[i].where.c_str());
    std::fclose(f);
    writef(Level::info, "crash", "", "", 0, "crash history: %zu crashes, %zu causes -> crash_summary.txt", all.size(), groups.size());
}

void symbolize_last_crash(const char *symfile)
{
    if (!g_crash_last[0])
        return;
    std::string txt;
    if (FILE *f = std::fopen(g_crash_last, "rb"))
    {
        char b[8192];
        std::size_t r;
        while ((r = std::fread(b, 1, sizeof(b), f)) > 0)
            txt.append(b, r);
        std::fclose(f);
    }
    if (txt.empty() || txt.find("-- functions --") != std::string::npos)
        return; // nothing to do, or already done
    std::vector<std::uint64_t> addrs;
    crash_addrs(txt, addrs);
    if (addrs.empty())
        return;
    // one pass over the sorted symbol file: for each address keep the closest symbol below it
    std::vector<std::uint64_t> best_at(addrs.size(), 0);
    std::vector<std::string> best_name(addrs.size());
    // v8.29: open()/read() - fopen() cannot read /app0 on the PS5
    std::string symtxt;
    {
        const int sfd = ::open(symfile, O_RDONLY);
        if (sfd < 0)
            return;
        char rb[65536];
        ssize_t rr;
        while ((rr = ::read(sfd, rb, sizeof(rb))) > 0) symtxt.append(rb, static_cast<std::size_t>(rr));
        ::close(sfd);
    }
    char line[512];
    std::size_t sym_at = 0;
    auto next_line = [&]() -> bool {
        if (sym_at >= symtxt.size()) return false;
        std::size_t e = symtxt.find('\n', sym_at);
        if (e == std::string::npos) e = symtxt.size();
        const std::size_t n = std::min<std::size_t>(e - sym_at, sizeof(line) - 1);
        std::memcpy(line, symtxt.data() + sym_at, n);
        line[n] = 0;
        sym_at = e + 1;
        return true;
    };
    while (next_line())
    {
        char *sp = std::strchr(line, ' ');
        if (!sp)
            continue;
        const std::uint64_t a = std::strtoull(line, nullptr, 16);
        for (std::size_t i = 0; i < addrs.size(); ++i)
            if (a <= addrs[i] && a >= best_at[i])
            {
                best_at[i] = a;
                best_name[i].assign(sp + 1);
                while (!best_name[i].empty() && (best_name[i].back() == '\n' || best_name[i].back() == '\r'))
                    best_name[i].pop_back();
            }
    }
    // (symbols read from memory)
    std::string sec = "\n-- functions --\n";
    for (std::size_t i = 0; i < addrs.size(); ++i)
    {
        char row[700];
        if (addrs[i] >= 0x800000000ULL)
            std::snprintf(row, sizeof(row), "  0x%llx  (system library)\n", (unsigned long long)addrs[i]);
        else if (best_name[i].empty())
            std::snprintf(row, sizeof(row), "  0x%llx  ?\n", (unsigned long long)addrs[i]);
        else
            std::snprintf(row, sizeof(row), "  0x%llx  %s +0x%llx\n", (unsigned long long)addrs[i],
                          best_name[i].c_str(), (unsigned long long)(addrs[i] - best_at[i]));
        sec += row;
    }
    if (g_crash_hist[0]) // v8.31: the history gets the same names, after this crash's report
        if (FILE *hf = std::fopen(g_crash_hist, "ab"))
        {
            std::fputs("\n-- functions (added at the next start) --\n", hf);
            for (std::size_t k = 0; k < addrs.size(); ++k)
                if (!best_name[k].empty())
                    std::fprintf(hf, "  0x%llx  %s\n", static_cast<unsigned long long>(addrs[k]), best_name[k].c_str());
            std::fclose(hf);
        }
    if (FILE *f = std::fopen(g_crash_last, "ab"))
    {
        std::fwrite(sec.data(), 1, sec.size(), f);
        std::fclose(f);
    }
}
} // namespace log
} // namespace psplay
