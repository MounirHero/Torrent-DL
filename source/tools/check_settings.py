#!/usr/bin/env python3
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
        if v >= 1000:  # v8.65 (v9.87: ids >= 1000): a subpage, checked below
            continue
        if v >= len(controls):
            errors.append('group %d: index %d does not exist (%d controls)' % (gi, v, len(controls)))
        if v in seen:
            errors.append('index %d is in group %d and group %d' % (v, seen[v], gi))
        seen[v] = gi
if errors:
    print('settings check FAILED:\n  ' + '\n  '.join(errors), file=sys.stderr)
    sys.exit(1)
# v8.65: subpages (v9.87: ids >= 1000 in a group open kSettingSubs[id - 1000])
ss = src.find('kSettingSubs[kSettingSubCount][12] = {')
subs = re.findall(r'\{([-\d,\s]+)\}', src[ss:src.find('};', ss)]) if ss >= 0 else []
used_subs = set()
for gi, grp in enumerate(re.findall(r'\{([-\d,\s]+)\}', src[g0:g1])):
    for v in [int(x) for x in grp.replace(' ', '').split(',') if x and int(x) >= 1000]:
        used_subs.add(v - 1000)
        if v - 1000 >= len(subs): errors.append('group %d: subpage %d does not exist' % (gi, v))
for si, sub in enumerate(subs):
    for v in [int(x) for x in sub.replace(' ', '').split(',') if x and int(x) >= 0]:
        if v >= len(controls): errors.append('subpage %d: index %d does not exist' % (1000 + si, v))
        elif v in seen: errors.append('index %d is in subpage %d and elsewhere' % (v, 1000 + si))
        else: seen[v] = 1000 + si
    # b100: the last subpage is the settings search's results - opened by the search, never from a section;
    # b101: any EMPTY subpage may be unreachable (a retired one: 1002 Accounts & keys, its rows now in the Accounts section)
    if si not in used_subs and sub.replace(' ', '') != '-1': errors.append('subpage %d is not reachable from any section' % (100 + si))
if errors:
    print('settings check FAILED:'); [print('  ' + e) for e in errors]; sys.exit(1)
print('settings check ok: %d settings, %d in sections and %d subpages' % (len(controls), len(seen), len(subs)))
