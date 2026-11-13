# v7.14: musica in sottofondo, azioni della galleria e browser PKG dall'ELF PS Play 3.0
#  - Musica (psplay_screens.inc "MUSICA v3" + pp_bg_music_skip): tutti i formati suonano
#    col motore del player in modalita' sottofondo (g_bg_music dell'ELF): si resta nella
#    lista, la musica continua cambiando pagina; prima m4a/aac/wav/opus/wma aprivano la
#    pagina video. Brano precedente/successivo, passaggio automatico, casuale/ripeti brano,
#    controlli anche dal pannello notifiche.
#  - Galleria: Options su una foto -> imposta come sfondo, rinomina, elimina (con conferma)
#  - PKG: browser con titolo, Title ID, versione, firmware e icona letti dal PKG
#    (src/psplay/pkg_meta.hpp), installa, elimina con conferma, riscansiona
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()
def rep(old, new, n=1):
    global s
    assert s.count(old) == n, (old[:80], s.count(old))
    s = s.replace(old, new)
def cut(start, end, new):
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:60], s.count(start), end[:60], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]

rep('''#include "psplay/payload_hub.hpp"    // v7.12: Payload Hub dall'ELF''',
    '''#include "psplay/payload_hub.hpp"    // v7.12: Payload Hub dall'ELF
#include "psplay/pkg_meta.hpp"       // v7.14: metadati PKG dall'ELF''')

# ---------------- disegno / input
rep('''            case Page::pkg:
                draw_pkg(list);
                break;''', '''            case Page::pkg:
                draw_pkg_page(list); // v7.14
                break;''')
rep('''            case Page::music:
                draw_music(list);
                break;''', '''            case Page::music:
                draw_music_page(list); // v7.14
                break;''')
cut('''        case Page::music:
            update_list_nav(input, feedback, static_cast<int>(music_.size()), files_sel_, 1,''',
    '''        case Page::torrent:
            update_tr_page(input, feedback); // v7.13''', '''        case Page::music:
            update_music_page(input, feedback); // v7.14
            break;
''')
cut('''        case Page::pkg:
            update_list_nav(input, feedback, static_cast<int>(pkgs_.size()), pkg_sel_, 1);''',
    '''        case Page::payloads:
            update_payload_hub(input, feedback); // v7.12''', '''        case Page::pkg:
            update_pkg_page(input, feedback); // v7.14
            break;
''')
# galleria: menu Options sulle foto (prima di tutto il resto della pagina)
rep('''        case Page::gallery:
            if (albums_.empty())''', '''        case Page::gallery:
            if (gallery_actions(input, feedback)) // v7.14: menu foto
                break;
            if (albums_.empty())''')
rep('''        draw_hub_overlay(frame);    // v7.12''', '''        draw_hub_overlay(frame);    // v7.12
        draw_aux_overlay(frame);    // v7.14: menu e conferme di galleria e PKG''')
rep('''        dl_tick(feedback); // v7.13: motore download e torrent dell'ELF''',
    '''        dl_tick(feedback); // v7.13: motore download e torrent dell'ELF
        bgm_tick();        // v7.14: musica in sottofondo''')

# pannello notifiche: pausa / stop valgono anche per la musica in sottofondo
rep('''        if (cmd.rfind("pause", 0) == 0 || cmd.rfind("play", 0) == 0)
        {
            playing_ = !playing_;
            user_music_.set_paused(!playing_);
        }
        else if (cmd.rfind("stop", 0) == 0)
        {''', '''        if ((cmd.rfind("pause", 0) == 0 || cmd.rfind("play", 0) == 0) && bgm_on_)
            video_.set_paused(!video_.paused()); // v7.14
        else if (cmd.rfind("stop", 0) == 0 && bgm_on_)
            bgm_stop(); // v7.14
        else if (cmd.rfind("pause", 0) == 0 || cmd.rfind("play", 0) == 0)
        {
            playing_ = !playing_;
            user_music_.set_paused(!playing_);
        }
        else if (cmd.rfind("stop", 0) == 0)
        {''')

