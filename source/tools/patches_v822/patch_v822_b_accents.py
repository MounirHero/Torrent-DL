# v8.22 (b): colour-blind friendly accents
# Three accents from the Okabe-Ito palette, designed to stay distinct for every common type of
# colour blindness: "Okabe blue" 0x0072B2, "Okabe orange" 0xE69F00, "Okabe vermillion" 0xD55E00.
# Added at the end of the list, so saved choices keep their colour.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, 'static constexpr int kAccN = 17; // v7.98: + Black', 'static constexpr int kAccN = 20; // v7.98: + Black; v8.22: + 3 colour-blind safe')
s = rep(s, '0xe5e7eb, 0x1b1d22};', '0xe5e7eb, 0x1b1d22, 0x0072b2, 0xe69f00, 0xd55e00};')
s = rep(s, '"Coral", "Silver", "Black"};', '"Coral", "Silver", "Black", "Okabe blue (colour-blind)", "Okabe orange (colour-blind)", "Okabe vermillion (colour-blind)"};')
s = rep(s, '"Corallo", "Argento", "Nero"};', '"Corallo", "Argento", "Nero", "Blu Okabe (daltonici)", "Arancio Okabe (daltonici)", "Vermiglio Okabe (daltonici)"};')
save('src/concepts/psplay.cpp', s)
print('patch_v822_b_accents: ok')
