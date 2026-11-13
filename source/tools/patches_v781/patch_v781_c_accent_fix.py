# v7.81 (c): il colore accento era sparito dalle impostazioni
# In v7.74 i gruppi sono diventati elenchi di indici; la riga "Colore accento" (38, in
# Personalizzazione) non e' stata inclusa in nessun gruppo, quindi non era piu' modificabile.
# La rimetto in Personalizzazione, dopo "Font interfaccia".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# gruppo personalizzazione: {31, 36, 37, 39, 40, 41, 42} -> aggiungo 38 dopo 37 (font)
s = rep(s, '''            {31, 36, 37, 39, 40, 41, 42, -1},               // personalizzazione''',
        '''            {31, 36, 37, 38, 39, 40, 41, 42, -1},           // personalizzazione (v7.81: +38 accento)''')
save('src/concepts/psplay.cpp', s)
print('patch_v781_c_accent_fix: ok')