# scan_music: elenco radici non piu' static (dp() cambia con la radice dati)
rep('''        static const char *kRoots[] = {psplay::dp("/data/ps_play"), "/mnt/usb0", "/mnt/usb1",
                                       "/mnt/usb2", "/mnt/usb3"};
        for (const char *root : kRoots)
            scan_media_into(root,
                            {"mp3", "flac", "ogg", "opus", "m4a", "aac", "wav", "wma"},''',
    '''        const std::string droot = psplay::data_root(); // v7.14: non static
        const char *kRoots[] = {droot.c_str(), "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"};
        for (const char *root : kRoots)
            scan_media_into(root,
                            {"mp3", "flac", "ogg", "opus", "m4a", "aac", "wav", "wma"},''')

# suggerimenti
rep('''        case Page::downloads:
            dl_hints(h, status, status_col);
            return;''', '''        case Page::downloads:
            dl_hints(h, status, status_col);
            return;
        case Page::music:
            music_hints(h, status, status_col);
            return;
        case Page::pkg:
            pkg_hints(h, status, status_col);
            return;''')

rep('''    // ================= v7.13: download e torrent (motori dell'ELF) =================''', r'''    // ================= v7.14: musica in sottofondo (come g_bg_music dell'ELF) =================

    static std::string mmss(double t)
    {
        const int s = std::max(0, static_cast<int>(t));
        char b[24];
        std::snprintf(b, sizeof(b), "%d:%02d", s / 60, s % 60);
        return b;
    }

    bool bgm_play(int idx, app::Feedback *feedback)
    {
        if (idx < 0 || idx >= static_cast<int>(music_.size()))
            return false;
        const auto &tr = music_[static_cast<std::size_t>(idx)];
        if (context_.mixer && !user_music_.current().empty())
            user_music_.stop_file(*context_.mixer); // un solo motore alla volta
        if (!video_.open(tr.second))
        {
            mu_note_ = "Formato non riproducibile: " + tr.first;
            if (feedback)
                feedback->play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return false;
        }
        if (context_.mixer && !context_.mixer->swap_stream(1, &video_.ring_))
            context_.mixer->attach_stream(1, &video_.ring_);
        bgm_on_ = true;
        bgm_idx_ = idx;
        bgm_path_ = tr.second;
        bgm_name_ = tr.first;
        media_name_ = tr.first;
        media_path_ = tr.second;
        record_history("audio", tr.first, tr.second);
        mu_note_.clear();
        mu_dirty_ = true;
        PPL_I("music", "play %s", tr.second.c_str());
        return true;
    }

    void bgm_stop()
    {
        if (!bgm_on_)
            return;
        bgm_on_ = false;
        video_.close();
        if (context_.mixer)
            context_.mixer->swap_stream(1, nullptr);
        media_name_.clear();
        mu_dirty_ = true;
    }

    int bgm_next_index(int dir) const
    {
        const int n = static_cast<int>(music_.size());
        if (n == 0)
            return -1;
        if (mu_mode_ == 1 && n > 1) // casuale: mai lo stesso brano
        {
            int r = static_cast<int>(::arc4random() % static_cast<unsigned>(n - 1));
            return r >= bgm_idx_ ? r + 1 : r;
        }
        return (bgm_idx_ + dir + n) % n;
    }

    void bgm_skip(int dir, app::Feedback *feedback)
    {
        if (!bgm_on_ || music_.empty())
            return;
        const int next = bgm_next_index(dir);
        if (bgm_play(next, feedback))
        {
            music_list_.set_focus(next, false);
            if (feedback)
                feedback->play(audio::Cue::focus, 0.9f);
        }
    }

    void bgm_tick()
    {
        if (!bgm_on_)
            return;
        // un video o l'anteprima IPTV hanno preso il motore: la musica e' finita
        // (solo questi aprono un altro media nel motore; foto e altre pagine no)
        if (page_ == Page::video || (page_ == Page::iptv && iptv_preview_))
        {
            bgm_on_ = false;
            mu_dirty_ = true;
            return;
        }
        if (video_.opening() || !video_.eof())
            return;
        // fine brano: ripeti, prossimo (in ordine o casuale) o stop a fine elenco
        if (mu_mode_ == 2)
            bgm_play(bgm_idx_, nullptr);
        else if (mu_mode_ == 1 || bgm_idx_ + 1 < static_cast<int>(music_.size()))
            bgm_play(bgm_next_index(1), nullptr);
        else
            bgm_stop();
    }

    void music_rebuild()
    {
        mu_dirty_ = false;
        std::vector<ui::ListItem> v;
        for (std::size_t i = 0; i < music_.size(); ++i)
        {
            const auto &tr = music_[i];
            ui::ListItem it;
            const std::size_t dot = tr.first.rfind('.');
            it.title = dot == std::string::npos ? tr.first : tr.first.substr(0, dot);
            const std::string dir = tr.second.substr(0, tr.second.rfind('/'));
            it.subtitle = dir.substr(dir.rfind('/') + 1);
            it.value = dot == std::string::npos ? "" : tr.first.substr(dot + 1);
            for (char &c : it.value)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (bgm_on_ && static_cast<int>(i) == bgm_idx_)
                it.badge = video_.paused() ? "PAUSA" : "IN ASCOLTO";
            else if (pl_marks_.count(tr.second))
                it.badge = "PLAYLIST";
            it.tag = static_cast<int>(i);
            v.push_back(std::move(it));
        }
        if (v.empty())
        {
            ui::ListItem it;
            it.title = "Nessun file audio in data/ps_play o sulle USB";
            it.header = true;
            v.push_back(std::move(it));
        }
        rebuild_keep(music_list_, std::move(v));
    }

    void update_music_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (!mu_ui_)
        {
            mu_ui_ = true;
            list_setup(music_list_);
            music_list_.set_bounds({kMargin, 300, 1824 - kMargin, 700});
            mu_dirty_ = true;
        }
        list_theme(music_list_);
        music_list_.update(fm_dt_);
        if (mu_dirty_ || music_list_.items().size() != std::max<std::size_t>(1, music_.size()))
            music_rebuild();
        const bool activated = !input.is_pressed(Action::back) &&
                               music_list_.handle(input, feedback) == ui::Event::activated;
        const int f = music_list_.focus();
        if (activated && f >= 0 && f < static_cast<int>(music_.size()))
        {
            if (bgm_play(f, &feedback))
                feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::menu) && bgm_on_)
        {
            video_.set_paused(!video_.paused());
            mu_dirty_ = true;
            feedback.play(audio::Cue::toggle, 0.8f);
        }
        if (input.is_pressed(Action::page_next))
            bgm_skip(1, &feedback);
        if (input.is_pressed(Action::page_prev))
            bgm_skip(-1, &feedback);
        if (input.is_pressed(Action::west))
        {
            mu_mode_ = (mu_mode_ + 1) % 3;
            static const char *kModes[] = {"In ordine", "Casuale", "Ripeti il brano"};
            mu_note_ = std::string("Modalita': ") + kModes[mu_mode_];
            feedback.play(audio::Cue::toggle, 0.8f);
        }
        if (input.is_pressed(Action::north) && bgm_on_)
        {
            bgm_stop();
            mu_note_ = "Musica fermata";
            feedback.play(audio::Cue::back, 0.8f);
        }
        // playlist (v7.1): L2 marca, R2 salva .m3u8
        if (input.is_pressed(Action::jump_prev) && f >= 0 && f < static_cast<int>(music_.size()))
        {
            const std::string &p = music_[static_cast<std::size_t>(f)].second;
            if (!pl_marks_.erase(p))
                pl_marks_.insert(p);
            mu_dirty_ = true;
            feedback.play(audio::Cue::focus, 1.0f, 0.0f, 1.2f);
        }
        if (input.is_pressed(Action::jump_next))
            kbd_open(10, feedback);
    }

    void music_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        h.push_back({B::cross, "Ascolta", B::none});
        if (bgm_on_)
        {
            h.push_back({B::options, video_.paused() ? "Riprendi" : "Pausa", B::none});
            h.push_back({B::l1, "Brano", B::r1});
            h.push_back({B::triangle, "Ferma", B::none});
        }
        static const char *kModes[] = {"In ordine", "Casuale", "Ripeti"};
        h.push_back({B::square, kModes[mu_mode_], B::none});
        h.push_back({B::l2, "Playlist", B::r2});
        h.push_back({B::circle, "Indietro", B::none});
        status = mu_note_;
        (void)status_col;
    }

    void draw_music_page(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        music_list_.draw(canvas);
        draw_header_band(list);
        page_header(list, "Media", "Musica");
        // ora in ascolto: titolo, tempo, barra (la musica continua anche fuori pagina)
        const float y = 226.0f;
        if (bgm_on_)
        {
            const double pos = video_.position(), dur = video_.duration();
            std::string line = std::string(video_.paused() ? "In pausa:  " : "In ascolto:  ") + bgm_name_;
            ui::text(list, fonts.semibold, line.c_str(), 48, y, 22, page_accent_);
            const std::string t = mmss(pos) + (dur > 0 ? " / " + mmss(dur) : "");
            ui::text(list, fonts.regular, t.c_str(), 1824 - kMargin, y, 20, kWhite.with_alpha(0.7f), gfx::Align::right);
            const Rect bar{48, y + 34, 1824 - kMargin - 48, 6};
            list.rounded_rect(bar, 3, kWhite.with_alpha(0.12f));
            if (dur > 0)
                list.rounded_rect({bar.x, bar.y, bar.w * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)), bar.h}, 3,
                                  page_accent_);
        }
        else
            ui::text(list, fonts.regular,
                     (std::to_string(music_.size()) + " brani  \xC2\xB7  tutti i formati in sottofondo: "
                                                     "la musica continua anche cambiando pagina")
                         .c_str(),
                     48, y, 18, kWhite.with_alpha(0.5f));
    }

    // ================= v7.14: galleria e PKG: menu e conferme =================

    enum
    {
        kAuxWallpaper = 1,
        kAuxRename,
        kAuxDelete,
        kAuxPkgInstall,
        kAuxPkgDelete
    };

    void aux_setup(app::Feedback &)
    {
        if (aux_ready_)
            return;
        aux_ready_ = true;
        aux_menu_.set_bounds({0, 0, 1920, 1080});
        aux_menu_.style.width = 420.0f;
    }

    void aux_theme_update()
    {
        ui::Theme t = ui::default_theme();
        t.primary = t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.6f);
        aux_menu_.style.theme = t;
        aux_dialog_.style.theme = t;
        aux_menu_.update(fm_dt_);
        aux_dialog_.update(fm_dt_);
    }

    void aux_confirm_delete(const std::string &path, int action, app::Feedback &feedback)
    {
        aux_target_ = path;
        aux_action_ = action;
        ui::DialogContent c;
        c.icon = ui::StatusKind::danger;
        c.title = "Eliminare \"" + path.substr(path.rfind('/') + 1) + "\"?";
        c.body = "Il file viene cancellato dal disco.\nL'operazione non si puo' annullare.";
        c.buttons = {{"Annulla"}, {"Elimina", ui::ButtonKind::primary, true}};
        c.default_button = 0;
        aux_dialog_.open(std::move(c), feedback);
    }

    // true se il menu o la conferma hanno consumato l'input
    bool aux_handle(const InputFrame &input, app::Feedback &feedback)
    {
        if (aux_dialog_.is_open())
        {
            if (aux_dialog_.handle(input, feedback) == ui::Event::activated && aux_dialog_.choice() == 1)
            {
                const bool ok = ::remove(aux_target_.c_str()) == 0;
                PPL_I("files", "elimina %s: %s", aux_target_.c_str(), ok ? "ok" : std::strerror(errno));
                if (aux_action_ == kAuxPkgDelete)
                {
                    pkg_note_ = ok ? "PKG eliminato" : "Eliminazione non riuscita";
                    scan_pkg();
                    pkg_dirty_ = true;
                }
                else
                {
                    store_note_ = ok ? "Foto eliminata" : "Eliminazione non riuscita";
                    gallery_rescan_keep();
                }
                feedback.play(ok ? audio::Cue::back : audio::Cue::error, 0.8f);
            }
            return true;
        }
        if (aux_menu_.is_open())
        {
            if (aux_menu_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = aux_menu_.focus();
                const int tag = f >= 0 && f < static_cast<int>(aux_menu_.items().size())
                                    ? aux_menu_.items()[static_cast<std::size_t>(f)].tag
                                    : 0;
                aux_menu_.close(feedback);
                if (tag == kAuxWallpaper)
                {
                    wallpaper_path_ = aux_target_;
                    if (FILE *w = std::fopen(psplay::dp("/data/ps_play/wallpaper.txt"), "wb"))
                    {
                        std::fputs(wallpaper_path_.c_str(), w);
                        std::fclose(w);
                    }
                    store_note_ = "Sfondo impostato";
                    feedback.play(audio::Cue::open, 0.9f);
                }
                else if (tag == kAuxRename)
                    kbd_open(11, feedback);
                else if (tag == kAuxDelete || tag == kAuxPkgDelete)
                    aux_confirm_delete(aux_target_, tag, feedback);
            }
            return true;
        }
        return false;
    }

    void gallery_rescan_keep()
    {
        const int album = gallery_album_, sel = grid_sel_, level = gallery_level_;
        scan_gallery();
        if (album < static_cast<int>(albums_.size()))
        {
            gallery_album_ = album;
            gallery_level_ = level;
            const int n = static_cast<int>(albums_[static_cast<std::size_t>(album)].second.size());
            grid_sel_ = n > 0 ? std::min(sel, n - 1) : 0;
            if (n == 0)
                gallery_level_ = 0;
        }
    }

    bool gallery_actions(const InputFrame &input, app::Feedback &feedback)
    {
        aux_setup(feedback);
        aux_theme_update();
        if (aux_handle(input, feedback))
            return true;
        if (!input.is_pressed(Action::menu) || gallery_level_ != 1 || albums_.empty() ||
            gallery_album_ >= static_cast<int>(albums_.size()))
            return false;
        const auto &photos = albums_[static_cast<std::size_t>(gallery_album_)].second;
        if (photos.empty() || grid_sel_ >= static_cast<int>(photos.size()))
            return false;
        aux_target_ = photos[static_cast<std::size_t>(grid_sel_)];
        const bool sys = aux_target_.rfind("/user/av_contents", 0) == 0;
        std::vector<ui::MenuItem> m;
        auto add = [&](const char *label, int tag, bool disabled, bool danger) {
            ui::MenuItem it;
            it.label = label;
            it.tag = tag;
            it.disabled = disabled;
            it.danger = danger;
            m.push_back(std::move(it));
        };
        add("Imposta come sfondo", kAuxWallpaper, !has_ext(aux_target_.c_str(), {"jpg", "jpeg", "png"}), false);
        add("Rinomina", kAuxRename, sys, false);
        add("Elimina", kAuxDelete, sys, true);
        aux_menu_.set_items(std::move(m));
        aux_menu_.open(gfx::Rect{760, 360, 400, 64}, feedback);
        return true;
    }

    void draw_aux_overlay(app::Frame &frame) const
    {
        if (!aux_menu_.is_open() && !aux_dialog_.visible())
            return;
        if (aux_dialog_.visible())
            frame.glass = true;
        ui::Canvas overlay{frame.overlay, context_.fonts, frame.glass_texture, clock_};
        aux_menu_.draw(overlay);
        aux_dialog_.draw(overlay);
    }

    // ================= v7.14: browser PKG =================

    void pkg_rebuild()
    {
        pkg_dirty_ = false;
        std::vector<ui::ListItem> v;
        const std::string cache = psplay::data_root() + "/cache";
        for (std::size_t i = 0; i < pkgs_.size(); ++i)
        {
            const std::string &p = pkgs_[i].name;
            const psplay::PkgMeta *m = pkg_meta_.get(p, cache);
            ui::ListItem it;
            const std::string file = p.substr(p.rfind('/') + 1);
            it.title = m && !m->title.empty() ? m->title : file;
            std::string sub = m ? m->title_id : "lettura...";
            if (m && !m->app_ver.empty())
                sub += "  \xC2\xB7  v" + m->app_ver;
            sub += "  \xC2\xB7  " + mb(static_cast<long long>(pkgs_[i].size)) + "  \xC2\xB7  " + p;
            it.subtitle = sub;
            it.tag = static_cast<int>(i);
            v.push_back(std::move(it));
            if (!m)
                pkg_dirty_ = true; // si ricostruisce quando arrivano i metadati
        }
        if (v.empty())
        {
            ui::ListItem it;
            it.title = "Nessun .pkg in data/ps_play, downloads o USB (Quadrato riscansiona)";
            it.header = true;
            v.push_back(std::move(it));
        }
        rebuild_keep(pkg_list_, std::move(v));
    }

    void update_pkg_page(const InputFrame &input, app::Feedback &feedback)
    {
        aux_setup(feedback);
        aux_theme_update();
        if (!pkg_ui_)
        {
            pkg_ui_ = true;
            list_setup(pkg_list_);
            pkg_list_.set_bounds({kMargin, 268, 1180, 740});
            pkg_dirty_ = true;
        }
        list_theme(pkg_list_);
        pkg_list_.update(fm_dt_);
        pkg_refresh_ += fm_dt_;
        if (pkg_dirty_ && pkg_refresh_ > 0.3f)
        {
            pkg_refresh_ = 0.0f;
            pkg_rebuild();
        }
        if (aux_handle(input, feedback))
            return;
        const bool activated = !input.is_pressed(Action::back) &&
                               pkg_list_.handle(input, feedback) == ui::Event::activated;
        const int f = pkg_list_.focus();
        const bool has = f >= 0 && f < static_cast<int>(pkgs_.size());
        if (activated && has)
        {
            const std::string &p = pkgs_[static_cast<std::size_t>(f)].name;
            if (psplay::pkg_install_start(p) == 0)
            {
                pkg_note_ = "Installazione avviata: " + p.substr(p.rfind('/') + 1);
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
            {
                pkg_note_ = psplay::g_pkg_installing ? "Un'altra installazione e' gia' in corso"
                                                     : "Avvio installazione fallito";
                feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
            }
        }
        if (input.is_pressed(Action::north) && has)
            aux_confirm_delete(pkgs_[static_cast<std::size_t>(f)].name, kAuxPkgDelete, feedback);
        if (input.is_pressed(Action::west))
        {
            scan_pkg();
            pkg_dirty_ = true;
            pkg_note_ = std::to_string(pkgs_.size()) + " PKG trovati";
            feedback.play(audio::Cue::open, 0.8f);
        }
    }

    void pkg_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        h.push_back({B::cross, "Installa", B::none});
        h.push_back({B::triangle, "Elimina", B::none});
        h.push_back({B::square, "Riscansiona", B::none});
        h.push_back({B::circle, "Indietro", B::none});
        if (psplay::g_pkg_installing)
        {
            status = std::string(psplay::g_pkg_install_status) + "  " + std::to_string(psplay::g_pkg_install_progress) + "%";
            status_col = Color::rgb(0xf5b041);
        }
        else
            status = pkg_note_.empty() ? std::string(psplay::g_pkg_install_status) : pkg_note_;
    }

    void draw_pkg_page(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        pkg_list_.draw(canvas);
        draw_header_band(list);
        page_header(list, "Tools", "PKG Install");
        ui::text(list, fonts.regular,
                 "etaHEN DPI (:9090), poi installazione locale  \xC2\xB7  titolo e icona letti dal PKG",
                 48, 232, 18, kWhite.with_alpha(0.5f));
        // dettaglio del PKG selezionato
        const int f = pkg_list_.focus();
        if (f < 0 || f >= static_cast<int>(pkgs_.size()))
            return;
        const Rect panel{1210, 268, 1872 - 1210, 740};
        list.rounded_rect(panel, 22, Color::rgb(0x0d1220, 0.85f));
        const std::string &p = pkgs_[static_cast<std::size_t>(f)].name;
        const psplay::PkgMeta *m = pkg_meta_.get(p, psplay::data_root() + "/cache");
        const float cx = panel.x + panel.w / 2.0f;
        if (m && !m->icon_path.empty())
        {
            const std::uint32_t tex = psplay::load_texture(m->icon_path);
            if (tex)
                list.image(tex, {cx - 160, panel.y + 30, 320, 320}, gfx::kFullUv, kWhite, 18.0f);
        }
        else
            list.rounded_rect({cx - 160, panel.y + 30, 320, 320}, 18, kWhite.with_alpha(0.06f));
        float y = panel.y + 390;
        auto row = [&](const char *k, const std::string &v) {
            if (v.empty())
                return;
            ui::text(list, fonts.regular, k, panel.x + 30, y, 18, kWhite.with_alpha(0.5f));
            ui::text(list, fonts.semibold, v.c_str(), panel.x + 200, y, 20, kWhite);
            y += 40;
        };
        if (!m)
        {
            ui::text(list, fonts.regular, "Lettura dei metadati...", panel.x + 30, y, 20, kWhite.with_alpha(0.6f));
            return;
        }
        ui::paragraph(list, fonts.semibold, (m->title.empty() ? p.substr(p.rfind('/') + 1) : m->title).c_str(),
                      panel.x + 30, y, 24, panel.w - 60, 30, kWhite, 2);
        y += 76;
        row("Title ID", m->title_id);
        row("Versione", m->app_ver);
        row("Firmware", m->sys_ver);
        row("Categoria", m->category);
        row("Dimensione", mb(static_cast<long long>(pkgs_[static_cast<std::size_t>(f)].size)));
    }

    // ================= v7.13: download e torrent (motori dell'ELF) =================''')

