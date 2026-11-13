# v8.85 (a): new animated backgrounds and new switches.
#  Backgrounds (Customization > Background > Animated background), drawn with the draw list (no new GPU shader):
#   8 Depth - the last game's art on two layers drifting at different speeds; 9 Sky - colours, sun or moon, stars and clouds
#   from the real local time; 10 Particles - glowing particles rising in the theme colours; 11 Matrix - falling glyph
#   columns. Shader backdrop off for these.
#  Switches: Start on the last page (General; restores the last section opened, not players), Confirm before deleting
#   (General; Gallery and PKG deletes - off deletes at once), Play the next episode automatically (Video & subs; off: the
#   card waits for Cross), Clock at the top (Customization > Theme; top right, hidden in players and games). Saved in
#   config/switches.txt. The interface-sounds switch already exists as Interface volume (0 = off).
#  Fix: the delete confirmation title was hard-coded Italian.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# ---- background range 0..11
s = rep(s, '''if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 7); // v8.16: 7 = last game''',
           '''if (std::fscanf(f, "%d", &v) == 1) anim_bg_ = std::clamp(v, 0, 11); // v8.16: 7 = last game; v8.85: 8..11''')
s = rep(s, '''{T("Animated background", "Sfondo animato"), &anim_bg_, 0, 7, nullptr}, // v7.90; v8.16: + last game''',
           '''{T("Animated background", "Sfondo animato"), &anim_bg_, 0, 11, nullptr}, // v7.90; v8.16: + last game; v8.85: + 4''')
s = rep(s, '''else if (k == "anim") anim_bg_ = std::clamp(std::atoi(val.c_str()), 0, 7);''',
           '''else if (k == "anim") anim_bg_ = std::clamp(std::atoi(val.c_str()), 0, 11);''')
s = rep(s, '''            std::snprintf(rows[51].value, 32, "%s", anim_bg_ == 7 ? T("Last game", "Ultimo gioco") // v8.16
                                                                 : kBgN[std::clamp(anim_bg_, 0, 6)]);''',
           '''            std::snprintf(rows[51].value, 32, "%s", anim_bg_ == 7 ? T("Last game", "Ultimo gioco") // v8.16
                                                    : anim_bg_ == 8 ? T("Depth", "Profondita'")             // v8.85
                                                    : anim_bg_ == 9 ? T("Sky", "Cielo")
                                                    : anim_bg_ == 10 ? T("Particles", "Particelle")
                                                    : anim_bg_ == 11 ? "Matrix"
                                                                 : kBgN[std::clamp(anim_bg_, 0, 6)]);''')
s = rep(s, '''        frame.backdrop.mode = wall_full_cover() ? gfx::BackdropMode::none : kBg[std::clamp(anim_bg_, 0, 6)];''',
           '''        frame.backdrop.mode = (wall_full_cover() || anim_bg_ >= 8) ? gfx::BackdropMode::none : kBg[std::clamp(anim_bg_, 0, 6)]; // v8.85: 8.. drawn here''')
s = rep(s, '''        PP_TRACE("PsPlay::draw_wallpaper"); // v8.30: flight recorder''', '''        PP_TRACE("PsPlay::draw_wallpaper"); // v8.30: flight recorder
        if (anim_bg_ >= 8 && (wall_mode_ == 0 || wallpaper_path_.empty())) { draw_bg_extra(list); return; } // v8.85''')
# ---- switches: settings rows 90..93
s = rep(s, '''            {T("New emulator cores (Genesis Plus GX, Gambatte)", "Nuovi core emulatori (Genesis Plus GX, Gambatte)"), &tool_row_, 0, 0, kJbNames}, // v8.84''', '''            {T("New emulator cores (Genesis Plus GX, Gambatte)", "Nuovi core emulatori (Genesis Plus GX, Gambatte)"), &tool_row_, 0, 0, kJbNames}, // v8.84
            {T("Start on the last page", "Avvia sull'ultima pagina"), &start_last_, 0, 1, kOnOff},                 // v8.85
            {T("Play the next episode automatically", "Episodio successivo automatico"), &nextep_auto_, 0, 1, kOnOff}, // v8.85
            {T("Confirm before deleting", "Conferma prima di eliminare"), &confirm_del_, 0, 1, kOnOff},           // v8.85
            {T("Clock at the top", "Orologio in alto"), &show_clock_, 0, 1, kOnOff},                               // v8.85''')
