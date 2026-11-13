# v8.76 (b): the home hero, redesigned - a transparent "live deck" for the focused tile.
#  - No panel and no tile icon: a very light scrim from the left only for legibility; on the right an ambient picture
#    (the game's art, the song's cover, the top story's photo) fading into the wallpaper.
#  - Kicker (section), big title, a live status line, then a module with real data of the page the tile opens: game art
#    and version; now playing with progress or recent listening; recent / streaming / IPTV covers; live download and
#    torrent bars; the first news with photos; gallery photos; ROMs per console; Wine and saved PCs; DLNA last command.
#  - Quick actions you can use from the home: Down from the tiles enters them, Left/Right choose, Cross runs, Up or Circle go
#    back. Play a game straight away, pause / next song, open the player, resume the last thing watched, read the top story,
#    Homebrew Shop, Moonlight, Remote desktop, voice commands on/off - and Open (the tile's page).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
a = s.index('    void draw_hero(gfx::DrawList &list) const\n    {')
b = s.index('    // ---------------- draw: pagine ----------------', a)
s = s[:a] + r'''    // ================= v8.76: the hero - a transparent live deck with quick actions =================
    enum HeroId { kHeroOpen = 1, kHeroPlay, kHeroResume, kHeroMusic, kHeroNext, kHeroPlayer, kHeroRead, kHeroShop, kHeroMoon, kHeroVnc, kHeroVoice };
    struct HeroAct { std::string label; int id; std::string arg; };
    struct HeroThumb { std::string img, caption; };
    struct HeroBar { std::string label, right; float frac; };
    struct HeroInfo
    {
        std::string kicker, title, status, bg;
        std::vector<HeroThumb> thumbs;
        std::vector<HeroBar> bars;
        std::vector<std::string> lines;
        std::vector<HeroAct> acts;
    };
    bool hero_focus_ = false, hero_force_tap_ = false;
    int hero_sel_ = 0;
    mutable std::map<std::string, std::string> hero_ver_;
    static bool hero_is_tid(const std::string &d) { return d.size() == 9 && d[0] >= 'A' && d[0] <= 'Z' && d[4] >= '0' && d[4] <= '9'; }
    HeroInfo hero_build(const Tile &tile) const
    {
        HeroInfo h;
        h.kicker = ui::upper(tabs_[static_cast<std::size_t>(std::clamp(tab_, 0, static_cast<int>(tabs_.size()) - 1))].title);
        h.title = tile_label(tile);
        const std::string open = std::string(T("Open ", "Apri ")) + tile_label(tile);
        auto hist_thumbs = [&](bool streams_only) {
            for (int i = 0; i < static_cast<int>(history_.size()) && h.thumbs.size() < 5; ++i)
            {
                const auto &e = history_[static_cast<std::size_t>(i)];
                const bool remote = e.second.rfind("http", 0) == 0;
                if (streams_only && !remote) continue;
                std::string img = remote ? psplay::cover_path(e.second) : e.second;
                h.thumbs.push_back({img, e.first});
            }
        };
        if (hero_is_tid(tile.data)) // one installed game
        {
            const std::string &tid = tile.data;
            for (const char *p : {"/pic1.png", "/pic0.png"})
                if (h.bg.empty() && ::access(("/user/appmeta/" + tid + p).c_str(), R_OK) == 0) h.bg = "/user/appmeta/" + tid + p;
            auto it = hero_ver_.find(tid);
            if (it == hero_ver_.end()) it = hero_ver_.emplace(tid, gd_installed_ver(tid)).first;
            h.status = std::string(tid.rfind("CUSA", 0) == 0 ? T("PS4 game", "Gioco PS4") : T("PS5 game", "Gioco PS5")) + "  \xC2\xB7  " + tid +
                       (it->second.empty() ? std::string() : "  \xC2\xB7  v" + it->second);
            const std::string bk = hero_backup(tid);
            h.lines.push_back(bk.empty() ? T("No save backup on USB yet", "Nessun backup dei salvataggi su USB") : std::string(T("Last save backup: ", "Ultimo backup dei salvataggi: ")) + bk);
            h.acts = {{T("Play", "Gioca"), kHeroPlay, tid}, {T("Trophies, saves, cheats", "Trofei, salvataggi, cheat"), kHeroOpen, ""}};
            return h;
        }
        switch (tile.page)
        {
        case Page::music:
            if (bgm_on_)
            {
                const double pos = video_.position(), dur = video_.duration();
                h.status = std::string(video_.paused() ? T("Paused: ", "In pausa: ") : T("Now playing: ", "In riproduzione: ")) + mu_title(bgm_name_);
                h.bars.push_back({mu_album_artist(bgm_path_), mmss(pos) + (dur > 0 ? " / " + mmss(dur) : ""), dur > 0 ? static_cast<float>(pos / dur) : 0.0f});
                h.bg = mu_cover_of(bgm_path_);
                h.acts = {{video_.paused() ? T("Play", "Riproduci") : T("Pause", "Pausa"), kHeroMusic, ""}, {T("Next", "Avanti"), kHeroNext, ""},
                          {T("Player", "Lettore"), kHeroPlayer, ""}, {open, kHeroOpen, ""}};
            }
            else
            {
                h.status = music_.empty() ? T("Your music from USB and /data/ps_play", "La tua musica da USB e /data/ps_play")
                                          : std::to_string(music_.size()) + T(" songs", " brani");
                for (int i = 0; i < static_cast<int>(history_.size()) && h.lines.size() < 3; ++i)
                    if (fm_type(history_[static_cast<std::size_t>(i)].second, false) == FType::audio) h.lines.push_back(mu_title(history_[static_cast<std::size_t>(i)].first));
                h.acts = {{T("Shuffle all", "Casuale"), kHeroMusic, ""}, {open, kHeroOpen, ""}};
            }
            break;
        case Page::recenti:
            hist_thumbs(false);
            h.status = history_.empty() ? T("Nothing watched yet", "Ancora niente") : std::string(T("Last: ", "Ultimo: ")) + history_[0].first;
            if (!history_.empty()) h.acts.push_back({T("Resume", "Riprendi"), kHeroResume, "0"});
            h.acts.push_back({open, kHeroOpen, ""});
            break;
        case Page::streaming:
        case Page::stremio:
        case Page::iptv:
        case Page::browser:
            hist_thumbs(true);
            h.status = tile_tagline(tile);
            for (int i = 0; i < static_cast<int>(history_.size()); ++i)
                if (history_[static_cast<std::size_t>(i)].second.rfind("http", 0) == 0)
                {
                    h.acts.push_back({std::string(T("Resume ", "Riprendi ")) + history_[static_cast<std::size_t>(i)].first.substr(0, 28), kHeroResume, std::to_string(i)});
                    break;
                }
            h.acts.push_back({open, kHeroOpen, ""});
            break;
        case Page::downloads:
        {
            pp_dl_info info[PP_DL_MAX_ITEMS];
            const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
            int act = 0, done = 0, bad = 0;
            for (int i = 0; i < n; ++i)
            {
                const pp_dl_info &d = info[i];
                if (d.state == PP_DL_DONE) ++done; else if (d.state == PP_DL_ERROR || d.state == 5) ++bad; else ++act;
                if (d.state != PP_DL_DONE && d.state != PP_DL_ERROR && d.state != 5 && h.bars.size() < 4)
                    h.bars.push_back({d.label[0] ? d.label : d.dest, d.total > 0 ? std::to_string(static_cast<int>(100.0 * d.have / d.total)) + "%" : "",
                                      d.total > 0 ? static_cast<float>(d.have) / static_cast<float>(d.total) : 0.0f});
            }
            h.status = std::to_string(act) + T(" in progress", " in corso") + "  \xC2\xB7  " + std::to_string(done) + T(" completed", " completati") +
                       "  \xC2\xB7  " + std::to_string(bad) + T(" failed", " falliti");
            h.acts = {{open, kHeroOpen, ""}};
            break;
        }
        case Page::torrent:
        {
            int nact = 0;
            for (int sl = 0; sl < 3; ++sl)
            {
                pp_bt_dl_status st;
                if (psplay::bt_slot_status(sl, &st) != 0) continue;
                ++nact;
                h.bars.push_back({st.name[0] ? st.name : "Torrent", std::to_string(st.progress) + "%  \xC2\xB7  " + std::to_string(st.peers_connected) + " peers",
                                  st.progress / 100.0f});
            }
            h.status = nact ? std::to_string(nact) + T(" torrent(s) active", " torrent attivi") : T("No active torrents", "Nessun torrent attivo");
            h.acts = {{open, kHeroOpen, ""}};
            break;
        }
        case Page::news:
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(nw_mx_));
            for (std::size_t i = 0; i < nw_items_.size() && h.thumbs.size() < 4; ++i) h.thumbs.push_back({nw_items_[i].img, nw_items_[i].title});
            if (!nw_items_.empty())
            {
                h.status = nw_items_[0].title;
                h.bg = nw_items_[0].img;
                h.acts.push_back({T("Read the top story", "Leggi la notizia principale"), kHeroRead, nw_items_[0].link});
            }
            else h.status = nw_state_.load() == 1 ? T("Loading the news...", "Carico le notizie...") : T("PS5 and PS4 scene news", "Notizie della scena PS5 e PS4");
            h.acts.push_back({open, kHeroOpen, ""});
            break;
        }
        case Page::gallery:
            for (std::size_t i = 0; i < albums_.size() && h.thumbs.size() < 5; ++i)
                if (!albums_[i].second.empty()) h.thumbs.push_back({albums_[i].second.front(), albums_[i].first});
            h.status = albums_.empty() ? T("Photos by album from the console and USB", "Foto per album da console e USB") : std::to_string(albums_.size()) + T(" albums", " album");
            h.acts = {{open, kHeroOpen, ""}};
            break;
        case Page::emulators:
        {
            int roms = 0;
            for (const Emu &e : emus_)
            {
                roms += e.roms;
                if (e.roms > 0 && h.lines.size() < 4) h.lines.push_back(e.name + "  \xC2\xB7  " + std::to_string(e.roms) + T(" games", " giochi"));
            }
            h.status = emus_.empty() ? tile_tagline(tile) : std::to_string(roms) + T(" games on ", " giochi su ") + std::to_string(emus_.size()) + T(" consoles", " console");
            h.acts = {{open, kHeroOpen, ""}, {T("Homebrew Shop", "Shop homebrew"), kHeroShop, ""}};
            break;
        }
        case Page::winepc:
            h.status = T("Wine, Moonlight and Remote desktop", "Wine, Moonlight e Desktop remoto");
            h.lines.push_back(std::string("Wine: ") + (wine_installed() ? T("installed", "installato") : T("copy the wine folder to /data/ps_play/wine", "copia la cartella wine in /data/ps_play/wine")));
            h.lines.push_back(std::string("Moonlight: ") + std::to_string(ml_hosts().size()) + T(" PC(s) saved", " PC salvati"));
            h.acts = {{T("Moonlight", "Moonlight"), kHeroMoon, ""}, {T("Remote desktop", "Desktop remoto"), kHeroVnc, ""}, {open, kHeroOpen, ""}};
            break;
        case Page::dlna:
        {
            h.status = T("Cast to this PS5: visible as \"PS5 (PS Play)\"", "Trasmetti a questa PS5: visibile come \"PS5 (PS Play)\"");
            const std::string last = psplay::dmr::last_controller();
            if (!last.empty()) h.lines.push_back(std::string(T("Last command received: ", "Ultimo comando ricevuto: ")) + last);
            h.acts = {{open, kHeroOpen, ""}};
            break;
        }
        case Page::settings:
            h.status = T("Your PS Play, your way", "PS Play come piace a te");
            h.acts = {{open, kHeroOpen, ""}, {std::string(T("Voice commands: ", "Comandi vocali: ")) + (voice_on_ ? "ON" : "OFF"), kHeroVoice, ""}};
            break;
        default:
            h.status = tile_tagline(tile);
            h.acts = {{open, kHeroOpen, ""}};
            break;
        }
        return h;
    }
    void hero_run(const HeroAct &a, app::Feedback &feedback)
    {
        switch (a.id)
        {
        case kHeroOpen: hero_force_tap_ = true; hero_focus_ = false; return;
        case kHeroPlay:
            games_touch(a.arg);
            store_note_ = gd_launch(a.arg) ? std::string(T("Starting ", "Avvio ")) + a.arg : std::string(T("The game could not be started: ", "Il gioco non parte: ")) + a.arg;
            break;
        case kHeroResume:
        {
            const int i = std::atoi(a.arg.c_str());
            if (i < 0 || i >= static_cast<int>(history_.size())) break;
            const auto h = history_[static_cast<std::size_t>(i)];
            struct stat st {};
            if (h.second.rfind("http", 0) != 0 && ::stat(h.second.c_str(), &st) == 0)
            {
                media_path_ = h.second; media_name_ = h.first; media_size_ = static_cast<std::uint64_t>(st.st_size);
                play_time_ = 0.0f; playing_ = false; page_accent_ = accent_or(Color::rgb(0x5dade2)); page_ = Page::player;
            }
            else if (h.second.rfind("http", 0) == 0 && context_.mixer && video_.open(h.second))
            {
                if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                media_path_ = h.second; media_name_ = h.first; play_time_ = 0.0f; playing_ = true; resume_checked_ = false;
                page_accent_ = accent_or(Color::rgb(0x4b8fe8)); apply_palette(false); page_ = Page::video;
            }
            else { store_note_ = std::string(T("Not available any more: ", "Non piu' disponibile: ")) + h.first; feedback.play(audio::Cue::error, 0.8f); return; }
            break;
        }
        case kHeroMusic:
            if (bgm_on_) video_.set_paused(!video_.paused());
            else if (!music_.empty()) bgm_play(static_cast<int>(::arc4random() % static_cast<unsigned>(music_.size())), &feedback);
            else { open_page(Page::music, feedback); return; }
            break;
        case kHeroNext: bgm_skip(1, &feedback); break;
        case kHeroPlayer: open_page(Page::music, feedback); mu_np_ = bgm_on_; break;
        case kHeroRead: if (!a.arg.empty()) pp_sysbrowser_open(a.arg.c_str()); break;
        case kHeroShop: open_page(Page::emulators, feedback); hh_open(hh_plat_for_console()); hh_open_ = true; break;
        case kHeroMoon: open_page(Page::winepc, feedback); pc_tab_ = 1; ml_open(feedback); break;
        case kHeroVnc: open_page(Page::winepc, feedback); pc_tab_ = 2; vncform_open(feedback); break;
        case kHeroVoice:
            voice_on_ = !voice_on_;
            if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/voice.txt"), "wb")) { std::fprintf(vf, "%d\n", voice_on_); std::fclose(vf); }
            break;
        default: break;
        }
        hero_focus_ = false;
        feedback.play(audio::Cue::open, 0.9f);
    }
    // home input for the hero; true when it took the input
    bool hero_input(const InputFrame &input, app::Feedback &feedback)
    {
        if (focused_tile().page == Page::news && nw_state_.load() == 0) nw_fetch(); // the news hero shows real stories
        if (!hero_focus_)
        {
            if (!zone_tabs_ && input.nav == Direction::down)
            {
                const HeroInfo h = hero_build(focused_tile());
                if (h.acts.empty()) return false;
                hero_focus_ = true;
                hero_sel_ = 0;
                feedback.play(audio::Cue::focus, 0.85f);
                return true;
            }
            return false;
        }
        const HeroInfo h = hero_build(focused_tile());
        const int n = static_cast<int>(h.acts.size());
        if (n == 0 || input.nav == Direction::up || input.is_pressed(Action::back))
        {
            hero_focus_ = false;
            page_ate_back_ = input.is_pressed(Action::back);
            feedback.play(audio::Cue::back, 0.8f);
            return true;
        }
        hero_sel_ = std::clamp(hero_sel_, 0, n - 1);
        if (input.nav == Direction::left && hero_sel_ > 0) { --hero_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::right && hero_sel_ + 1 < n) { ++hero_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::confirm)) hero_run(h.acts[static_cast<std::size_t>(hero_sel_)], feedback);
        return true;
    }
    void draw_hero(gfx::DrawList &list) const
    {
        PP_TRACE("PsPlay::draw_hero"); // v8.30: flight recorder
        const ui::Fonts &fonts = context_.fonts;
        const Tile &tile = focused_tile();
        const Color acc = tile_color(tile);
        const float in = tween::stagger(age_, 2, 0.08f, 0.6f);
        const float swap = 1.0f - hero_pulse_.value * 0.35f;
        const HeroInfo h = hero_build(tile);
        list.push_opacity(in * swap);
        list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, kHeroDrop); // local 380..810 -> screen 550..980
        auto &cc = psplay::CoverCache::get();
        auto tex_of = [&](const std::string &p) -> std::uint32_t {
            if (p.empty()) return 0;
            std::uint32_t t = cc.texture_if_ready(p);
            if (!t) cc.texture(p);
            return t;
        };
        // ambient picture on the right, fading into the wallpaper on every side (a grid of cells with rising
        // alpha from the left and softened top and bottom); it ends above the logo in the bottom right corner
        if (const std::uint32_t bg = tex_of(h.bg))
        {
            const Rect r{760, 372, 1120, 360};
            constexpr int kCols = 48, kRows = 16; // fine grid: smooth fade, no visible steps
            for (int cy = 0; cy < kRows; ++cy)
            {
                const float v = static_cast<float>(cy) / kRows, vc = (cy + 0.5f) / kRows;
                const float rr = std::min(1.0f, std::min(vc / 0.3f, (1.0f - vc) / 0.3f)), row = rr * rr * (3.0f - 2.0f * rr); // smoothstep
                for (int cx = 0; cx < kCols; ++cx)
                {
                    const float u = static_cast<float>(cx) / kCols, uc = (cx + 0.5f) / kCols;
                    const float cc = std::min(1.0f, std::min(uc / 0.55f, (1.0f - uc) / 0.12f)), a = cc * cc * (3.0f - 2.0f * cc) * row * 0.62f;
                    if (a <= 0.01f) continue;
                    list.image(bg, {r.x + r.w * u, r.y + r.h * v, r.w / kCols, r.h / kRows}, {u, v, 1.0f / kCols, 1.0f / kRows}, // cells meet exactly: no seams
                               kWhite.with_alpha(a), 0.0f);
                }
            }
        }
        // a very light scrim from the left: the text stays readable on any wallpaper
        list.gradient_rect_h({0, 372, 1240, 452}, 0, Color::rgb(0x000000, 0.42f), Color::rgb(0x000000, 0.0f));
        ui::text(list, fonts.semibold, h.kicker.c_str(), 70, 420, 18, acc, gfx::Align::left, 5.0f);
        const std::string title = fonts.display.font ? fonts.display.font->fit(h.title, 52, 1000) : h.title;
        ui::text(list, fonts.display, title.c_str(), 70, 482, 52, kWhite);
        const std::string status = fonts.regular.font ? fonts.regular.font->fit(h.status, 22, 1000) : h.status;
        ui::text(list, fonts.regular, status.c_str(), 70, 522, 22, kWhite.with_alpha(0.78f));
        float y = 556;
        if (!h.thumbs.empty()) // covers, photos, news
        {
            float x = 70;
            for (const HeroThumb &t : h.thumbs)
            {
                const Rect r{x, y, 176, 99};
                list.shadow({r.x, r.y + 6, r.w, r.h}, 12, 16, Color::rgb(0x000000, 0.45f));
                if (const std::uint32_t tx = tex_of(t.img)) list.image(tx, r, gfx::kFullUv, kWhite, 12.0f);
                else list.gradient_rect(r, 12, acc.with_alpha(0.35f), Color::rgb(0x0b0e17, 0.6f));
                list.bordered_rect(r, 12, Color::rgb(0x000000, 0.0f), 1.0f, kWhite.with_alpha(0.15f));
                const std::string c = fonts.regular.font ? fonts.regular.font->fit(t.caption, 15, r.w) : t.caption;
                ui::text(list, fonts.regular, c.c_str(), r.x, r.y + r.h + 22, 15, kWhite.with_alpha(0.7f));
                x += r.w + 16;
            }
            y += 142;
        }
        for (const HeroBar &b : h.bars) // live progress
        {
            const std::string l = fonts.regular.font ? fonts.regular.font->fit(b.label, 18, 520) : b.label;
            ui::text(list, fonts.regular, l.c_str(), 70, y + 16, 18, kWhite.with_alpha(0.82f));
            const Rect bar{610, y + 6, 420, 8};
            list.rounded_rect(bar, 4, kWhite.with_alpha(0.14f));
            list.rounded_rect({bar.x, bar.y, bar.w * std::clamp(b.frac, 0.0f, 1.0f), bar.h}, 4, acc);
            ui::text(list, fonts.regular, b.right.c_str(), 1050, y + 16, 17, kWhite.with_alpha(0.6f));
            y += 34;
        }
        for (const std::string &l : h.lines) // facts
        {
            const std::string t = fonts.regular.font ? fonts.regular.font->fit(l, 19, 1000) : l;
            ui::text(list, fonts.regular, t.c_str(), 70, y + 18, 19, kWhite.with_alpha(0.7f));
            y += 30;
        }
        // quick actions
        float x = 70;
        const float ay = 744;
        for (int i = 0; i < static_cast<int>(h.acts.size()); ++i)
        {
            const bool sel = hero_focus_ && i == hero_sel_;
            const float w = fonts.semibold.measure(h.acts[static_cast<std::size_t>(i)].label.c_str(), 20) + 48;
            const Rect r{x, ay, w, 46};
            if (sel) list.glow(r, 23, 20, acc.with_alpha(0.5f));
            list.rounded_rect(r, 23, sel ? acc : kWhite.with_alpha(hero_focus_ ? 0.12f : 0.08f));
            if (!sel) list.bordered_rect(r, 23, Color::rgb(0x000000, 0.0f), 1.0f, kWhite.with_alpha(0.18f));
            ui::text(list, fonts.semibold, h.acts[static_cast<std::size_t>(i)].label.c_str(), r.cx(), r.y + 31, 20, sel ? on_accent() : kWhite.with_alpha(0.85f), gfx::Align::center);
            x += w + 12;
            if (x > 1500) break;
        }
        if (!h.acts.empty())
            ui::text(list, fonts.regular, hero_focus_ ? T("Left/Right: choose  \xC2\xB7  X: go  \xC2\xB7  Up: back to the tiles", "Sx/Dx: scegli  \xC2\xB7  X: vai  \xC2\xB7  Su: torna ai riquadri")
                                                      : T("Down: quick actions", "Giu': azioni rapide"),
                     x + 8, ay + 30, 17, kWhite.with_alpha(0.45f));
        list.pop_transform();
        // bottom right: logo, author and ko-fi link (unchanged)
        draw_logo(list, 1788.0f, 934.0f, 44);
        ui::text(list, fonts.regular, "By InsideMatrixDev", 1860, 1008, 17, Color::rgb(0x9aa2b0), gfx::Align::right);
        ui::text(list, fonts.semibold, "https://ko-fi.com/insidematrixdev", 1860, 1034, 19, kWhite.with_alpha(0.92f), gfx::Align::right);
        list.pop_opacity();
    }

''' + s[b:]
s = rep(s, '''        if (input.is_pressed(Action::back) && !page_ate_back_) // v7.74: Cerchio sulla home = uscita''', '''        if (!tile_drag_ && hero_input(input, feedback)) // v8.76: the hero's quick actions
            return;
        if (input.is_pressed(Action::back) && !page_ate_back_) // v7.74: Cerchio sulla home = uscita''')
s = rep(s, '''        if (tile_tap) // v8.44: opens on release of a short press (a long press drags)''', '''        if (hero_force_tap_) { hero_force_tap_ = false; tile_tap = true; } // v8.76: "Open" in the hero
        if (tile_tap) // v8.44: opens on release of a short press (a long press drags)''')
save('src/concepts/psplay.cpp', s)
print('patch_v876_b_hero: ok')
