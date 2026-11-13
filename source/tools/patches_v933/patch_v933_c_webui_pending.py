# v9.33 (c): web panel - when the app answers {"pending":true} (it starts publishing that data only once a page asks
# for it), ask again after 300 ms: Settings used to wait for the next 2 s poll, the Library retried after 1.2 s.
# Settings keeps one retry timer at a time (ST.retry) so the 2 s poll and the retries do not pile up.
# Edits webui/app.js, then rebuilds src/ppcore/webui_v2.h with tools/gen_webui_v2.py.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
REL = 'webui/app.js'
s = load(REL)
for a, b in [
    # Library
    ("      if (d && d.pending) { setTimeout(() => { if (ROUTE.name === 'library' && LIB.tab === k) this.load(); }, 1200); return; } // the app publishes it now\n",
     "      if (d && d.pending) { setTimeout(() => { if (ROUTE.name === 'library' && LIB.tab === k) this.load(); }, 300); return; } // the app publishes it now (v9.33: 300 ms, was 1.2 s)\n"),
    # Settings state
    ("const ST = {open: new Set(), last: ''};\n",
     "const ST = {open: new Set(), last: '', retry: 0}; // v9.33: retry = timer of the 300 ms retry while the PS5 answers \"pending\"\n"),
    # Settings poll
    ("      if (!d || d.pending || !d.sections) { el.innerHTML = '<div class=\"empty\">Waiting for the PS5...</div>'; return; }\n",
     "      if (!d || d.pending || !d.sections) {\n"
     "        el.innerHTML = '<div class=\"empty\">Waiting for the PS5...</div>';\n"
     "        if (d && d.pending) { clearTimeout(ST.retry); ST.retry = setTimeout(() => { if (ROUTE.name === 'settings') this.poll(); }, 300); } // v9.33\n"
     "        return;\n"
     "      }\n"),
]:
    assert s.count(a) == 1, a[:80]
    s = s.replace(a, b)
save(REL, s)
r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT])
assert r.returncode == 0
print('patch_v933_c_webui_pending: ok')
