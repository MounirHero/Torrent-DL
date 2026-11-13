# v7.81 (c): il colore accento era sparito dalle impostazioni
# In v7.74 i gruppi sono diventati elenchi di righe; la riga 38 ("Colore accento" in
# Personalizzazione) e la 23 (in Generale) sono rimaste FUORI da tutti i gruppi, quindi
# non si potevano piu' cambiare. Rimetto la riga 38 in Personalizzazione.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# aggiungi 38 in personalizzazione (dopo 31 tema icone)
s = rep(s, '''            {31, 36, 37, 39, 40, 41, 42, -1},               // personalizzazione''',
        '''            {31, 38, 36, 37, 39, 40, 41, 42, -1},           // personalizzazione (v7.81: +38 accento)''')
# la tabella k[][13] deve reggere la riga piu' lunga: personalizzazione ora ha 8+1=9 < 13, ok
save('src/concepts/psplay.cpp', s)
print('patch_v781_c_accent: ok')
