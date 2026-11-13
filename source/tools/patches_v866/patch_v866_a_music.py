# v8.66 (a): Music - a Spotify-like player.
#  - The track list takes the left side; on the right a "Now playing" card (cover, title, album/artist, progress).
#  - Cross on a track opens a full-screen player: big cover in the centre, title, album and artist (from the folders),
#    progress bar with times, large previous / play-pause / next buttons with their keys, volume and play mode.
#    L1/R1 track, Left/Right seek 10 s, Up/Down volume, Cross play/pause, Square play mode, Triangle stop,
#    Circle back to the list. Cross on the track already playing opens the player without restarting it.
#  - Cover: cover.jpg / folder.jpg / front.jpg / AlbumArt.jpg / cover.png in the track's folder (embedded MP3 art is
#    not read yet), otherwise a gradient with the initial.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            music_list_.set_bounds({kMargin, 300, 1824 - kMargin, 620}); // v7.86: spazio per il miniplayer''',
        '''            music_list_.set_bounds({kMargin, 300, 1080, 620}); // v8.66: list on the left, "Now playing" on the right''')
s = rep(s, '''        if (activated && f >= 0 && f < static_cast<int>(music_.size()))
        {
            if (bgm_play(f, &feedback))
                feedback.play(audio::Cue::open, 0.9f);
        }''', '''        if (activated && f >= 0 && f < static_cast<int>(music_.size()))
        {
            if (bgm_on_ && f == bgm_idx_) { mu_np_ = true; feedback.play(audio::Cue::open, 0.9f); } // v8.66: already playing
            else if (bgm_play(f, &feedback)) { mu_np_ = true; feedback.play(audio::Cue::open, 0.9f); }
        }''')
m = re.search(r'    void update_music_page\(const InputFrame &input, app::Feedback &feedback\)\n    \{\n        PP_TRACE\("PsPlay::update_music_page"\);[^\n]*\n', s)
assert m
s = s[:m.end()] + '''        if (mu_np_) { mu_np_update(input, feedback); return; } // v8.66: full-screen player
''' + s[m.end():]
m = re.search(r'    void draw_music_page\(gfx::DrawList &list\) const\n    \{\n', s)
assert m
s = s[:m.end()] + '''        if (mu_np_ && bgm_on_) { draw_music_np(list); return; } // v8.66
''' + s[m.end():]
s = rep(s, '''        music_list_.draw(canvas);''', '''        music_list_.draw(canvas);
        draw_music_card(list); // v8.66: "Now playing" on the right''')
