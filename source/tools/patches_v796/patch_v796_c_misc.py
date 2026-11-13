# v7.96 (c): musichetta d'avvio tolta + "Fonti" -> "Sources" bilingue
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# musichetta d'avvio
sh = load('src/app/shell.cpp')
sh = rep(sh, '''    if (!welcomed_)
    {
        welcomed_ = true;
        feedback_.play(audio::Cue::welcome);
    }''', '''    if (!welcomed_)
    {
        welcomed_ = true;
        // v7.96: niente suono d'avvio (richiesta utente)
    }''')
save('src/app/shell.cpp', sh)
# Fonti -> Sources
s = load('src/concepts/psplay.cpp')
s = rep(s, 'add(a.has_stream, "Fonti");', 'add(a.has_stream, T("Sources", "Fonti"));')
s = rep(s, 'head = "Fonti" + (dt_streams_.empty()', 'head = std::string(T("Sources", "Fonti")) + (dt_streams_.empty()')
save('src/concepts/psplay.cpp', s)
print('patch_v796_c_misc: ok')