s = rep(s, '''            {2, 100, 101, 102, 103, 50, 19, 30, -1},                  // general''', '''            {2, 100, 101, 102, 103, 50, 19, 90, 92, 30, -1},          // general (v8.85: + start on last page, confirm delete)''')
s = rep(s, '''            {107, 108, 13, 15, -1},                                   // video & subs''', '''            {107, 108, 13, 15, 91, -1},                               // video & subs (v8.85: + next episode)''')
s = rep(s, '''        {73, 74, 38, -1},                   // 113 Theme''', '''        {73, 74, 38, 93, -1},               // 113 Theme (v8.85: + clock)''')
s = rep(s, '''        Row rows[90]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores''', '''        Row rows[94]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches''')
s = rep(s, '''        rows[88] = {T("High contrast", "Alto contrasto"), ""}; // v8.82 (ON/OFF pill)''', '''        rows[90] = {T("Start on the last page", "Avvia sull'ultima pagina"), ""}; // v8.85
        rows[91] = {T("Play the next episode automatically", "Episodio successivo automatico"), ""}; // v8.85
        rows[92] = {T("Confirm before deleting", "Conferma prima di eliminare"), ""}; // v8.85
        rows[93] = {T("Clock at the top", "Orologio in alto"), ""}; // v8.85
        { // v8.85: switch values (ON/OFF pills)
            const int val[4] = {start_last_, nextep_auto_, confirm_del_, show_clock_};
            for (int k = 0; k < 4; ++k)
            {
                std::snprintf(rows[90 + k].value, 32, "%s", kOnOff[val[k] ? 1 : 0]);
                rows[90 + k].toggle = val[k] ? 1 : 0;
            }
        }
        rows[88] = {T("High contrast", "Alto contrasto"), ""}; // v8.82 (ON/OFF pill)''')
s = rep(s, '''            if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "rb")) // v8.77''', '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/switches.txt"), "rb")) // v8.85
            {
                int a = 0, b = 1, c = 1, d = 0;
                if (std::fscanf(sf, "%d %d %d %d", &a, &b, &c, &d) == 4) { start_last_ = a != 0; nextep_auto_ = b != 0; confirm_del_ = c != 0; show_clock_ = d != 0; }
                std::fclose(sf);
            }
            if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "rb")) // v8.77''')
# ---- per-frame: save switches when changed, start page, last page record
s = rep(s, '''        nav_track();         // v8.82 (c): page history, the home included''', '''        nav_track();         // v8.82 (c): page history, the home included
        switches_tick(feedback); // v8.85: save the switches when they change; start on the last page''')
s = rep(s, '''        nav_seen_ = page_;
        nav_popping_ = false;
    }
    void nav_tick(const InputFrame &input, app::Feedback &feedback)''', '''        nav_seen_ = page_;
        nav_popping_ = false;
        if (start_ok(page_)) // v8.85: remembered for "Start on the last page"
            if (FILE *lf = std::fopen(psplay::dp("/data/ps_play/config/last_page.txt"), "wb")) { std::fprintf(lf, "%d\\n", static_cast<int>(page_)); std::fclose(lf); }
    }
    void nav_tick(const InputFrame &input, app::Feedback &feedback)''')
# ---- next episode
s = rep(s, '''        nextep_t_ -= dt;
        if (nextep_t_ <= 0) nextep_play(feedback);''', '''        if (nextep_auto_) // v8.85: off - the card waits for Cross
        {
            nextep_t_ -= dt;
            if (nextep_t_ <= 0) nextep_play(feedback);
        }''')
s = rep(s, '''        std::snprintf(t, sizeof(t), T("Next episode in %d s", "Prossimo episodio tra %d s"), static_cast<int>(nextep_t_) + 1);''',
           '''        if (nextep_auto_) std::snprintf(t, sizeof(t), T("Next episode in %d s", "Prossimo episodio tra %d s"), static_cast<int>(nextep_t_) + 1);
        else std::snprintf(t, sizeof(t), "%s", T("Next episode ready - Cross to play", "Prossimo episodio pronto - Croce per avviarlo")); // v8.85''')
# ---- confirm before deleting
s = rep(s, '''    void aux_confirm_delete(const std::string &path, int action, app::Feedback &feedback)
    {
        aux_target_ = path;
        aux_action_ = action;
        ui::DialogContent c;
        c.icon = ui::StatusKind::danger;
        c.title = "Eliminare \\"" + path.substr(path.rfind('/') + 1) + "\\"?";''', '''    void aux_confirm_delete(const std::string &path, int action, app::Feedback &feedback)
    {
        aux_target_ = path;
        aux_action_ = action;
        if (!confirm_del_) { aux_do_delete(feedback); return; } // v8.85: Confirm before deleting = off
        ui::DialogContent c;
        c.icon = ui::StatusKind::danger;
        c.title = "Delete \\"" + path.substr(path.rfind('/') + 1) + "\\"?"; // v8.85: was hard-coded Italian''')
