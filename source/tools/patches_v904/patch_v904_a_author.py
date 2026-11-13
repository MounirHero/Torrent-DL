# v9.04 (a): App info - InsideMatrixDev and MounirHero are the same person: one line, "InsideMatrixDev / MounirHero".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {"InsideMatrixDev", 2},
            {"MounirHero", 2},''', '''            {"InsideMatrixDev / MounirHero", 2}, // v9.04: one person, two names''')
save('src/concepts/psplay.cpp', s)
print('patch_v904_a_author: ok')
