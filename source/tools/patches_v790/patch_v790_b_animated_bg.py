# v7.90 (b): Personalizzazione - sfondo animato della home
# Il motore ha gia' molti sfondi animati (aurora, synthwave, stelle, onde, bokeh, dots,
# vista), ma la home usava sempre "aurora". Nuova opzione in Personalizzazione per sceglierlo:
# Aurora, Onde, Stelle, Bokeh, Synthwave, Dots, Vista. Salvato in extras2.cfg.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# stato
s = rep(s, '''    int icon_theme_ = 0, tile_color_mode_ = 0, cust_corner_ = 0, cust_iconsz_ = 1, cust_tilebg_ = 0;''',
        '''    int icon_theme_ = 0, tile_color_mode_ = 0, cust_corner_ = 0, cust_iconsz_ = 1, cust_tilebg_ = 0;
    int anim_bg_ = 0; // v7.90: 0 Aurora, 1 Onde, 2 Stelle, 3 Bokeh, 4 Synthwave, 5 Dots, 6 Vista''')
# la home usa la modalita' scelta
s = rep(s, '''        frame.backdrop.mode = gfx::BackdropMode::aurora;''',
        '''        // v7.90: sfondo animato scelto in Personalizzazione
        static const gfx::BackdropMode kBg[] = {
            gfx::BackdropMode::aurora, gfx::BackdropMode::waves, gfx::BackdropMode::stars,
            gfx::BackdropMode::bokeh, gfx::BackdropMode::grid, gfx::BackdropMode::dots,
            gfx::BackdropMode::vista};
        frame.backdrop.mode = kBg[std::clamp(anim_bg_, 0, 6)];''')
# caricamento (accanto a extras.cfg)
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras.cfg"), "rb"))''',
        '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras2.cfg"), "rb"))
        {
            int v = 0;
            if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 6);
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras.cfg"), "rb"))''')
# riga nelle impostazioni (gruppo Personalizzazione, nuova riga 51)
s = rep(s, '''            {T("Tile background", "Sfondo dei tile"), &cust_tilebg_, 0, 2, nullptr},''',
        '''            {T("Tile background", "Sfondo dei tile"), &cust_tilebg_, 0, 2, nullptr},
            {T("Animated background", "Sfondo animato"), &anim_bg_, 0, 6, nullptr}, // v7.90''')
# gruppo personalizzazione: aggiungi indice 51
s = rep(s, '''            {31, 36, 37, 38, 39, 40, 41, 42, -1},           // personalizzazione (v7.81: +38 accento)''',
        '''            {31, 36, 37, 38, 39, 40, 41, 42, 51, -1},       // personalizzazione (v7.90: +51 sfondo animato)''')
# tabella dei valori: rows[51] e salvataggio
s = rep(s, '''        Row rows[51]; // v7.75: opzioni video; v7.78: bg download; v7.88: ritorno a PS Play''',
        '''        Row rows[52]; // v7.75: opzioni video; v7.78: bg download; v7.88: ritorno; v7.90: sfondo animato''')
s = rep(s, '''        std::snprintf(rows[42].value, 32, "%s", cust_tilebg_ == 1 ? T("Glass", "Vetro")''',
        '''        rows[51] = {T("Animated background", "Sfondo animato"), ""}; // v7.90
        {
            static const char *const kBgN[] = {"Aurora", T("Waves", "Onde"), T("Stars", "Stelle"),
                                               "Bokeh", "Synthwave", "Dots", "Vista"};
            std::snprintf(rows[51].value, 32, "%s", kBgN[std::clamp(anim_bg_, 0, 6)]);
        }
        std::snprintf(rows[42].value, 32, "%s", cust_tilebg_ == 1 ? T("Glass", "Vetro")''')
# salva quando cambia (riga 51)
s = rep(s, '''            if (settings_sel_ >= 36 && settings_sel_ <= 42) // v7.32: personalizzazione''',
        '''            if (settings_sel_ == 51) // v7.90: sfondo animato
                if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/extras2.cfg"), "wb"))
                {
                    std::fprintf(bf, "%d\\n", anim_bg_);
                    std::fclose(bf);
                }
            if (settings_sel_ >= 36 && settings_sel_ <= 42) // v7.32: personalizzazione''')
save('src/concepts/psplay.cpp', s)
print('patch_v790_b_animated_bg: ok')
