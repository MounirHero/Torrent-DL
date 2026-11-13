# v7.94 (c): "Modalità sfondo" (riga 52) nel gruppo Personalizzazione, con etichetta e salvataggio
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        static const int k[kSetGroups][14] = {''', '''        static const int k[kSetGroups][15] = {''')
# wall_mode e' la riga 52; metti 31 (wallpaper) + 52 vicino, nel gruppo personalizzazione
s = rep(s, '''            {31, 36, 37, 38, 39, 40, 41, 42, 51, -1},       // personalizzazione (v7.90: +51 sfondo animato)''',
        '''            {31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v7.94: +52 modalità sfondo)''')
s = rep(s, '''        Row rows[52]; // v7.75: opzioni video; v7.78: bg download; v7.88: ritorno; v7.90: sfondo animato''',
        '''        Row rows[53]; // v7.94: + modalità sfondo''')
s = rep(s, '''        rows[51] = {T("Animated background", "Sfondo animato"), ""}; // v7.90''',
        '''        rows[52] = {T("Wallpaper mode", "Modalità sfondo"), ""}; // v7.94
        {
            static const char *const kWm[] = {T("Off", "Spento"), T("Translucent", "Semitrasparente"), T("Full", "Pieno")};
            std::snprintf(rows[52].value, 32, "%s", kWm[std::clamp(wall_mode_, 0, 2)]);
        }
        rows[51] = {T("Animated background", "Sfondo animato"), ""}; // v7.90''')
# salva wall_mode quando cambia (fa parte del blocco 36..42? no, e' 52; aggancio a 51/52)
s = rep(s, '''            if (settings_sel_ == 51) // v7.90: sfondo animato
                if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/extras2.cfg"), "wb"))
                {
                    std::fprintf(bf, "%d\\n", anim_bg_);
                    std::fclose(bf);
                }''', '''            if (settings_sel_ == 51) // v7.90: sfondo animato
                if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/extras2.cfg"), "wb"))
                {
                    std::fprintf(bf, "%d\\n", anim_bg_);
                    std::fclose(bf);
                }
            if (settings_sel_ == 52) // v7.94: modalità sfondo
                if (FILE *wf = std::fopen(psplay::dp("/data/ps_play/wallmode.txt"), "wb"))
                {
                    std::fprintf(wf, "%d\\n", wall_mode_);
                    std::fclose(wf);
                }''')
save('src/concepts/psplay.cpp', s)
print('patch_v794_c_wallmode_setting: ok')
