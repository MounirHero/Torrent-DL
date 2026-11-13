# v7.78 (d): il servizio nel pacchetto e l'interruttore nelle impostazioni
#  - assets/payloads/ppdl.elf (sorgenti in tools/ppdl, copia qui)
#  - Impostazioni > Sistema > "Download in background" (riga 49), predefinito: attivo
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

os.makedirs(os.path.join(ROOT, 'assets/payloads'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'ppdl.elf'), os.path.join(ROOT, 'assets/payloads/ppdl.elf'))
os.makedirs(os.path.join(ROOT, 'tools/ppdl'), exist_ok=True)
for f in ('ppdl_main.c', 'ppdl_support.c'):
    shutil.copyfile(os.path.join(HERE, f), os.path.join(ROOT, 'tools/ppdl', f))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        int fgen = framegen_on_ ? 1 : 0; // v7.75''', '''        int fgen = framegen_on_ ? 1 : 0; // v7.75
        int bgdl = psplay::BgDl::get().enabled() ? 1 : 0; // v7.78''')
s = rep(s, '''            {T("Picture look", "Look immagine"), &vlook_, 0, psplay::vfx::kLookCount - 1, look_names},
        };''', '''            {T("Picture look", "Look immagine"), &vlook_, 0, psplay::vfx::kLookCount - 1, look_names},
            // v7.78: servizio di download che continua ad app chiusa
            {T("Background downloads", "Download in background"), &bgdl, 0, 1, kOnOff},
        };''')
s = rep(s, '''            if (settings_sel_ >= 46 && settings_sel_ <= 48) // v7.75: opzioni video''', '''            if (settings_sel_ == 49) // v7.78
                psplay::BgDl::get().set_enabled(bgdl != 0);
            if (settings_sel_ >= 46 && settings_sel_ <= 48) // v7.75: opzioni video''')
s = rep(s, '''            {20, 21, 30, 22, 24, 25, 27, 28, 29, -1}};      // sistema''',
        '''            {20, 49, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // sistema (v7.78: + 49)''')
s = rep(s, '''        Row rows[49]; // v7.75: + opzioni video''', '''        Row rows[50]; // v7.75: + opzioni video; v7.78: + download in background''')
s = rep(s, '''        rows[48] = {T("Picture look", "Look immagine"), ""};''', '''        rows[49] = {T("Background downloads", "Download in background"), ""}; // v7.78
        std::snprintf(rows[49].value, 32, "%s",
                      psplay::BgDl::get().enabled() ? T("On", "Attivi") : T("Off", "Spenti"));
        rows[48] = {T("Picture look", "Look immagine"), ""};''')
s = rep(s, '''        const float row_h = count > 10 ? 58.0f : count > 8 ? 70.0f : 82.0f;''',
        '''        const float row_h = count > 9 ? 58.0f : count > 8 ? 70.0f : 82.0f; // v7.78: 10 righe in Sistema''')
save('src/concepts/psplay.cpp', s)
print('patch_v778_d_bgdl_setting: ok')