# tastiera: rinomina foto (11)
rep('''        if (kbd_target_ == 9)
        {''', '''        if (kbd_target_ == 11)
        {
            // v7.14: rinomina della foto scelta in galleria (estensione mantenuta se omessa)
            std::string name = q;
            const std::size_t odot = aux_target_.rfind('.');
            if (name.find('.') == std::string::npos && odot != std::string::npos)
                name += aux_target_.substr(odot);
            if (name.empty() || name.find('/') != std::string::npos)
            {
                store_note_ = "Nome non valido";
                feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
                return;
            }
            const std::string to = aux_target_.substr(0, aux_target_.rfind('/') + 1) + name;
            const bool ok = ::rename(aux_target_.c_str(), to.c_str()) == 0;
            store_note_ = ok ? "Rinominata in " + name : "Rinomina non riuscita";
            if (ok)
                gallery_rescan_keep();
            feedback.play(ok ? audio::Cue::open : audio::Cue::error, 0.8f);
            return;
        }
        if (kbd_target_ == 9)
        {''')

rep('''    // v7.13: download e torrent dell'ELF
    ui::ListView dl_list_, tr_list_;''', '''    // v7.14: musica, galleria, PKG
    ui::ListView music_list_, pkg_list_;
    bool mu_ui_ = false, mu_dirty_ = true, bgm_on_ = false, pkg_ui_ = false, pkg_dirty_ = true, aux_ready_ = false;
    int bgm_idx_ = -1, mu_mode_ = 0, aux_action_ = 0; // mu_mode_: 0 in ordine, 1 casuale, 2 ripeti brano
    float pkg_refresh_ = 0.0f;
    std::string bgm_path_, bgm_name_, mu_note_, aux_target_;
    ui::Menu aux_menu_;
    ui::Dialog aux_dialog_;
    mutable psplay::PkgMetaCache pkg_meta_;
    // v7.13: download e torrent dell'ELF
    ui::ListView dl_list_, tr_list_;''')

io.open(P, 'w', encoding='utf-8').write(s)

V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.013"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.013"', '"contentVersion": "01.007.014"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.13");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.13");',
                                                   'psplay::log::init("PS Play Native GL v7.14");'))
print('patch_v714_a: ok')
