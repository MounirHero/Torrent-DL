# v9.26 (a): 1) Browser white page - CAUSE FOUND in NetSurf's own log (v9.25, -v): every built-in stylesheet under
#  /app0 failed "UnacceptableType" because NetSurf's file fetcher mmap()s local files and mmap fails in the PS5
#  sandbox (fetch_filetype never ran); without default.css the page conversion fails and NetSurf loops on its own
#  about:query/fetcherror page (which needs default.css too). libnetsurf_fb.a is rebuilt with file.c on NetSurf's
#  read() path (tools/netsurf/psplay/patch_file_nommap_psplay.py, also copied here) - the binary library lives in
#  third_party/prebuilt/netsurf/lib and is not touched by this script.
#  2) Lag: the slow-frame trace (v8.30 trace_frame_report) never fired - it got dt, which is clamped to 50 ms, and only
#  reports frames >= 100 ms. It now measures the real time between frames, so each slow frame lists the functions
#  that took >= 5 ms (log tag [trace]).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/psplay/plog.cpp')
c = rep(c, '''void trace_frame_report(unsigned frame_ms)
{
    static std::uint32_t prev_mark = 0;''', '''void trace_frame_report(unsigned frame_ms)
{
    // v9.26: the caller's dt is clamped to 50 ms - measure the real time since the previous frame instead
    static std::uint64_t prev_t = 0;
    const std::uint64_t now_t = now_ms();
    if (prev_t != 0 && now_t > prev_t && now_t - prev_t > frame_ms)
        frame_ms = static_cast<unsigned>(now_t - prev_t);
    prev_t = now_t;
    static std::uint32_t prev_mark = 0;''')
save('src/psplay/plog.cpp', c)
print('patch_v926_a_trace_and_browser: ok')
