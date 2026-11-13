# v9.36 (a): link libsvgtiny (SVG images and inline <svg> in the browser)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'Makefile'); s = io.open(p, encoding='utf-8').read()
a = 'third_party/prebuilt/netsurf/lib/libnsfb.a '
if 'libsvgtiny.a' not in s:
    assert s.count(a) == 1
    s = s.replace(a, a + 'third_party/prebuilt/netsurf/lib/libsvgtiny.a ')
    io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v936_a_makefile_svgtiny: ok')
