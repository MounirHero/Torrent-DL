# v8.30 (a): flight recorder in the log module
#  - Trace ring: 4096 events {ms, thread, phase, name}. PP_TRACE("name") records enter/leave of a
#    scope; trace_mark(literal) records a single point. No text is copied (the name is a pointer to
#    a string literal), so it costs almost nothing and is safe to read from the crash handler.
#  - Thread names in a global table (64 slots), filled by thread_enter(); the main thread is "main".
#  - Crash log: the last 400 events and, per thread, the scopes entered and never left = the chain
#    of functions the crash happened in, even when the stack itself is destroyed.
#  - Watchdog: when the main thread is blocked it also logs the open scopes of the main thread.
#  - Slow frame report: trace_frame_report(ms) logs the events of the last frame with durations.
#  - Breadcrumbs (copied text): 64 -> 256.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/plog.hpp')
h = rep(h, '''void crumb(const char *s);                 // breadcrumb (ring 64)''', '''void crumb(const char *s);                 // breadcrumb (ring 256)
// ---- v8.30: flight recorder (names must be string literals) ----
void trace_enter(const char *name);
void trace_leave(const char *name);
void trace_mark(const char *name);
void trace_frame_report(unsigned frame_ms); // logs the last frame's events when it was slow
struct TraceScope
{
    const char *n;
    explicit TraceScope(const char *name) : n(name) { trace_enter(name); }
    ~TraceScope() { trace_leave(n); }
    TraceScope(const TraceScope &) = delete;
    TraceScope &operator=(const TraceScope &) = delete;
};''')
save('src/psplay/plog.hpp', h)
# macro visible to every user of plog.hpp
h = load('src/psplay/plog.hpp')
h = rep(h, '''struct TraceScope
{''', '''#define PP_TRACE_CAT2(a, b) a##b
#define PP_TRACE_CAT(a, b) PP_TRACE_CAT2(a, b)
#define PP_TRACE(name) ::psplay::log::TraceScope PP_TRACE_CAT(pp_trace_, __LINE__)(name)
struct TraceScope
{''')
save('src/psplay/plog.hpp', h)

p = load('src/psplay/plog.cpp')
p = rep(p, 'constexpr std::size_t kCrumbs = 64;      // breadcrumb anti-crash', 'constexpr std::size_t kCrumbs = 256;     // breadcrumb anti-crash (v8.30: 64 -> 256)')
p = rep(p, '''thread_local char t_name[16] = "";''', '''thread_local char t_name[16] = "";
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
std::atomic<std::uint32_t> g_frame_mark {0};''')
p = rep(p, '''void thread_enter(const char *name)
{
    copy_str(t_name, sizeof(t_name), name && *name ? name : "worker");''', '''void thread_enter(const char *name)
{
    copy_str(t_name, sizeof(t_name), name && *name ? name : "worker");
    {
        // v8.30: a slot in the trace's thread table
        const int id = g_tcount.fetch_add(1);
        t_tid = id < 64 ? id : 63;
        copy_str(g_tnames[t_tid], sizeof(g_tnames[0]), t_name);
    }''')
impl = r'''
// ---- v8.30: flight recorder ----
static inline int trace_tid()
{
    if (t_tid < 0)
    {
        t_tid = 0; // first event from a thread without thread_enter: the main thread
        if (!g_tnames[0][0]) copy_str(g_tnames[0], sizeof(g_tnames[0]), "main");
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
'''
p = rep(p, '''void crumb(const char *s)
{''', impl + '''
void crumb(const char *s)
{''')
# crash dump: open scopes per thread + last events
p = rep(p, '''    w.s("\\n-- ultimi breadcrumb (vecchio -> recente) --\\n");''', '''    {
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
        w.s("\\n-- flight recorder: functions entered and not left (crash path) --\\n");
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
        w.s("\\n-- flight recorder: last events (ms thread phase function) --\\n");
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
    w.s("\\n-- ultimi breadcrumb (vecchio -> recente) --\\n");''')
# watchdog: open scopes of the main thread
p = rep(p, '''                       "MAIN THREAD BLOCCATO da %llu ms | pagina=%s | ultimo crumb=%s | "
                       "azione=%s | rete=%s",
                       static_cast<unsigned long long>(now - hb), g_ctx[0], crumb_copy,
                       g_ctx[3], g_ctx[2]);''', '''                       "MAIN THREAD BLOCCATO da %llu ms | pagina=%s | ultimo crumb=%s | "
                       "azione=%s | rete=%s",
                       static_cast<unsigned long long>(now - hb), g_ctx[0], crumb_copy,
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
                }''')
save('src/psplay/plog.cpp', p)
print('patch_v830_a_flight_recorder: ok')
