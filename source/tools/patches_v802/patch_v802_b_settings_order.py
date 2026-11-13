# v8.02 (b): ordine delle impostazioni (la causa vera di "una voce ne muove un'altra")
# Le voci aggiunte dopo la v7.87 (Ritorno a PS Play, Sfondo animato, Modalita' sfondo,
# Intensita' upscaling) erano state inserite A META' della tabella dei controlli: dalla riga 33
# in poi 20 voci controllavano l'impostazione sbagliata. La v7.96 aveva rinumerato tre etichette
# sovrascrivendo "Preset equalizzatore" e "Lingua audio di riserva".
# Ora: le quattro voci stanno IN CODA (50 ritorno, 51 sfondo animato, 52 modalita' sfondo,
# 53 intensita' upscaling), la numerazione originale 0..49 torna intatta, le etichette della
# v7.96 tornano ai loro indici e gruppi/salvataggi usano gli stessi numeri.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) tabella dei controlli: sposta le 4 voci in coda, nell'ordine 50..53
a = s.find('SettingRow rows[] = {'); b = s.find('\n        };', a)
block = s[a:b]
lines = block.split('\n')
keys = ['{T("Return to PS Play after a game"', '{T("Animated background"',
        '{T("Wallpaper mode"', '{T("Upscaling strength"']
moved = {}
keep = []
for l in lines:
    k = next((k for k in keys if l.strip().startswith(k)), None)
    if k: moved[k] = l
    else: keep.append(l)
assert len(moved) == 4, moved.keys()
new_block = '\n'.join(keep + [moved[k] for k in keys])
s = s[:a] + new_block + s[b:]

# 2) etichette: annulla le rinumerazioni della v7.96
s = rep(s, 'rows[32] = {T("Wallpaper mode", "Modalità sfondo"), ""}; // v7.96',
           'rows[52] = {T("Wallpaper mode", "Modalità sfondo"), ""}; // v8.02')
s = rep(s, 'std::snprintf(rows[32].value, 32, "%s", kWm[', 'std::snprintf(rows[52].value, 32, "%s", kWm[')
s = rep(s, 'rows[44] = {T("Animated background", "Sfondo animato"), ""}; // v7.96',
           'rows[51] = {T("Animated background", "Sfondo animato"), ""}; // v8.02')
s = rep(s, 'std::snprintf(rows[44].value, 32, "%s", kBgN[', 'std::snprintf(rows[51].value, 32, "%s", kBgN[')
s = rep(s, 'rows[50] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v7.96',
           'rows[53] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v8.02')
s = rep(s, 'std::snprintf(rows[50].value, 32, "%s", kS[', 'std::snprintf(rows[53].value, 32, "%s", kS[')

# 3) gruppi
s = rep(s, '{31, 32, 36, 37, 38, 39, 40, 41, 42, 44, -1},   // personalizzazione (v7.96: idx reali 32,44)',
           '{31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.02: voci nuove in coda)')
s = rep(s, '{7, 12, 14, 46, 50, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.96: idx reale 50)',
           '{7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v8.02: 53 intensità)')

# 4) salvataggi
s = rep(s, 'if (settings_sel_ == 44) // v7.96: sfondo animato', 'if (settings_sel_ == 51) // v8.02: sfondo animato')
s = rep(s, 'if (settings_sel_ == 32) // v7.96: modalità sfondo', 'if (settings_sel_ == 52) // v8.02: modalità sfondo')
s = rep(s, '|| settings_sel_ == 50) // v7.96: opzioni video', '|| settings_sel_ == 53) // v8.02: opzioni video')
save('src/concepts/psplay.cpp', s)

# 5) verifica: ogni controllo ha l'etichetta col suo stesso nome
a = s.find('SettingRow rows[] = {'); b = s.find('\n        };', a)
ctrl = re.findall(r'\{T\("([^"]+)"', s[a:b])
lab = {}
for m in re.finditer(r'rows\[(\d+)\] = \{T\("([^"]+)"', s):
    lab[int(m.group(1))] = m.group(2)
bad = [(i, c, lab.get(i)) for i, c in enumerate(ctrl) if lab.get(i) != c]
assert not bad, bad
print('patch_v802_b_settings_order: ok (%d voci allineate)' % len(ctrl))
