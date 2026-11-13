# v8.00 (a): wallpaper picker come dialog con anteprime, qualita' originale
# Prima "Wallpaper" ciclava le immagini una alla volta (left/right/X). Ora apre un dialog con
# una GRIGLIA di anteprime: scorri, Croce applica, Cerchio chiude. Il wallpaper applicato usa
# la qualita' originale (load_texture a piena risoluzione, non la cache ridotta a 360px).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# stato del picker
s = rep(s, '''    bool photo_from_gallery_ = false; // v7.84''',
        '''    bool photo_from_gallery_ = false; // v7.84
    bool wallpick_open_ = false; int wallpick_sel_ = 0, wallpick_top_ = 0; // v8.00''')

# "Wallpaper" (Premi X) ora apre il dialog invece di ciclare
s = rep(s, '''            else if (settings_sel_ == 31)
                wallpaper_cycle(feedback);''',
        '''            else if (settings_sel_ == 31)
                wallpick_show(feedback); // v8.00: dialog con anteprime''')

# funzioni del picker (accanto a wallpaper_cycle)
s = rep(s, '''    void wallpaper_cycle(app::Feedback &feedback)
    {''',
        '''    void wallpick_scan()
    {
        if (!wall_list_.empty())
            return;
        std::vector<std::pair<std::string, std::string>> found;
        static const char *kRoots[] = {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"};
        for (const char *r : kRoots)
            scan_media_into(r, {"jpg", "jpeg", "png"}, found, 1);
        scan_media_into(psplay::data_root().c_str(), {"jpg", "jpeg", "png"}, found, 1);
        for (const auto &it : found)
            wall_list_.push_back(it.second);
        std::sort(wall_list_.begin(), wall_list_.end());
    }
    void wallpick_show(app::Feedback &feedback)
    {
        wall_list_.clear();
        wallpick_scan();
        wallpick_open_ = true;
        wallpick_sel_ = 0;
        wallpick_top_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void wallpick_apply(int idx, app::Feedback &feedback)
    {
        // idx 0 = nessuno (sfondo animato); idx-1 = immagine
        wallpaper_path_ = idx == 0 ? std::string() : wall_list_[static_cast<std::size_t>(idx - 1)];
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wallpaper.txt"), "wb"))
        {
            std::fprintf(f, "%s\\n", wallpaper_path_.c_str());
            std::fclose(f);
        }
        store_note_ = wallpaper_path_.empty() ? T("Wallpaper: off", "Sfondo: nessuno")
                                              : T("Wallpaper set", "Sfondo impostato");
        feedback.play(audio::Cue::open, 0.9f);
    }
    void update_wallpick(const InputFrame &input, app::Feedback &feedback)
    {
        const int n = static_cast<int>(wall_list_.size()) + 1; // +1 = "nessuno"
        const int cols = 4;
        if (input.nav == Direction::right && wallpick_sel_ < n - 1) ++wallpick_sel_;
        if (input.nav == Direction::left && wallpick_sel_ > 0) --wallpick_sel_;
        if (input.nav == Direction::down && wallpick_sel_ + cols < n) wallpick_sel_ += cols;
        if (input.nav == Direction::up && wallpick_sel_ - cols >= 0) wallpick_sel_ -= cols;
        if (input.nav != Direction::none) feedback.play(audio::Cue::focus, 0.8f);
        const int row = wallpick_sel_ / cols, rows_vis = 3;
        if (row < wallpick_top_) wallpick_top_ = row;
        else if (row >= wallpick_top_ + rows_vis) wallpick_top_ = row - rows_vis + 1;
        if (input.is_pressed(Action::confirm))
        {
            wallpick_apply(wallpick_sel_, feedback);
            wallpick_open_ = false;
        }
        if (input.is_pressed(Action::back))
        {
            wallpick_open_ = false;
            page_ate_back_ = true;
            feedback.play(audio::Cue::modal_close, 0.8f);
        }
    }
    void draw_wallpick(app::Frame &frame) const
    {
        if (!wallpick_open_)
            return;
        gfx::DrawList &list = frame.overlay;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.85f));
        ui::text(list, fonts.display, T("Choose wallpaper", "Scegli lo sfondo"), 120, 120, 44, kWhite);
        ui::text(list, fonts.regular, T("Cross: apply  \\xC2\\xB7  Circle: close", "Croce: applica  \\xC2\\xB7  Cerchio: chiudi"),
                 120, 168, 20, kWhite.with_alpha(0.55f));
        const int n = static_cast<int>(wall_list_.size()) + 1;
        const int cols = 4;
        const float cw = 400, ch = 225, gx = 30, gy = 30, x0 = 120, y0 = 220;
        auto &cc = psplay::CoverCache::get();
        for (int i = 0; i < n; ++i)
        {
            const int r = i / cols, c = i % cols;
            if (r < wallpick_top_ || r >= wallpick_top_ + 3) continue;
            const Rect cell{x0 + c * (cw + gx), y0 + (r - wallpick_top_) * (ch + gy), cw, ch};
            const bool sel = i == wallpick_sel_;
            if (i == 0)
            {
                list.rounded_rect(cell, 14, gfx::mix(Color::rgb(0x11162a), page_accent_, 0.3f));
                ui::text(list, fonts.semibold, T("None (animated)", "Nessuno (animato)"), cell.cx(), cell.cy() + 8, 24,
                         kWhite.with_alpha(0.8f), gfx::Align::center);
            }
            else
            {
                const std::string &p = wall_list_[static_cast<std::size_t>(i - 1)];
                std::uint32_t t = cc.texture_if_ready(p);
                if (!t) { cc.texture(p); list.rounded_rect(cell, 14, kWhite.with_alpha(0.06f)); }
                else list.image(t, cell, gfx::kFullUv, kWhite, 14.0f);
            }
            if (sel)
                list.bordered_rect(cell.inset(-3), 16, Color::rgb(0x000000, 0.0f), 3.5f, kWhite);
        }
    }
    void wallpaper_cycle(app::Feedback &feedback)
    {''')

# qualita' originale: il wallpaper applicato usa load_texture (piena risoluzione)
s = rep(s, '''        auto &cc = psplay::CoverCache::get();
        std::uint32_t t = cc.texture_if_ready(wallpaper_path_);
        if (!t) { cc.texture(wallpaper_path_); return; } // in coda, niente blocco del thread UI
        const float a = wall_mode_ == 2 ? 1.0f : 0.22f; // pieno o semitrasparente''',
        '''        // v8.00: qualita' originale (load_texture a piena risoluzione, cache propria,
        // decodificata una sola volta)
        const std::uint32_t t = psplay::load_texture(wallpaper_path_);
        if (!t) return;
        const float a = wall_mode_ == 2 ? 1.0f : 0.22f; // pieno o semitrasparente''')
save('src/concepts/psplay.cpp', s)
print('patch_v800_a_wallpicker: ok')
