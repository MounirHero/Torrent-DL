# v9.13 (d): the "frame lento" warning says WHERE the time went: logic (update), drawing (draw) and GPU/system (the
#  rest: submit, present, other threads competing). v9.12 console log: 123 slow frames (~300 ms every ~6 s, every
#  page) after the browser failed to start, 0 before; 2 in a session without the browser. The cause could not be
#  pinned from the log alone - this makes the next log say it.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/plog.hpp')
h = rep(h, '#include <cstdint>\n', '#include <chrono>\n#include <cstdint>\n')
h = rep(h, 'void heartbeat();', '''void heartbeat();
// v9.13: time spent in the main thread's update (0) and draw (1) since the last heartbeat, for the slow-frame warning
void phase_add(int which, unsigned long long us);
struct PhaseScope
{
    int which;
    std::chrono::steady_clock::time_point t0;
    explicit PhaseScope(int w) : which(w), t0(std::chrono::steady_clock::now()) {}
    ~PhaseScope()
    {
        phase_add(which, static_cast<unsigned long long>(
                             std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count()));
    }
    PhaseScope(const PhaseScope &) = delete;
    PhaseScope &operator=(const PhaseScope &) = delete;
};''')
save('src/psplay/plog.hpp', h)
c = load('src/psplay/plog.cpp')
c = rep(c, 'std::uint64_t g_last_frame_ms = 0;', '''std::uint64_t g_last_frame_ms = 0;
std::atomic<unsigned long long> g_phase_us[2] = {{0}, {0}}; // v9.13: update, draw''')
c = rep(c, '''void heartbeat()
{''', '''void phase_add(int which, unsigned long long us)
{
    if (which == 0 || which == 1)
        g_phase_us[which].fetch_add(us);
}

void heartbeat()
{''')
c = rep(c, '''                writef(Level::warn, "frame", "", "", 0,
                       "frame lento: %llu ms (pagina=%s, azione=%s)",
                       static_cast<unsigned long long>(dt), g_ctx[0], g_ctx[3]);''', '''                const unsigned long long lu = g_phase_us[0].load() / 1000ull, dr = g_phase_us[1].load() / 1000ull;
                const unsigned long long rest = dt > lu + dr ? dt - lu - dr : 0ull;
                writef(Level::warn, "frame", "", "", 0,
                       "frame lento: %llu ms (pagina=%s, azione=%s) [logica %llu ms, disegno %llu ms, GPU/sistema %llu ms]",
                       static_cast<unsigned long long>(dt), g_ctx[0], g_ctx[3], lu, dr, rest);''')
c = rep(c, '''    g_last_frame_ms = now;''', '''    g_last_frame_ms = now;
    g_phase_us[0].store(0);
    g_phase_us[1].store(0);''')
save('src/psplay/plog.cpp', c)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''        PP_TRACE("PsPlay::update"); // v8.30: flight recorder
        const InputFrame input = merge_pad(input_raw);''', '''        PP_TRACE("PsPlay::update"); // v8.30: flight recorder
        const psplay::log::PhaseScope phase_scope(0); // v9.13: timing for the slow-frame warning
        const InputFrame input = merge_pad(input_raw);''')
p = rep(p, '''        PP_TRACE("PsPlay::draw"); // v8.30: flight recorder
        // v7.90''', '''        PP_TRACE("PsPlay::draw"); // v8.30: flight recorder
        const psplay::log::PhaseScope phase_scope(1); // v9.13: timing for the slow-frame warning
        // v7.90''')
save('src/concepts/psplay.cpp', p)
print('patch_v913_d_frame_phases: ok')
