# v8.47 (c): the home hint mentions the Options menu
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''            add(B::cross, T("Open  (hold: move)", "Apri  (tieni: sposta)"));'''
new = '''            add(B::cross, T("Open  (hold: move)", "Apri  (tieni: sposta)"));
            add(B::options, T("Tile menu", "Menu riquadro")); // v8.47'''
assert s.count(old) == 1
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new))
print('patch_v847_c_hint: ok')
