# v8.31 (b): every thread named, recorder attribution fixed, better grouping of old crashes
#  - Mistake of mine in v8.30: the flight recorder gave every thread without thread_enter() the id
#    of the main thread, so a worker's steps would have polluted the main thread's crash path. The
#    main thread is now recognised by its pthread id (taken in log::init on the main thread); other
#    unnamed threads get their own slot, "thread-N".
#  - The 16 std::thread workers added in v8.05-v8.29 now call thread_enter() with the name of the
#    function that starts them, so crash reports and the flight recorder name them (the v8.27
#    SIGILL crashes came from a thread shown as "?"). Note: the alternate signal stack in
#    thread_enter() is behind PPLOG_ALTSTACK, which is off; it is left off on purpose (no record of
#    why it was disabled, and the crash handler must not be put at risk).
#  - Summary: crashes without a recorded function are grouped by their instruction address (rip),
#    so crashes at the same place stay together.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/psplay/plog.cpp')
p = rep(p, '''thread_local int t_tid = -1;''', '''thread_local int t_tid = -1;
pthread_t g_main_pt; // v8.30/31: the thread that called log::init()
bool g_main_pt_set = false;''')
p = rep(p, '''static inline int trace_tid()
{
    if (t_tid < 0)
    {
        t_tid = 0; // first event from a thread without thread_enter: the main thread
        if (!g_tnames[0][0]) copy_str(g_tnames[0], sizeof(g_tnames[0]), "main");
    }
    return t_tid;
}''', '''static inline int trace_tid()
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
}''')
p = rep(p, '''void init(const char *app_version)
{''', '''void init(const char *app_version)
{
    g_main_pt = pthread_self(); // v8.31: the flight recorder recognises the main thread
    g_main_pt_set = true;''')
# summary: rip as signature when the function is unknown
p = rep(p, '''        if (r.where.empty()) r.where = "(unknown: before v8.30)";''', '''        if (r.where.empty()) // v8.31: same instruction address = same place
        {
            const std::string rip = field_after(blk, "rip: ");
            r.where = rip.empty() ? "(unknown)" : "rip " + rip.substr(0, rip.find(' '));
        }''')
save('src/psplay/plog.cpp', p)
if '#include <pthread.h>' not in p:
    p = load('src/psplay/plog.cpp'); p = p.replace('#include <fcntl.h>', '#include <fcntl.h>\n#include <pthread.h>', 1); save('src/psplay/plog.cpp', p)

# name every std::thread lambda after the function that starts it
s = load('src/concepts/psplay.cpp')
lines = s.split('\n')
fn_re = re.compile(r'^    (?:static |inline )*[A-Za-z_][\w:<>,\s\*&]*?[\s\*&]([a-z_][a-z0-9_]*)\([^;]*\)\s*(?:const)?\s*$')
cur = 'worker'
named = 0
for i, l in enumerate(lines):
    m = fn_re.match(l)
    if m: cur = m.group(1)
    mm = re.search(r'std::thread\(\[[^\]]*\]\s*(?:\(\))?\s*\{\s*$', l)
    if mm:
        indent = re.match(r'^(\s*)', l).group(1) + '    '
        lines[i] = l + '\n' + indent + 'psplay::log::thread_enter("%s"); // v8.31: name + crash stack' % cur[:15]
        named += 1
    elif re.search(r'std::thread\(\[[^\]]*\]\s*(?:\(\))?\s*\{', l):
        lines[i] = re.sub(r'(std::thread\(\[[^\]]*\]\s*(?:\(\))?\s*\{)', r'\1 psplay::log::thread_enter("%s"); /* v8.31 */' % cur[:15], l, count=1)
        named += 1
s = '\n'.join(lines)
save('src/concepts/psplay.cpp', s)
assert named == 16, named
print('patch_v831_b_threads: ok (%d threads named)' % named)
