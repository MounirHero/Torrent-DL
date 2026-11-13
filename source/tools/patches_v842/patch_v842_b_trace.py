# v8.42 (b): flight-recorder points in the two functions dl_tick calls that were not traced
# (dlres_tick, tr_start_tick): the v8.41 crash happened in that blind spot.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
n = 0
for fn in ('dlres_tick', 'tr_start_tick'):
    m = re.search(r'\n    void ' + fn + r'\([^)]*\)\n    \{\n', s)
    assert m, fn
    s = s[:m.end()] + '        PP_TRACE("PsPlay::%s"); // v8.42: flight recorder\n' % fn + s[m.end():]
    n += 1
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v842_b_trace: ok (%d)' % n)
