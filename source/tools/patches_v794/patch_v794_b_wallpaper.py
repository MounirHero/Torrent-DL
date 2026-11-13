# v7.94 (b): impostazioni wallpaper piu' complete
#  - nuova riga "Wallpaper mode": Off / Semitrasparente / Pieno (sostituisce l'animato)
#  - "Wallpaper" (Premi X) continua a scegliere/ciclare l'immagine; con modalita' Off lo
#    sfondo torna all'animato
#  - il wallpaper passa dalla cache asincrona (niente decodifica sincrona sul thread UI)
#  - salvata in wallmode.txt
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# stato
s = rep(s, '''    int anim_bg_ = 0; // v7.90: 0 Aurora, 1 Onde, 2 Stelle, 3 Bokeh, 4 Synthwave, 5 Dots, 6 Vista''',
        '''    int anim_bg_ = 0; // v7.90: 0 Aurora, 1 Onde, 2 Stelle, 3 Bokeh, 4 Synthwave, 5 Dots, 6 Vista
    int wall_mode_ = 1; // v7.94: 0 off, 1 semitrasparente, 2 pieno''')
# carica wall_mode
s = rep(s, '''            if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 6);
            std::fclose(f);
        }''', '''            if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 6);
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wallmode.txt"), "rb"))
        {
            int v = 1;
            if (std::fscanf(f, "%d", &v) == 1) wall_mode_ = std::clamp(v, 0, 2);
            std::fclose(f);
        }''')
# draw_wallpaper: rispetta la modalita' e usa la cache asincrona
s = rep(s, '''    void draw_wallpaper(gfx::DrawList &list) const
    {
        if (wallpaper_path_.empty() ||
            !has_ext(wallpaper_path_.c_str(), {"jpg", "jpeg", "png"}))
            return;
        const std::uint32_t t = psplay::load_texture(wallpaper_path_);
        if (t)
            list.image(t, {0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, gfx::kFullUv,
                       kWhite.with_alpha(0.22f), 0.0f);
    }''', '''    void draw_wallpaper(gfx::DrawList &list) const
    {
        if (wall_mode_ == 0 || wallpaper_path_.empty() ||
            !has_ext(wallpaper_path_.c_str(), {"jpg", "jpeg", "png"}))
            return;
        auto &cc = psplay::CoverCache::get();
        std::uint32_t t = cc.texture_if_ready(wallpaper_path_);
        if (!t) { cc.texture(wallpaper_path_); return; } // in coda, niente blocco del thread UI
        const float a = wall_mode_ == 2 ? 1.0f : 0.22f; // pieno o semitrasparente
        list.image(t, {0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, gfx::kFullUv, kWhite.with_alpha(a), 0.0f);
    }
    bool wall_full_cover() const { return wall_mode_ == 2 && !wallpaper_path_.empty(); }''')
# in modalita' Pieno niente sfondo animato sotto
s = rep(s, '''        frame.backdrop.mode = kBg[std::clamp(anim_bg_, 0, 6)];''',
        '''        frame.backdrop.mode = wall_full_cover() ? gfx::BackdropMode::none : kBg[std::clamp(anim_bg_, 0, 6)];''')
# riga nelle impostazioni: wallpaper mode dopo "Wallpaper"
s = rep(s, '''            {T("Wallpaper", "Sfondo home"), &wall_row_, 0, 1, kJbNames},''',
        '''            {T("Wallpaper", "Sfondo home"), &wall_row_, 0, 1, kJbNames},
            {T("Wallpaper mode", "Modalità sfondo"), &wall_mode_, 0, 2, nullptr}, // v7.94''')
save('src/concepts/psplay.cpp', s)
print('patch_v794_b_wallpaper: ok')
