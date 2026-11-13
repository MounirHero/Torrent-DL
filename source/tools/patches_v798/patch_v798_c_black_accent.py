# v7.98 (c): accent nero nella customizzazione
# L'indice 0 era "Auto" (colore per-pagina) e il nero 0x000000 in palette non era mai usato.
# Aggiungo una voce "Black" in coda (un grigio molto scuro, leggibile come accento).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, 'static constexpr int kAccN = 16;', 'static constexpr int kAccN = 17; // v7.98: + Black')
s = rep(s, '0x6366f1, 0xff7f6e, 0xe5e7eb};', '0x6366f1, 0xff7f6e, 0xe5e7eb, 0x1b1d22};')
s = rep(s, '"Indigo", "Coral", "Silver"};', '"Indigo", "Coral", "Silver", "Black"};')
s = rep(s, '"Indaco", "Corallo", "Argento"};', '"Indaco", "Corallo", "Argento", "Nero"};')
save('src/concepts/psplay.cpp', s)
print('patch_v798_c_black_accent: ok')
