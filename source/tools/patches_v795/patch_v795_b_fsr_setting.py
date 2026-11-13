# v7.95 (b): "Intensità upscaling" (riga 53) nel gruppo Video e sub, con etichetta e salvataggio
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        static const int k[kSetGroups][15] = {''', '''        static const int k[kSetGroups][16] = {''')
s = rep(s, '''            {7, 12, 14, 46, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.75: + 46-48)''',
        '''            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.95: + 53 intensità)''')
s = rep(s, '''        Row rows[53]; // v7.94: + modalità sfondo''', '''        Row rows[54]; // v7.95: + intensità upscaling''')
s = rep(s, '''        rows[46] = {T("Upscaling", "Upscaling"), ""}; // v7.75''',
        '''        rows[53] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v7.95
        {
            static const char *const kS[] = {T("Soft", "Morbido"), T("Normal", "Normale"), T("Sharp", "Nitido"), "Ultra"};
            std::snprintf(rows[53].value, 32, "%s", kS[std::clamp(fsr_sharp_, 0, 3)]);
        }
        rows[46] = {T("Upscaling", "Upscaling"), ""}; // v7.75''')
# salva quando cambia (fa parte del blocco opzioni video 46..48; estendo a 53)
s = rep(s, '''            if (settings_sel_ >= 46 && settings_sel_ <= 48) // v7.75: opzioni video
            {
                framegen_on_ = fgen != 0;
                vfx_save();
            }''', '''            if ((settings_sel_ >= 46 && settings_sel_ <= 48) || settings_sel_ == 53) // v7.75/v7.95: opzioni video
            {
                framegen_on_ = fgen != 0;
                vfx_save();
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v795_b_fsr_setting: ok')
