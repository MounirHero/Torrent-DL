# v7.88 (b): inserisce "Torna a PS Play dopo un gioco" (riga 50) nel gruppo Generale
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# array dei gruppi: allarga a 14 e aggiungi 50 a Generale
s = rep(s, '''        static const int k[kSetGroups][13] = {''', '''        static const int k[kSetGroups][14] = {''')
s = rep(s, '''            {2, 0, 1, 17, 18, 19, 8, 45, 26, -1},           // generale''',
        '''            {2, 0, 1, 17, 18, 19, 8, 45, 50, 26, -1},       // generale (v7.88: +50 ritorno)''')
# tabella dei valori: rows[50]
s = rep(s, '''        Row rows[50]; // v7.75: + opzioni video; v7.78: + download in background''',
        '''        Row rows[51]; // v7.75: opzioni video; v7.78: bg download; v7.88: ritorno a PS Play''')
s = rep(s, '''        rows[49] = {T("Background downloads", "Download in background"), ""}; // v7.78''',
        '''        rows[50] = {T("Return to PS Play after a game", "Torna a PS Play dopo un gioco"), ""}; // v7.88
        std::snprintf(rows[50].value, 32, "%s", relaunch_on_ ? T("On", "Sì") : T("Off", "No"));
        rows[49] = {T("Background downloads", "Download in background"), ""}; // v7.78''')
# salva l'opzione quando cambia (riga 50)
s = rep(s, '''            if (settings_sel_ == 49) // v7.78
                psplay::BgDl::get().set_enabled(bgdl != 0);''',
        '''            if (settings_sel_ == 50) // v7.88: ritorno a PS Play
                if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/relaunch.txt.cfg"), "wb"))
                {
                    std::fprintf(rf, "%d\\n", relaunch_on_);
                    std::fclose(rf);
                }
            if (settings_sel_ == 49) // v7.78
                psplay::BgDl::get().set_enabled(bgdl != 0);''')
save('src/concepts/psplay.cpp', s)
print('patch_v788_b_relaunch_setting: ok')