impl = r'''    // ================= v8.66: Spotify-like music player =================
    bool mu_np_ = false;
    mutable std::string mu_cover_dir_, mu_cover_file_;
    std::string mu_cover_of(const std::string &track) const
    {
        const std::string dir = track.substr(0, track.find_last_of('/'));
        if (dir == mu_cover_dir_) return mu_cover_file_;
        mu_cover_dir_ = dir;
        mu_cover_file_.clear();
        for (const char *n : {"cover.jpg", "folder.jpg", "front.jpg", "AlbumArt.jpg", "cover.png", "Cover.jpg", "Folder.jpg"})
            if (::access((dir + "/" + n).c_str(), R_OK) == 0) { mu_cover_file_ = dir + "/" + n; break; }
        return mu_cover_file_;
    }
    static std::string mu_title(const std::string &name)
    {
        const std::size_t d = name.find_last_of('.');
        return d != std::string::npos && name.size() - d <= 5 ? name.substr(0, d) : name;
    }
    static std::string mu_album_artist(const std::string &path) // "album  ·  artist" from the folders
    {
        std::string dir = path.substr(0, path.find_last_of('/'));
        const std::string album = dir.substr(dir.find_last_of('/') + 1);
        dir = dir.substr(0, dir.find_last_of('/'));
        const std::string artist = dir.substr(dir.find_last_of('/') + 1);
        auto generic = [](const std::string &x) {
            std::string l = x;
            for (char &c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return l.empty() || l == "music" || l == "musica" || l == "audio" || l == "ps_play" || l == "data" || l.rfind("usb", 0) == 0 || l == "mnt";
        };
        if (generic(album)) return "";
        return generic(artist) ? album : album + "  \xC2\xB7  " + artist;
    }
    void draw_mu_cover(gfx::DrawList &list, const Rect &r, float radius) const
    {
        const std::string cf = bgm_on_ ? mu_cover_of(bgm_path_) : std::string();
        std::uint32_t tex = 0;
        if (!cf.empty())
        {
            auto &cc = psplay::CoverCache::get();
            tex = cc.texture_if_ready(cf);
            if (!tex) cc.texture(cf);
        }
        list.shadow({r.x + 8, r.y + 24, r.w, r.h}, radius, 40, Color::rgb(0x000000, 0.6f));
        if (tex) { list.image(tex, r, gfx::kFullUv, kWhite, radius); return; }
        list.gradient_rect(r, radius, gfx::mix(page_accent_, kWhite, 0.15f), gfx::mix(page_accent_, Color::rgb(0x05070c), 0.65f));
        const std::string t = mu_title(bgm_name_);
        char ini[2] = {t.empty() ? '?' : static_cast<char>(std::toupper(static_cast<unsigned char>(t[0]))), 0};
        ui::text(list, context_.fonts.display, ini, r.cx(), r.cy() + r.h * 0.18f, r.h * 0.45f, kWhite.with_alpha(0.9f), gfx::Align::center);
    }
    void draw_music_card(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Rect card{1200, 300, 624, 620};
        list.rounded_rect(card, 24, Color::rgb(0x0b0e17, 0.85f));
        if (!bgm_on_)
        {
            ui::paragraph(list, fonts.regular, T("Choose a song and press X: the player opens here in full screen.",
                                                 "Scegli un brano e premi X: il lettore si apre a tutto schermo."),
                          card.x + 40, card.y + 280, 24, card.w - 80, 34, kWhite.with_alpha(0.5f), 3);
            return;
        }
        ui::text(list, fonts.semibold, T("NOW PLAYING", "IN RIPRODUZIONE"), card.x + 40, card.y + 52, 20, page_accent_, gfx::Align::left, 2.0f);
        draw_mu_cover(list, {card.cx() - 170, card.y + 80, 340, 340}, 20.0f);
        const std::string t = fonts.semibold.font ? fonts.semibold.font->fit(mu_title(bgm_name_), 28, card.w - 80) : mu_title(bgm_name_);
        ui::text(list, fonts.semibold, t.c_str(), card.cx(), card.y + 470, 28, kWhite, gfx::Align::center);
        ui::text(list, fonts.regular, mu_album_artist(bgm_path_).c_str(), card.cx(), card.y + 506, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
        const double pos = video_.position(), dur = video_.duration();
        const Rect pb{card.x + 40, card.y + 548, card.w - 80, 6};
        list.rounded_rect(pb, 3, kWhite.with_alpha(0.12f));
        if (dur > 0) list.rounded_rect({pb.x, pb.y, pb.w * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)), pb.h}, 3, page_accent_);
        ui::text(list, fonts.regular, (mmss(pos) + (dur > 0 ? "  /  " + mmss(dur) : "")).c_str(), card.cx(), card.y + 590, 18,
                 kWhite.with_alpha(0.55f), gfx::Align::center);
    }
    void draw_music_np(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        list.gradient_rect({0, 0, 1920, 1080}, 0, gfx::mix(page_accent_, Color::rgb(0x05070c), 0.72f), Color::rgb(0x05070c));
        draw_mu_cover(list, {960 - 270, 110, 540, 540}, 26.0f);
        const std::string t = fonts.display.font ? fonts.display.font->fit(mu_title(bgm_name_), 46, 1400) : mu_title(bgm_name_);
        ui::text(list, fonts.display, t.c_str(), 960, 726, 46, kWhite, gfx::Align::center);
        ui::text(list, fonts.regular, mu_album_artist(bgm_path_).c_str(), 960, 770, 24, kWhite.with_alpha(0.6f), gfx::Align::center);
        const double pos = video_.position(), dur = video_.duration();
        const Rect pb{510, 812, 900, 8};
        list.rounded_rect(pb, 4, kWhite.with_alpha(0.15f));
        const float fr = dur > 0 ? static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)) : 0.0f;
        if (fr > 0) list.rounded_rect({pb.x, pb.y, pb.w * fr, pb.h}, 4, kWhite);
        list.circle(pb.x + pb.w * fr, pb.y + 4, 10, kWhite);
        ui::text(list, fonts.regular, mmss(pos).c_str(), pb.x, pb.y + 40, 20, kWhite.with_alpha(0.6f));
        ui::text(list, fonts.regular, dur > 0 ? mmss(dur).c_str() : "--:--", pb.x + pb.w, pb.y + 40, 20, kWhite.with_alpha(0.6f), gfx::Align::right);
        // controls: previous, play/pause, next - with their keys
        const float cy = 928;
        const bool playing = !video_.paused();
        auto key = [&](const char *k, float x) { ui::text(list, fonts.semibold, k, x, cy + 74, 18, kWhite.with_alpha(0.45f), gfx::Align::center); };
        for (int side = -1; side <= 1; side += 2) // previous (-1) and next (+1)
        {
            const float x = 960 + side * 170;
            list.circle(x, cy, 40, kWhite.with_alpha(0.10f));
            const float d = static_cast<float>(side);
            const float tri[6] = {x + d * 14, cy, x - d * 10, cy - 16, x - d * 10, cy + 16};
            list.polygon(tri, 3, kWhite);
            list.rounded_rect({x + d * 14 - (side > 0 ? 0 : 5), cy - 16, 5, 32}, 2, kWhite);
            key(side < 0 ? "L1" : "R1", x);
        }
        list.circle(960, cy, 58, kWhite);
        if (playing) { list.rounded_rect({946 - 8, cy - 22, 11, 44}, 3, Color::rgb(0x05070c)); list.rounded_rect({961 + 2, cy - 22, 11, 44}, 3, Color::rgb(0x05070c)); }
        else { const float tri[6] = {948, cy - 24, 948, cy + 24, 980, cy}; list.polygon(tri, 3, Color::rgb(0x05070c)); }
        key("X", 960);
        // play mode (left) and volume (right)
        const char *modes[3] = {T("In order", "In ordine"), T("Shuffle", "Casuale"), T("Repeat song", "Ripeti brano")};
        ui::text(list, fonts.semibold, mu_mode_ >= 0 && mu_mode_ < 3 ? modes[mu_mode_] : "Mix", 520, cy + 8, 22,
                 mu_mode_ == 0 ? kWhite.with_alpha(0.5f) : page_accent_, gfx::Align::left);
        key(T("Square", "Quadrato"), 560);
        const int mv = context_.settings.music_volume;
        const Rect vb{1270, cy - 4, 140, 8};
        list.rounded_rect(vb, 4, kWhite.with_alpha(0.15f));
        list.rounded_rect({vb.x, vb.y, vb.w * mv / 10.0f, vb.h}, 4, kWhite);
        key(T("Up/Down: volume", "Su/Giu': volume"), 1340);
        draw_hint_line(list, fonts.regular, T("L1/R1: track  \xC2\xB7  Left/Right: seek  \xC2\xB7  Triangle: stop  \xC2\xB7  Circle: song list",
                                              "L1/R1: brano  \xC2\xB7  Sx/Dx: avanti/indietro  \xC2\xB7  Triangolo: ferma  \xC2\xB7  Cerchio: elenco"),
                       960, 1050, 19, kWhite.with_alpha(0.45f), gfx::Align::center);
    }
    void mu_np_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!bgm_on_) { mu_np_ = false; return; }
        if (input.is_pressed(Action::back)) { mu_np_ = false; page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); return; }
        if (input.is_pressed(Action::page_next)) bgm_skip(1, &feedback);
        if (input.is_pressed(Action::page_prev)) bgm_skip(-1, &feedback);
        if (input.is_pressed(Action::confirm)) { video_.set_paused(!video_.paused()); feedback.play(audio::Cue::toggle, 0.85f); }
        if (input.is_pressed(Action::west)) { mu_mode_ = (mu_mode_ + 1) % 3; feedback.play(audio::Cue::toggle, 0.85f); }
        if (input.is_pressed(Action::north)) { bgm_stop(); mu_np_ = false; feedback.play(audio::Cue::back, 0.8f); return; }
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            const double d = video_.duration();
            double t = video_.position() + (input.nav == Direction::right ? 10.0 : -10.0);
            if (d > 0) t = std::min(t, d - 1.0);
            video_.seek_to(std::max(0.0, t));
            feedback.play(audio::Cue::focus, 0.7f);
        }
        if (input.nav == Direction::up || input.nav == Direction::down)
        {
            int &mv = context_.settings.music_volume;
            mv = std::clamp(mv + (input.nav == Direction::up ? 1 : -1), 0, 10);
            if (context_.mixer) { const float g = mv / 10.0f; context_.mixer->set_stream_gain(0, g, 0.05f); context_.mixer->set_stream_gain(1, g, 0.05f); }
            context_.settings_changed = true;
            feedback.play(audio::Cue::focus, 0.8f);
        }
    }
'''
s = rep(s, '    // ================= v8.64: every played video goes to Recent =================', impl + '    // ================= v8.64: every played video goes to Recent =================')
save('src/concepts/psplay.cpp', s)
print('patch_v866_a_music: ok')
