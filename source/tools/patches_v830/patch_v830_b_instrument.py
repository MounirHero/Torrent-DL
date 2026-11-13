# v8.30 (b): trace points in PS Play
#  - PP_TRACE("PsPlay::<function>") at the start of the functions that matter (page drawing and
#    updates, Shop, game page, workers, loading, panels): the rule is in instrument.py, which also
#    leaves out the small helpers called for every tile or row (they would flood the ring).
#  - A "frame" mark at every frame and, for frames over 100 ms, the list of what took the time.
#  - Every button press goes into the breadcrumbs with the page it was pressed on.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
r = subprocess.run([sys.executable, os.path.join(HERE, 'instrument.py'), os.path.join(ROOT, 'src/concepts/psplay.cpp'), 'write'],
                   capture_output=True, text=True, check=True)
count = int(r.stdout.split('\n')[0])
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''', '''        psplay::log::trace_mark("frame");                                    // v8.30
        psplay::log::trace_frame_report(static_cast<unsigned>(dt * 1000.0f)); // v8.30: slow frames
        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''')
s = rep(s, '''            PPL_D("input", "%s", act.c_str());''', '''            PPL_D("input", "%s", act.c_str());
            psplay::crumb(std::string("input:") + act); // v8.30: every button press in the crash breadcrumbs''')
save('src/concepts/psplay.cpp', s)
print('patch_v830_b_instrument: ok (%d functions traced)' % count)