s = rep(s, '''            if (aux_dialog_.handle(input, feedback) == ui::Event::activated && aux_dialog_.choice() == 1)
            {
                const bool ok = ::remove(aux_target_.c_str()) == 0;''', '''            if (aux_dialog_.handle(input, feedback) == ui::Event::activated && aux_dialog_.choice() == 1)
                aux_do_delete(feedback); // v8.85: shared with "Confirm before deleting" off
            return true;
        }
        return aux_handle_menu(input, feedback);
    }
    void aux_do_delete(app::Feedback &feedback)
    {
            {
                const bool ok = ::remove(aux_target_.c_str()) == 0;''')
s = rep(s, '''                feedback.play(ok ? audio::Cue::back : audio::Cue::error, 0.8f);
            }
            return true;
        }
        if (aux_menu_.is_open())''', '''                feedback.play(ok ? audio::Cue::back : audio::Cue::error, 0.8f);
            }
    }
    bool aux_handle_menu(const InputFrame &input, app::Feedback &feedback)
    {
        if (aux_menu_.is_open())''')
# ---- clock
s = rep(s, '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held''', '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held
        draw_clock(frame.overlay); // v8.85: Clock at the top''')
impl = r'''    // ================= v8.85: switches and new animated backgrounds =================
    int start_last_ = 0, nextep_auto_ = 1, confirm_del_ = 1, show_clock_ = 0;
    int sw_last_ = -1;
    bool start_done_ = false;
    static bool start_ok(Page p)
    {
        switch (p)
        {
        case Page::files: case Page::games: case Page::shop: case Page::streaming: case Page::settings: case Page::services:
        case Page::downloads: case Page::torrent: case Page::iptv: case Page::pkg: case Page::payloads: case Page::stremio:
        case Page::gallery: case Page::music: case Page::emulators: case Page::recenti: case Page::dlna: case Page::saves:
        case Page::trophies: case Page::about: case Page::winepc: case Page::news:
            return true;
        default:
            return false;
        }
    }
    void switches_tick(app::Feedback &feedback)
    {
        const int sw = (start_last_ ? 1 : 0) | (nextep_auto_ ? 2 : 0) | (confirm_del_ ? 4 : 0) | (show_clock_ ? 8 : 0);
        if (sw != sw_last_)
        {
            if (sw_last_ >= 0)
            {
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/switches.txt"), "wb"))
                { std::fprintf(f, "%d %d %d %d\n", start_last_ ? 1 : 0, nextep_auto_ ? 1 : 0, confirm_del_ ? 1 : 0, show_clock_ ? 1 : 0); std::fclose(f); }
            }
            sw_last_ = sw;
        }
        if (!start_done_)
        {
            start_done_ = true;
            if (start_last_ && page_ == Page::home)
                if (FILE *lf = std::fopen(psplay::dp("/data/ps_play/config/last_page.txt"), "rb"))
                {
                    int p = -1;
                    const bool got = std::fscanf(lf, "%d", &p) == 1;
                    std::fclose(lf);
                    if (got && start_ok(static_cast<Page>(p)))
                    {
                        PPL_I("ui", "start on the last page: %d", p);
                        open_page(static_cast<Page>(p), feedback);
                    }
                }
        }
    }
    void draw_clock(gfx::DrawList &list) const
    {
        if (!show_clock_ || page_ == Page::video || page_ == Page::player || page_ == Page::emuplay || saver_active()) return;
        if (page_ == Page::home && notif_entries().size() >= 5) return; // the top-right notification column is in use
        char hm[8];
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::strftime(hm, sizeof(hm), "%H:%M", &lt);
        const ui::Fonts &fonts = context_.fonts;
        const float w = fonts.semibold.measure(hm, 24.0f) + 32.0f;
        const Rect r{1860.0f - w, 18.0f, w, 40.0f};
        list.rounded_rect(r, 20, Color::rgb(0x000000, 0.45f));
        ui::text(list, fonts.semibold, hm, r.cx(), r.cy() + 8, 24, kWhite.with_alpha(0.92f), gfx::Align::center);
    }
    static Color bg_mix(std::uint32_t a, std::uint32_t b, float t)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        auto ch = [&](int sh) { return static_cast<std::uint32_t>(((a >> sh) & 0xFF) * (1.0f - t) + ((b >> sh) & 0xFF) * t + 0.5f); };
        return Color::rgb((ch(16) << 16) | (ch(8) << 8) | ch(0));
    }
    void draw_bg_extra(gfx::DrawList &list) const
    {
        const float W = 1920.0f, H = 1080.0f;
        const float t = static_cast<float>(clock_);
        auto hash = [](unsigned x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; };
        auto rnd = [&](unsigned i, unsigned k) { return static_cast<float>(hash(i * 2654435761U + k * 97U + 13U) & 0xFFFFFFu) / 16777216.0f; };
        if (anim_bg_ == 8) // Depth: the last game's art on two drifting layers
        {
            if (last_game_.empty())
                if (FILE *lf = std::fopen(psplay::dp("/data/ps_play/config/last_game.txt"), "rb"))
                {
                    char b[32] = {0};
                    if (std::fgets(b, sizeof(b), lf)) { b[std::strcspn(b, "\r\n")] = 0; const_cast<PsPlay *>(this)->last_game_ = b; }
                    std::fclose(lf);
                }
            std::uint32_t tex = 0;
            if (!last_game_.empty())
            {
                const std::string &art = hero_art(last_game_);
                auto &cc = psplay::CoverCache::get();
                tex = cc.texture_hd_if_ready(art);
                if (!tex) { tex = cc.texture_if_ready(art); if (!art.empty()) cc.request_hd(art); }
            }
            if (tex)
            {
                const float dx = std::sin(t * 0.05f) * 40.0f, dy = std::cos(t * 0.037f) * 24.0f;
                list.rounded_rect({0, 0, W, H}, 0, Color::rgb(0x000000));
                list.image(tex, {-170.0f - dx * 0.5f, -96.0f - dy * 0.5f, W + 340.0f, H + 192.0f}, gfx::kFullUv, kWhite.with_alpha(0.45f), 0.0f); // far, slower
                list.image(tex, {-60.0f + dx, -34.0f + dy, W + 120.0f, H + 68.0f}, gfx::kFullUv, kWhite.with_alpha(0.62f), 0.0f);            // near
                list.gradient_rect({0, 0, W, H * 0.35f}, 0, Color::rgb(0x000000, 0.55f), Color::rgb(0x000000, 0.0f));
                list.gradient_rect({0, H * 0.55f, W, H * 0.45f}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.7f));
                return;
            }
            // no art yet: particles meanwhile
        }
        if (anim_bg_ == 9) // Sky from the real local time
        {
            const std::time_t now = std::time(nullptr);
            std::tm lt{};
            localtime_r(&now, &lt);
            const float h = lt.tm_hour + lt.tm_min / 60.0f + lt.tm_sec / 3600.0f;
            static const float kH[] = {0.0f, 5.0f, 6.5f, 8.0f, 16.0f, 18.5f, 20.0f, 22.0f, 24.0f};
            static const std::uint32_t kTop[] = {0x050814, 0x0a1030, 0x3a4a8c, 0x3d7cc9, 0x3a78c4, 0x40306e, 0x1a1640, 0x070b1d, 0x050814};
            static const std::uint32_t kBot[] = {0x0d1430, 0x2a2350, 0xf2a65a, 0xa9d4f5, 0xb4dcf7, 0xf08a5d, 0x4a2c5e, 0x101a3a, 0x0d1430};
            int k = 0;
            while (k < 7 && h >= kH[k + 1]) ++k;
            const float f = (h - kH[k]) / (kH[k + 1] - kH[k]);
            list.gradient_rect({0, 0, W, H}, 0, bg_mix(kTop[k], kTop[k + 1], f), bg_mix(kBot[k], kBot[k + 1], f));
            const float night = std::clamp(h < 12.0f ? (6.0f - h) / 1.5f : (h - 19.5f) / 1.5f, 0.0f, 1.0f);
            for (unsigned i = 0; i < 140 && night > 0.01f; ++i)
            {
                const float a = night * (0.35f + 0.45f * (0.5f + 0.5f * std::sin(t * (0.8f + rnd(i, 5)) + i)));
                list.circle(rnd(i, 1) * W, rnd(i, 2) * H * 0.75f, 1.0f + rnd(i, 3) * 1.4f, Color::rgb(0xffffff, a));
            }
            if (h > 6.0f && h < 19.0f) // the sun on its arc
            {
                const float p = (h - 6.0f) / 13.0f, x = 200.0f + p * 1520.0f, y = 900.0f - std::sin(3.14159f * p) * 700.0f;
                list.circle(x, y, 150.0f, Color::rgb(0xfff2c0, 0.08f));
                list.circle(x, y, 95.0f, Color::rgb(0xfff2c0, 0.14f));
                list.circle(x, y, 58.0f, Color::rgb(0xffe9a8, 0.92f));
            }
            else // the moon
            {
                const float hn = h < 12.0f ? h + 24.0f : h, p = (hn - 19.0f) / 11.0f;
                const float x = 200.0f + p * 1520.0f, y = 900.0f - std::sin(3.14159f * p) * 640.0f;
                list.circle(x, y, 80.0f, Color::rgb(0xdfe6f5, 0.08f));
                list.circle(x, y, 40.0f, Color::rgb(0xe8ecf5, 0.85f));
            }
            for (unsigned i = 0; i < 6; ++i) // clouds drifting
            {
                const float cw = 260.0f + rnd(i, 7) * 260.0f, x = std::fmod(rnd(i, 8) * (W + 700.0f) + t * (6.0f + rnd(i, 9) * 8.0f), W + 700.0f) - 350.0f;
                const float y = 90.0f + rnd(i, 10) * 380.0f, a = 0.05f + 0.07f * (1.0f - night);
                list.rounded_rect({x, y, cw, 54.0f}, 27.0f, Color::rgb(0xffffff, a));
                list.rounded_rect({x + cw * 0.18f, y - 26.0f, cw * 0.46f, 60.0f}, 30.0f, Color::rgb(0xffffff, a));
            }
            return;
        }
        if (anim_bg_ == 11) // Matrix: falling glyph columns
        {
            list.rounded_rect({0, 0, W, H}, 0, Color::rgb(0x000a02));
            static const char kG[] = "0123456789ABCDEF<>=+*:#$%&";
            const ui::Fonts &fonts = context_.fonts;
            for (unsigned c = 0; c < 48; ++c)
            {
                const float speed = 5.0f + rnd(c, 1) * 9.0f, len = 8.0f + rnd(c, 2) * 8.0f;
                const float head = std::fmod(rnd(c, 3) * 40.0f + t * speed, 27.0f + len);
                for (int k2 = 0; k2 < static_cast<int>(len); ++k2)
                {
                    const int row = static_cast<int>(head) - k2;
                    if (row < 0 || row >= 27) continue;
                    const float a = std::pow(1.0f - static_cast<float>(k2) / len, 1.5f);
                    const char g[2] = {kG[hash(c * 131U + static_cast<unsigned>(row) * 7U + static_cast<unsigned>(t * 6.0f + c)) % (sizeof(kG) - 1)], 0};
                    ui::text(list, fonts.regular, g, c * 40.0f + 20.0f, row * 40.0f + 30.0f, 26, k2 == 0 ? Color::rgb(0xd8ffe0, 0.95f) : Color::rgb(0x22ff66, a * 0.8f), gfx::Align::center);
                }
            }
            return;
        }
        // 10 Particles (and Depth without art): glowing particles rising
        list.gradient_rect({0, 0, W, H}, 0, palette_[0].value(), Color::rgb(0x02030a));
        const Color acc = palette_[1].value();
        for (unsigned i = 0; i < 110; ++i)
        {
            const float sp = 12.0f + rnd(i, 2) * 28.0f;
            const float y = H + 30.0f - std::fmod(rnd(i, 3) * 1200.0f + t * sp, H + 60.0f);
            const float x = rnd(i, 1) * W + std::sin(t * 0.3f + i) * 20.0f, r = 1.5f + rnd(i, 4) * 3.5f;
            const float a = 0.25f + 0.5f * (0.5f + 0.5f * std::sin(t * 1.3f + i * 1.7f));
            const Color col = (i % 3 == 0) ? acc : kWhite;
            list.circle(x, y, r * 3.0f, col.with_alpha(a * 0.12f));
            list.circle(x, y, r, col.with_alpha(a));
        }
    }
'''
s = rep(s, '    // ================= v8.84', impl + '    // ================= v8.84', 0) if '    // ================= v8.84' in s else rep(s, '    // ================= v8.83: emulator video options =================', impl + '    // ================= v8.83: emulator video options =================')
save('src/concepts/psplay.cpp', s)
print('patch_v885_a_bg_switches: ok')
