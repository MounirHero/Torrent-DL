# v7.34: pagina del gioco - trofei, backup/ripristino salvataggi, cheat, avvio del gioco
# Prima i tre riquadri della pagina erano solo una vista (e gli scanner elencavano il primo
# livello di /user/home e /user/trophy, quindi restavano vuoti). Modulo src/psplay/game_tools.hpp:
#  - salvataggi: /user/home/<utente>/<savedata*>/<TitleID>; backup in /data/ps_play/backups/saves/
#    <TitleID>/<data_ora>/ (+ sources.txt); ripristino con backup di sicurezza automatico prima
#  - cheat: database GoldHEN incluso (assets/cheats_db.zip): elenco per gioco, nomi dei cheat
#    (json/shn), installazione per etaHEN in /data/etaHEN/cheats/<formato>/, avvio del gioco
#  - trofei PS4: sce_sys/trophy/trophy00.trp del gioco (icone in chiaro, elenco TROP.ESFM
#    decifrato con la chiave legata all'ID NP da sce_sys/npbind.dat); PS5 (trophy2) segnalato
#  - log [gametools]: struttura di /user/home e delle cartelle dei trofei (prima apertura)
# Tasti: Sx/Dx riquadro, Croce apre, Quadrato avvia il gioco; nei pannelli Croce agisce
# (ripristino: Croce due volte), Quadrato (cheat) installa e avvia, Cerchio chiude.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'game_tools.hpp'), os.path.join(ROOT, 'src/psplay/game_tools.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/video_fx.hpp"       // v7.31
''', '''#include "psplay/video_fx.hpp"       // v7.31
#include "psplay/game_tools.hpp"     // v7.34
extern "C" int sceUserServiceGetInitialUser(int *user); // v7.34
''')

# ---- caricamento dei dati del gioco
s = rep(s, '''        // hero: trofei, salvataggi e cheats filtrati per questo Title ID
        scan_trophies();
        scan_saves();
        scan_generic(psplay::dp("/data/ps_play/cheats"), cheats_,
                     {"txt", "cht", "json", "mc4"});
        detail_trophies_.clear();
        detail_saves_.clear();
        detail_cheats_.clear();
        for (const std::string &t : trophies_)
            if (t.find(detail_tid_) != std::string::npos)
                detail_trophies_.push_back(t);
        for (const std::string &sv : saves_)
            if (sv.find(detail_tid_) != std::string::npos)
                detail_saves_.push_back(sv);
        for (const std::string &c : cheats_)
            if (c.find(detail_tid_) != std::string::npos)
                detail_cheats_.push_back(c);
    }''', '''        // v7.34: trofei, salvataggi e cheat veri (src/psplay/game_tools.hpp)
        gd_load();
    }
    void gd_load()
    {
        namespace gt = psplay::gt;
        gt::log_layout();
        gd_card_ = std::clamp(gd_card_, 0, 2);
        gd_view_ = -1;
        // trofei
        gd_trophies_ = gt::trophies(detail_tid_, std::string(psplay::dp("/data/ps_play/cache/trophies")) + "/" + detail_tid_,
                                    gd_trophy_note_, gd_trophy_icon_);
        detail_trophies_.clear();
        for (const auto &t : gd_trophies_)
            detail_trophies_.push_back(t.name);
        // salvataggi e backup
        gd_saves_ = gt::find_saves(detail_tid_);
        gd_backups_ = gt::list_backups(gd_backup_root(), detail_tid_);
        detail_saves_.clear();
        for (const auto &p : gd_saves_)
            detail_saves_.push_back(p.substr(p.find("/", 11) + 1));
        for (const auto &b : gd_backups_)
            detail_saves_.push_back(std::string("backup ") + b);
        // cheat dal database
        gd_cheats_ = gt::cheat_files(gd_cheat_db(), detail_tid_);
        detail_cheats_.clear();
        for (const auto &c : gd_cheats_)
            detail_cheats_.push_back("v" + c.version + "  " + c.format);
    }
    std::string gd_backup_root() const
    {
        return std::string(psplay::dp("/data/ps_play")) + "/backups/saves";
    }
    std::string gd_cheat_db() const
    {
        for (const char *p : {"/app0/assets/cheats_db.zip", "/data/homebrew/PPSA01475/assets/cheats_db.zip"})
            if (::access(p, R_OK) == 0)
                return p;
        return std::string(psplay::dp("/data/ps_play")) + "/cheats_db.zip";
    }
    std::string gd_cheat_dest(const psplay::gt::CheatFile &c) const
    {
        return "/data/etaHEN/cheats/" + c.format + "/" + c.entry;
    }
    // apre il pannello di un riquadro (0 trofei, 1 salvataggi, 2 cheat)
    void gd_open_view(int card)
    {
        gd_view_ = card;
        gd_confirm_ = -1;
        if (!gd_list_ready_)
        {
            gd_list_ready_ = true;
            list_setup(gd_list_);
            gd_list_.set_bounds({kMargin + 40, 330, 1824 - kMargin - 80, 620});
            gd_list_.style.row_height = 86.0f;
            gd_list_.style.leading_width = 72.0f;
            gd_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                if (gd_view_ != 0 || it.tag < 0 || it.tag >= static_cast<int>(gd_trophies_.size()))
                    return;
                const std::uint32_t tex = psplay::CoverCache::get().texture(gd_trophies_[static_cast<std::size_t>(it.tag)].icon);
                const gfx::Rect r{row.x + 12, row.y + 10, row.h - 20, row.h - 20};
                if (tex)
                    c.list.image(tex, r, gfx::kFullUv, kWhite, 8.0f);
                else
                    c.list.rounded_rect(r, 8, kWhite.with_alpha(0.08f));
            };
        }
        std::vector<ui::ListItem> v;
        if (card == 0)
            for (std::size_t i = 0; i < gd_trophies_.size(); ++i)
            {
                const auto &t = gd_trophies_[i];
                ui::ListItem it;
                it.title = t.hidden && t.name.empty() ? T("Hidden trophy", "Trofeo nascosto") : t.name;
                it.subtitle = t.detail;
                it.badge = t.type == "P" ? T("PLATINUM", "PLATINO") : t.type == "G" ? T("GOLD", "ORO")
                           : t.type == "S" ? T("SILVER", "ARGENTO") : t.type == "B" ? "BRONZO" : "";
                if (lang_ != 1 && t.type == "B")
                    it.badge = "BRONZE";
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        else if (card == 1)
        {
            ui::ListItem b;
            b.title = T("Back up the saves now", "Fai un backup dei salvataggi adesso");
            b.subtitle = gd_saves_.empty() ? T("No saves found for this game", "Nessun salvataggio trovato per questo gioco")
                                           : std::to_string(gd_saves_.size()) + T(" save folders", " cartelle di salvataggio");
            b.chevron = true;
            b.tag = 1000;
            v.push_back(std::move(b));
            for (std::size_t i = 0; i < gd_backups_.size(); ++i)
            {
                ui::ListItem it;
                it.title = gd_backups_[i];
                it.subtitle = T("Cross: restore (overwrites the current saves, a safety backup is made first)",
                                "Croce: ripristina (sovrascrive i salvataggi attuali, prima fa un backup di sicurezza)");
                it.badge = "BACKUP";
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        }
        else
            for (std::size_t i = 0; i < gd_cheats_.size(); ++i)
            {
                const auto &c = gd_cheats_[i];
                std::string names;
                if (c.format != "mc4")
                {
                    const std::string tmp = std::string(psplay::dp("/data/ps_play/cache/cheats")) + "/" + c.entry;
                    if (::access(tmp.c_str(), R_OK) == 0 || psplay::gt::cheat_extract(gd_cheat_db(), c.entry, tmp))
                        for (const auto &n : psplay::gt::cheat_names(tmp, c.format))
                            names += (names.empty() ? "" : ", ") + n;
                }
                ui::ListItem it;
                it.title = "v" + c.version + "  \\xC2\\xB7  " + c.format;
                it.subtitle = names.empty() ? (c.format == "mc4" ? T("MC4 format (encrypted): names not readable",
                                                                       "Formato MC4 (cifrato): nomi non leggibili")
                                                                 : "")
                                            : names.substr(0, 150);
                if (::access(gd_cheat_dest(c).c_str(), R_OK) == 0)
                    it.badge = T("INSTALLED", "INSTALLATO");
                else if (!detail_version_.empty() && detail_version_.rfind(c.version, 0) == 0)
                    it.badge = T("YOUR VERSION", "TUA VERSIONE");
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        gd_list_.set_items(std::move(v));
        gd_list_.set_focus(0, true);
    }
    // avvio del gioco (risolto dal modulo di sistema: nessun crash se assente)
    bool gd_launch(const std::string &tid)
    {
        using psplay::pkg_detail::sceKernelDlsym;
        using psplay::pkg_detail::sceKernelLoadStartModule;
        const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (h < 0)
        {
            PPL_W("gametools", "libSceSystemService non caricato (0x%08x)", static_cast<unsigned>(h));
            return false;
        }
        struct LncParam
        {
            std::uint32_t size;
            std::int32_t user_id;
            std::uint32_t app_opt;
            std::uint64_t crash_report;
            std::uint32_t check_flag;
        } p{sizeof(LncParam), -1, 0, 0, 0};
        sceUserServiceGetInitialUser(&p.user_id);
        int (*lnc)(const char *, const char **, LncParam *) = nullptr;
        sceKernelDlsym(h, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));
        int rc = -1;
        if (lnc)
            rc = lnc(tid.c_str(), nullptr, &p);
        else
        {
            int (*ssl)(const char *, const char **, void *) = nullptr;
            sceKernelDlsym(h, "sceSystemServiceLaunchApp", reinterpret_cast<void **>(&ssl));
            if (ssl)
                rc = ssl(tid.c_str(), nullptr, nullptr);
        }
        PPL_I("gametools", "avvio %s: rc=0x%08x (%s)", tid.c_str(), static_cast<unsigned>(rc), lnc ? "LncUtil" : "SystemService");
        return rc >= 0;
    }
    struct GdJob
    {
        PsPlay *self;
        int kind; // 1 backup, 2 ripristino
        std::string tid, backup;
    };
    static void *gd_worker(void *arg)
    {
        GdJob *j = static_cast<GdJob *>(arg);
        psplay::gt::CopyStats st;
        std::string msg, dir;
        bool ok;
        if (j->kind == 1)
            ok = psplay::gt::backup_saves(j->self->gd_backup_root(), j->tid, "", dir, st, msg);
        else
            ok = psplay::gt::restore_saves(j->self->gd_backup_root(), j->tid, j->backup, st, msg);
        char b[160];
        std::snprintf(b, sizeof(b), "%s %s: %s (%.1f MB)", j->kind == 1 ? "Backup" : "Ripristino",
                      ok ? "completato" : "con errori", msg.c_str(), st.bytes / 1048576.0);
        ::pthread_mutex_lock(&j->self->gd_mx_);
        j->self->gd_result_ = b;
        ::pthread_mutex_unlock(&j->self->gd_mx_);
        j->self->gd_busy_ = false;
        delete j;
        return nullptr;
    }
    void gd_update(const InputFrame &input, app::Feedback &feedback)
    {
        {   // esito di un lavoro in background
            std::string r;
            ::pthread_mutex_lock(&gd_mx_);
            r.swap(gd_result_);
            ::pthread_mutex_unlock(&gd_mx_);
            if (!r.empty())
            {
                store_note_ = r;
                const int view = gd_view_;
                gd_load();
                if (view >= 0)
                    gd_open_view(view);
                feedback.play(audio::Cue::select, 0.8f);
            }
        }
        if (gd_view_ < 0)
        {
            if (input.nav == Direction::left && gd_card_ > 0)
            {
                --gd_card_;
                feedback.play(audio::Cue::focus, 0.8f);
            }
            if (input.nav == Direction::right && gd_card_ < 2)
            {
                ++gd_card_;
                feedback.play(audio::Cue::focus, 0.8f);
            }
            if (input.is_pressed(Action::confirm))
            {
                gd_open_view(gd_card_);
                feedback.play(audio::Cue::modal_open, 0.8f);
            }
            if (input.is_pressed(Action::west))
            {
                store_note_ = gd_launch(detail_tid_) ? T("Starting the game...", "Avvio del gioco...")
                                                     : T("Could not start the game", "Impossibile avviare il gioco");
                feedback.play(audio::Cue::open, 0.9f);
            }
            return;
        }
        page_ate_back_ = input.is_pressed(Action::back);
        if (input.is_pressed(Action::back))
        {
            gd_view_ = -1;
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        list_theme(gd_list_);
        gd_list_.update(1.0f / 60.0f);
        const bool act = gd_list_.handle(input, feedback) == ui::Event::activated;
        const int f = gd_list_.focus();
        const auto &items = gd_list_.items();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) ? items[static_cast<std::size_t>(f)].tag : -1;
        if (gd_busy_)
            return;
        if (gd_view_ == 1 && act)
        {
            if (tag == 1000)
            {
                if (gd_saves_.empty())
                {
                    store_note_ = T("No saves to back up", "Nessun salvataggio da copiare");
                    return;
                }
                gd_busy_ = true;
                store_note_ = T("Backup in progress...", "Backup in corso...");
                if (!psplay::spawn_worker("gd_worker", &PsPlay::gd_worker, new GdJob{this, 1, detail_tid_, ""}))
                    gd_busy_ = false;
            }
            else if (tag >= 0 && tag < static_cast<int>(gd_backups_.size()))
            {
                if (gd_confirm_ != tag)
                {
                    gd_confirm_ = tag;
                    store_note_ = T("Press Cross again to restore this backup (current saves will be overwritten)",
                                    "Premi di nuovo Croce per ripristinare questo backup (i salvataggi attuali verranno sovrascritti)");
                    feedback.play(audio::Cue::modal_open, 0.8f);
                    return;
                }
                gd_confirm_ = -1;
                gd_busy_ = true;
                store_note_ = T("Restoring...", "Ripristino in corso...");
                if (!psplay::spawn_worker("gd_worker", &PsPlay::gd_worker,
                                          new GdJob{this, 2, detail_tid_, gd_backups_[static_cast<std::size_t>(tag)]}))
                    gd_busy_ = false;
            }
        }
        if (gd_view_ == 2 && tag >= 0 && tag < static_cast<int>(gd_cheats_.size()) &&
            (act || input.is_pressed(Action::west)))
        {
            const auto &c = gd_cheats_[static_cast<std::size_t>(tag)];
            const bool ok = psplay::gt::cheat_extract(gd_cheat_db(), c.entry, gd_cheat_dest(c));
            PPL_I("gametools", "cheat %s -> %s: %s", c.entry.c_str(), gd_cheat_dest(c).c_str(), ok ? "ok" : "FALLITO");
            if (!ok)
                store_note_ = T("Could not install the cheat file", "Impossibile installare il file dei cheat");
            else if (input.is_pressed(Action::west))
                store_note_ = gd_launch(detail_tid_) ? T("Cheats installed: starting the game, enable them from the etaHEN menu",
                                                         "Cheat installati: avvio del gioco, attivali dal menu di etaHEN")
                                                     : T("Cheats installed, but the game could not be started",
                                                         "Cheat installati, ma il gioco non si avvia");
            else
                store_note_ = T("Cheats installed for etaHEN: enable them in game from the etaHEN menu",
                                "Cheat installati per etaHEN: attivali in gioco dal menu di etaHEN");
            gd_open_view(2);
            feedback.play(ok ? audio::Cue::select : audio::Cue::error, 0.8f);
        }
    }
    void draw_gd_view(gfx::DrawList &list) const
    {
        if (gd_view_ < 0)
            return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.82f));
        const Rect panel{kMargin, 220, 1824 - kMargin, 800};
        list.rounded_rect(panel, 22, Color::rgb(0x0b0e17, 0.97f));
        list.bordered_rect(panel, 22, Color::rgb(0x000000, 0.0f), 1.5f, page_accent_.with_alpha(0.4f));
        const char *title = gd_view_ == 0 ? T("Trophies", "Trofei") : gd_view_ == 1 ? T("Save data", "Salvataggi") : "Cheats";
        ui::text(list, fonts.display, title, panel.x + 40, panel.y + 66, 40, kWhite);
        const std::string sub = gd_view_ == 0 ? gd_trophy_note_
                                : gd_view_ == 1 ? std::string(T("Backups in ", "Backup in ")) + gd_backup_root() + "/" + detail_tid_
                                                : std::string(T("GoldHEN database  \\xC2\\xB7  installed for etaHEN in /data/etaHEN/cheats",
                                                                "Database GoldHEN  \\xC2\\xB7  installati per etaHEN in /data/etaHEN/cheats"));
        ui::text(list, fonts.regular, sub.c_str(), panel.x + 40, panel.y + 100, 19, kWhite.with_alpha(0.55f));
        if (gd_list_.items().empty())
            ui::text(list, fonts.regular,
                     gd_view_ == 0 ? T("No trophies to show", "Nessun trofeo da mostrare")
                                   : T("No cheats in the database for this game", "Nessun cheat nel database per questo gioco"),
                     panel.cx(), panel.y + 300, 24, kWhite.with_alpha(0.5f), gfx::Align::center);
        ui::Canvas canvas{list, fonts, 0, clock_};
        gd_list_.draw(canvas);
        const char *help = gd_view_ == 1 ? T("Cross: back up / restore  \\xC2\\xB7  Circle: close", "Croce: backup / ripristina  \\xC2\\xB7  Cerchio: chiudi")
                           : gd_view_ == 2 ? T("Cross: install  \\xC2\\xB7  Square: install and start the game  \\xC2\\xB7  Circle: close",
                                               "Croce: installa  \\xC2\\xB7  Quadrato: installa e avvia il gioco  \\xC2\\xB7  Cerchio: chiudi")
                                           : T("Circle: close", "Cerchio: chiudi");
        ui::text(list, fonts.regular, store_note_.empty() || gd_view_ == 0 ? help : store_note_.c_str(), panel.x + 40,
                 panel.y + panel.h - 26, 19, store_note_.empty() || gd_view_ == 0 ? kWhite.with_alpha(0.5f) : page_accent_);
    }''')

# input e disegno della pagina
s = rep(s, '''        case Page::gamedetail:
            break;''', '''        case Page::gamedetail:
            gd_update(input, feedback); // v7.34
            break;''')
s = rep(s, '''        ui::text(list, fonts.regular, "O: torna alla home", kMargin, 1020, 21,
                 kWhite.with_alpha(0.5f));
    }''', '''        // v7.34: riquadro scelto, comandi, pannello aperto
        {
            constexpr float hw2 = 560.0f, hgap2 = 24.0f;
            const Rect sel{kMargin + gd_card_ * (hw2 + hgap2), 752.0f, hw2, 240.0f};
            list.bordered_rect(sel.inset(-4), 22, Color::rgb(0x000000, 0.0f), 3.0f, kWhite.with_alpha(0.9f));
        }
        ui::text(list, fonts.regular,
                 !store_note_.empty() && gd_view_ < 0 ? store_note_.c_str()
                 : T("Left/Right: choose  \\xC2\\xB7  Cross: open  \\xC2\\xB7  Square: start the game  \\xC2\\xB7  Circle: back",
                     "Sx/Dx: scegli  \\xC2\\xB7  Croce: apri  \\xC2\\xB7  Quadrato: avvia il gioco  \\xC2\\xB7  Cerchio: indietro"),
                 kMargin, 1030, 20, kWhite.with_alpha(0.55f));
        draw_gd_view(list);
    }''')
# intestazioni dei riquadri tradotte
s = rep(s, '''            {"TROFEI", &detail_trophies_, Color::rgb(0xf1c40f)},
            {"SALVATAGGI", &detail_saves_, Color::rgb(0x27ae60)},
            {"CHEATS", &detail_cheats_, Color::rgb(0xd4ac0d)},''', '''            {T("TROPHIES", "TROFEI"), &detail_trophies_, Color::rgb(0xf1c40f)},
            {T("SAVE DATA", "SALVATAGGI"), &detail_saves_, Color::rgb(0x27ae60)},
            {"CHEATS", &detail_cheats_, Color::rgb(0xd4ac0d)},''')
s = rep(s, '''                              sec == 0 ? "Nessun trofeo trovato per questo gioco"
                              : sec == 1 ? "Nessun salvataggio per questo Title ID"
                                         : "Copia i cheats in /data/ps_play/cheats",''', '''                              sec == 0 ? (gd_trophy_note_.empty() ? T("No trophies found", "Nessun trofeo trovato") : gd_trophy_note_.c_str())
                              : sec == 1 ? T("No saves yet: Cross to open", "Nessun salvataggio: Croce per aprire")
                                         : T("No cheats in the database for this game", "Nessun cheat nel database per questo gioco"),''')
# stato
s = rep(s, '''    std::vector<std::string> detail_trophies_, detail_saves_, detail_cheats_;''',
        '''    std::vector<std::string> detail_trophies_, detail_saves_, detail_cheats_;
    // v7.34: strumenti del gioco
    std::vector<psplay::gt::Trophy> gd_trophies_;
    std::vector<std::string> gd_saves_, gd_backups_;
    std::vector<psplay::gt::CheatFile> gd_cheats_;
    std::string gd_trophy_note_, gd_trophy_icon_, gd_result_;
    int gd_card_ = 0, gd_view_ = -1, gd_confirm_ = -1;
    bool gd_list_ready_ = false;
    mutable ui::ListView gd_list_;
    std::atomic<bool> gd_busy_{false};
    pthread_mutex_t gd_mx_ = PTHREAD_MUTEX_INITIALIZER;''')
save('src/concepts/psplay.cpp', s)
print('patch_v734_b_gametools: ok')
