# v7.96 (d): correzione indici impostazioni (il bug "l'item inferiore controlla il superiore")
# Inserendo "Wallpaper mode" a meta' della tabella rows[], tutti gli indici successivi si sono
# spostati di +1: gli indici usati nei gruppi e negli handler (52 wallpaper mode, 51 sfondo
# animato, 53 intensita' upscaling) puntavano a righe sbagliate. Indici reali: Wallpaper
# mode=32, Animated background=44, Upscaling strength=50. Correggo gruppi, righe disegnate e
# handler di salvataggio.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# gruppi: sostituisci gli indici sbagliati con quelli reali
# video e sub: 53 -> 50 (upscaling strength)
s = rep(s, '''            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.95: + 53 intensità)''',
        '''            {7, 12, 14, 46, 50, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.96: idx reale 50)''')
# personalizzazione: 52 -> 32 (wallpaper mode), 51 -> 44 (animated bg)
s = rep(s, '''            {31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v7.94: +52 modalità sfondo)''',
        '''            {31, 32, 36, 37, 38, 39, 40, 41, 42, 44, -1},   // personalizzazione (v7.96: idx reali 32,44)''')

# righe disegnate: rows[52]->rows[32], rows[51]->rows[44], rows[53]->rows[50]
s = rep(s, '''        rows[52] = {T("Wallpaper mode", "Modalità sfondo"), ""}; // v7.94
        {
            static const char *const kWm[] = {T("Off", "Spento"), T("Translucent", "Semitrasparente"), T("Full", "Pieno")};
            std::snprintf(rows[52].value, 32, "%s", kWm[std::clamp(wall_mode_, 0, 2)]);
        }''',
        '''        rows[32] = {T("Wallpaper mode", "Modalità sfondo"), ""}; // v7.96
        {
            static const char *const kWm[] = {T("Off", "Spento"), T("Translucent", "Semitrasparente"), T("Full", "Pieno")};
            std::snprintf(rows[32].value, 32, "%s", kWm[std::clamp(wall_mode_, 0, 2)]);
        }''')
s = rep(s, '''        rows[51] = {T("Animated background", "Sfondo animato"), ""}; // v7.90
        {
            static const char *const kBgN[] = {"Aurora", T("Waves", "Onde"), T("Stars", "Stelle"),
                                               "Bokeh", "Synthwave", "Dots", "Vista"};
            std::snprintf(rows[51].value, 32, "%s", kBgN[std::clamp(anim_bg_, 0, 6)]);
        }''',
        '''        rows[44] = {T("Animated background", "Sfondo animato"), ""}; // v7.96
        {
            static const char *const kBgN[] = {"Aurora", T("Waves", "Onde"), T("Stars", "Stelle"),
                                               "Bokeh", "Synthwave", "Dots", "Vista"};
            std::snprintf(rows[44].value, 32, "%s", kBgN[std::clamp(anim_bg_, 0, 6)]);
        }''')
s = rep(s, '''        rows[53] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v7.95
        {
            static const char *const kS[] = {T("Soft", "Morbido"), T("Normal", "Normale"), T("Sharp", "Nitido"), "Ultra"};
            std::snprintf(rows[53].value, 32, "%s", kS[std::clamp(fsr_sharp_, 0, 3)]);
        }''',
        '''        rows[50] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v7.96
        {
            static const char *const kS[] = {T("Soft", "Morbido"), T("Normal", "Normale"), T("Sharp", "Nitido"), "Ultra"};
            std::snprintf(rows[50].value, 32, "%s", kS[std::clamp(fsr_sharp_, 0, 3)]);
        }''')

# handler di salvataggio: 52->32, 51->44, 53->50
s = rep(s, '''            if (settings_sel_ == 51) // v7.90: sfondo animato''', '''            if (settings_sel_ == 44) // v7.96: sfondo animato''')
s = rep(s, '''            if (settings_sel_ == 52) // v7.94: modalità sfondo''', '''            if (settings_sel_ == 32) // v7.96: modalità sfondo''')
s = rep(s, '''            if ((settings_sel_ >= 46 && settings_sel_ <= 48) || settings_sel_ == 53) // v7.75/v7.95: opzioni video''',
        '''            if ((settings_sel_ >= 46 && settings_sel_ <= 48) || settings_sel_ == 50) // v7.96: opzioni video''')

# il blocco personalizzazione cust_save() copre 36..42; aggiungi che 32 e 44 NON vi rientrano
# (hanno il loro handler): niente da cambiare qui.
save('src/concepts/psplay.cpp', s)
print('patch_v796_d_settings_idx: ok')
