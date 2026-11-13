# v8.10 (d): the build refuses a misaligned settings table
# The "one setting moves another" bug came from three tables that must agree by position:
# the controls (SettingRow rows[]), the labels (rows[N] = {...}) and the groups (k[][]). A new
# tools/check_settings.py runs at every build and stops it when:
#  - a control and the label with the same index have different names
#  - a group refers to an index that does not exist
#  - an index appears in two groups
# Rule for new settings (written in the script): add them at the END of the control table.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
io.open(os.path.join(ROOT, 'tools/check_settings.py'), 'w', encoding='utf-8').write(r'''#!/usr/bin/env python3
"""Checks that the settings tables in src/concepts/psplay.cpp agree (v8.10).

Three tables must agree by position:
  1. controls: the entries of `SettingRow rows[] = {` (what Left/Right changes)
  2. labels:   `rows[N] = {T("Name", ...)` (what the row shows)
  3. groups:   `static const int k[kSetGroups][..] = {` (which rows each section lists)
Rule: NEW SETTINGS GO AT THE END of the control table, with the next free index.
"""
import re, sys
src = open(sys.argv[1] if len(sys.argv) > 1 else 'src/concepts/psplay.cpp', encoding='utf-8').read()
a = src.find('SettingRow rows[] = {'); b = src.find('\n        };', a)
controls = re.findall(r'\{T\("([^"]+)"', src[a:b])
labels = {}
for m in re.finditer(r'rows\[(\d+)\] = \{T\("([^"]+)"', src):
    labels[int(m.group(1))] = m.group(2)
errors = []
for i, name in enumerate(controls):
    if labels.get(i) != name:
        errors.append('index %d: control "%s" but label "%s"' % (i, name, labels.get(i)))
g0 = src.find('static const int k[kSetGroups]')
g1 = src.find('};', g0)
seen = {}
for gi, grp in enumerate(re.findall(r'\{([-\d,\s]+)\}', src[g0:g1])):
    for v in [int(x) for x in grp.replace(' ', '').split(',') if x]:
        if v < 0:
            break
        if v >= len(controls):
            errors.append('group %d: index %d does not exist (%d controls)' % (gi, v, len(controls)))
        if v in seen:
            errors.append('index %d is in group %d and group %d' % (v, seen[v], gi))
        seen[v] = gi
if errors:
    print('settings check FAILED:\n  ' + '\n  '.join(errors), file=sys.stderr)
    sys.exit(1)
print('settings check ok: %d settings, %d in groups' % (len(controls), len(seen)))
''')
b = load('tools/build.sh')
b = rep(b, '''bash "$root/tools/validate-assets.sh" "$root/sce_sys"''',
        '''bash "$root/tools/validate-assets.sh" "$root/sce_sys"
python3 "$root/tools/check_settings.py" "$root/src/concepts/psplay.cpp" # v8.10: settings tables agree''')
save('tools/build.sh', b)
print('patch_v810_d_settings_guard: ok')
