# v9.21 (c): About PS Play - nexgen999 among the special thanks (evoX catalogs, PS5 payload and PKG repositories).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
p = load('src/concepts/psplay.cpp')
old = '''            {"stuey-81", 2},
            {"sword.pdf", 2},
            {"", 3},'''
assert p.count(old) == 1
p = p.replace(old, '''            {"stuey-81", 2},
            {"sword.pdf", 2},
            {"nexgen999 \\xC2\\xB7 evoX, payload and PKG repositories", 2}, // v9.21
            {"", 3},''')
save('src/concepts/psplay.cpp', p)
print('patch_v921_c_credits: ok')
