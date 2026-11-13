# v9.17 (a): Shop settings - a real page INSIDE the Shop (user asked twice). Before: the last Shop section ("Settings")
#  jumped to the app's Settings > Network > Downloads (v8.68) and its grid cards were read-only.
#  Now a list, like the Payload Hub tools: CATALOGS (each with origin and titles, X opens it; reload; add from a link),
#  DOWNLOAD (destination Console/USB 1-4 - same file and checks as Settings - free space per drive, the queue),
#  YOUR APPS (installed/library, updates available, favourites - open the Shop views), SAVES (back up every game now,
#  manual copies the automatic cleanup never touches; automatic backups off/weekly/daily), CACHE (catalog cache).
#  Circle still leaves the Shop; L1/R1 still change section.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')

# no more jump to the app's Settings
p, n = re.subn(r'\n            if \(which == 2\) // v8\.68: the real download settings, Circle comes back here\n            \{\n.*?\n                return;\n            \}', '\n            // v9.17: Settings is the Shop settings page (was: a jump to the app Settings)', p, flags=re.S)
assert n == 1, n

p = rep(p, '''    int pkg_icon_budget_ = 1;                 // v9.14: new icons decoded this frame''', '''    int pkg_icon_budget_ = 1;                 // v9.14: new icons decoded this frame
    ui::ListView shs_list_;                   // v9.17: Shop settings page
    bool shs_ui_ = false, shs_dirty_ = true;
    float shs_refresh_ = 0.0f;''')

p = rep(p, '''    void update_shop(const InputFrame &input, app::Feedback &feedback)
    {''', '''    // ================= v9.17: Shop settings, a page inside the Shop =================
    void shs_apply_dl_dir() // same checks and file as Settings > Network > Downloads (row 85)
    {
        std::string dir = "/data/ps_play/downloads";
        if (dl_dir_sel_ > 0)
        {
            const std::string drive = "/mnt/usb" + std::to_string(dl_dir_sel_ - 1);
            DIR *dd = ::opendir(drive.c_str()); // opendir: stat can fail in the sandbox
            if (dd) ::closedir(dd);
            if (!dd)
            {
                store_note_ = std::string(T("No USB drive in ", "Nessuna chiavetta USB in ")) + drive;
                dl_dir_sel_ = 0;
            }
            else
                dir = drive + "/ps_play/downloads";
        }
        if (FILE *df = std::fopen(psplay::dp("/data/ps_play/config/download_dir.txt"), "wb")) { std::fprintf(df, "%s\\n", dir.c_str()); std::fclose(df); }
        psplay::dl_dir_cache().clear();
        if (dl_dir_sel_ > 0 || store_note_.empty())
            store_note_ = std::string(T("Downloads go to ", "I download vanno in ")) + psplay::dl_dir();
    }
    void shs_backup_now()
    {
        if (games_.empty()) { store_note_ = T("No games installed", "Nessun gioco installato"); return; }
        if (save_bk_busy_.exchange(true)) { store_note_ = T("A backup is already running", "Un backup e' gia' in corso"); return; }
        std::vector<std::string> tids;
        for (const auto &g : games_) tids.push_back(g.second);
        const std::string root = gd_backup_root();
        const long now = static_cast<long>(std::time(nullptr));
        std::thread([this, tids, root, now] {
            psplay::log::thread_enter("save_backup");
            int ok = 0;
            for (const std::string &tid : tids)
            {
                psplay::gt::CopyStats st;
                std::string dir, msg;
                if (psplay::gt::backup_saves(root, tid, "", dir, st, msg)) ++ok; // manual: never removed by the cleanup
            }
            save_bk_last_ = now;
            save_bk_write();
            PPL_I("savebk", "manual save backup (Shop settings): %d of %zu games", ok, tids.size());
            pp_webui_push_event((std::string("Saves backed up: ") + std::to_string(ok) + " games").c_str());
            save_bk_busy_.store(false);
        }).detach();
        store_note_ = T("Backing up the saves in the background...", "Backup dei salvataggi in background...");
    }
    void shs_rebuild()
    {
        shs_dirty_ = false;
        std::vector<ui::ListItem> v;
        auto header = [&v](const char *t) { ui::ListItem it; it.title = t; it.header = true; v.push_back(std::move(it)); };
        auto row = [&v](int tag, const std::string &t, const std::string &sub, const std::string &val, bool chev, bool dis) {
            ui::ListItem it;
            it.title = t; it.subtitle = sub; it.value = val; it.tag = tag; it.chevron = chev; it.disabled = dis;
            v.push_back(std::move(it));
        };
        header(T("CATALOGS", "CATALOGHI"));
        for (std::size_t i = 0; i < catalogs_.size(); ++i)
        {
            const ShopCatalog &c = catalogs_[i];
            const std::string src = c.url.rfind("file:///app0/", 0) == 0 ? T("built into PS Play", "integrato in PS Play")
                                    : c.url.find("/mnt/usb") != std::string::npos ? T("from a USB drive", "da chiavetta USB")
                                    : c.url.rfind("file://", 0) == 0 ? T("your file in /data/ps_play/catalogs", "tuo file in /data/ps_play/catalogs")
                                                                    : c.url;
            const auto m = shop_mem_.find(c.url);
            row(1000 + static_cast<int>(i), c.section + "  \\xC2\\xB7  " + c.name, src,
                m != shop_mem_.end() ? std::to_string(m->second.size()) + T(" titles", " titoli") : T("not opened yet", "non ancora aperto"),
                true, false);
        }
        row(1, T("Reload the catalogs", "Ricarica i cataloghi"), T("Reads the catalog folder again and downloads the online ones again",
            "Rilegge la cartella dei cataloghi e riscarica quelli online"), "", false, false);
        row(2, T("Add a catalog from a link", "Aggiungi un catalogo da un link"), T("Downloads a .json catalog into /data/ps_play/catalogs, then Reload",
            "Scarica un catalogo .json in /data/ps_play/catalogs, poi Ricarica"), "", true, false);
        header("DOWNLOAD");
        row(10, T("Download destination", "Destinazione dei download"), psplay::dl_dir(),
            dl_dir_sel_ == 0 ? std::string("Console") : "USB " + std::to_string(dl_dir_sel_), false, false);
        for (const char *mp : {"/data", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"})
        {
            unsigned long long freeb = 0, totb = 0;
            if (!disk_space(mp, freeb, totb) || totb == 0) continue;
            row(-1, std::string(std::strcmp(mp, "/data") == 0 ? T("Console storage", "Memoria della console") : T("USB drive ", "Chiavetta USB ")) +
                        (std::strcmp(mp, "/data") == 0 ? "" : mp + 8),
                mp, shop_human_bytes(freeb) + T(" free of ", " liberi su ") + shop_human_bytes(totb), false, true);
        }
        row(11, T("Open the download queue", "Apri la coda dei download"), "", "", true, false);
        header(T("YOUR APPS", "LE TUE APP"));
        row(20, T("Installed games and apps", "Giochi e app installati"), T("Your library, with the installed version", "La tua libreria, con la versione installata"),
            std::to_string(games_.size()), true, false);
        row(21, T("Updates available", "Aggiornamenti disponibili"), T("Catalog titles newer than the installed version", "Titoli del catalogo piu' recenti della versione installata"),
            "", true, false);
        row(22, T("Favourites", "Preferiti"), "", "", true, false);
        header(T("SAVES", "SALVATAGGI"));
        std::string last;
        if (save_bk_last_ > 0)
        {
            const std::time_t t = static_cast<std::time_t>(save_bk_last_);
            char b[40];
            if (const std::tm *lt = std::localtime(&t)) std::strftime(b, sizeof b, "%d/%m/%Y %H:%M", lt); else b[0] = 0;
            last = b;
        }
        row(30, T("Back up all saves now", "Backup di tutti i salvataggi adesso"), gd_backup_root(),
            save_bk_busy_.load() ? T("running...", "in corso...") : last, false, false);
        row(31, T("Automatic backups", "Backup automatici"), T("Keeps the 3 newest automatic copies of every game", "Tiene le 3 copie automatiche piu' recenti di ogni gioco"),
            save_bk_mode_ == 0 ? T("Off", "No") : save_bk_mode_ == 1 ? T("Weekly", "Settimanali") : T("Daily", "Giornalieri"), false, false);
        header("CACHE");
        row(40, T("Clear the catalog cache", "Svuota la cache dei cataloghi"), psplay::data_root() + "/cache/catalogs", "", false, false);
        rebuild_keep(shs_list_, std::move(v));
    }
    void shs_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!shs_ui_)
        {
            shs_ui_ = true;
            list_setup(shs_list_);
            shs_list_.set_bounds({kMargin, 310, 1824 - kMargin, 700});
            shs_list_.style.row_height = 72.0f;
            shs_list_.style.title_size = 24.0f;
            shs_list_.style.subtitle_size = 16.0f;
            shs_dirty_ = true;
        }
        list_theme(shs_list_);
        shs_refresh_ += fm_dt_;
        if (shs_refresh_ > 1.0f) { shs_refresh_ = 0.0f; shs_dirty_ = true; } // backup state, free space
        if (shs_dirty_)
            shs_rebuild();
        shs_list_.update(fm_dt_);
        if (shs_list_.handle(input, feedback) != ui::Event::activated)
            return;
        const auto &rows = shs_list_.items();
        const int f = shs_list_.focus();
        if (f < 0 || f >= static_cast<int>(rows.size()) || rows[static_cast<std::size_t>(f)].header)
            return;
        const int tag = rows[static_cast<std::size_t>(f)].tag;
        const int nord = static_cast<int>(shop_order_.size());
        feedback.play(audio::Cue::open, 0.9f);
        if (tag >= 1000) // open that catalog
        {
            for (int k = 0; k < nord; ++k)
                if (shop_order_[static_cast<std::size_t>(k)] == tag - 1000) { shop_select(k); return; }
        }
        else if (tag == 1)
        {
            shop_mem_.clear();
            rm_tree(psplay::data_root() + "/cache/catalogs");
            load_shop_catalogs();
            shop_select(static_cast<int>(shop_order_.size()) + 2); // stay here
            store_note_ = T("Catalogs reloaded", "Cataloghi ricaricati");
        }
        else if (tag == 2)
            kbd_open(95, feedback, "https://");
        else if (tag == 10)
        {
            dl_dir_sel_ = (dl_dir_sel_ + 1) % 5;
            shs_apply_dl_dir();
        }
        else if (tag == 11)
            page_ = Page::downloads;
        else if (tag == 20)
            shop_select(nord);
        else if (tag == 21)
        {
            shop_select(0);
            shop_filter_ = 3; // updates available
        }
        else if (tag == 22)
            shop_select(nord + 1);
        else if (tag == 30)
            shs_backup_now();
        else if (tag == 31)
        {
            save_bk_mode_ = (save_bk_mode_ + 1) % 3;
            save_bk_write();
        }
        else if (tag == 40)
        {
            rm_tree(psplay::data_root() + "/cache/catalogs");
            shop_mem_.clear();
            store_note_ = T("Catalog cache cleared", "Cache dei cataloghi svuotata");
        }
        shs_dirty_ = true;
    }
    void draw_shs(ui::Canvas &canvas) const
    {
        ui::text(canvas.list, context_.fonts.display, T("Shop settings", "Impostazioni dello shop"), kMargin, 280, 30, kWhite);
        shs_list_.draw(canvas);
        if (!store_note_.empty())
            ui::text(canvas.list, context_.fonts.regular, store_note_.c_str(), 1872, 280, 19, Color::rgb(0x58d68d), gfx::Align::right);
    }

    void update_shop(const InputFrame &input, app::Feedback &feedback)
    {''')
p = rep(p, '''            return;
        }
        if (!shop_items_.empty() && !input.is_pressed(Action::back) &&
            shop_grid_.handle(input, feedback) == ui::Event::activated)''', '''            return;
        }
        if (shop_is_settings() && !input.is_pressed(Action::back)) // v9.17: the Shop settings page
        {
            shs_update(input, feedback);
            return;
        }
        if (!shop_items_.empty() && !input.is_pressed(Action::back) &&
            shop_grid_.handle(input, feedback) == ui::Event::activated)''')
p = rep(p, '''        if (!shop_items_.empty())
            shop_grid_.draw(canvas);
        else if (!shop_loading_.empty())
            draw_grid_skeleton(list);''', '''        if (shop_is_settings())
            draw_shs(canvas); // v9.17
        else if (!shop_items_.empty())
            shop_grid_.draw(canvas);
        else if (!shop_loading_.empty())
            draw_grid_skeleton(list);''')
p = rep(p, '''        draw_switcher(list, shop_labels_, shop_pos_, 128.0f);
        if (!shop_items_.empty())''', '''        draw_switcher(list, shop_labels_, shop_pos_, 128.0f);
        if (!shop_items_.empty() && !shop_is_settings()) // v9.17: the settings page has its own title''')
# keyboard: catalog link
p = rep(p, '''        if (kbd_target_ == 93) // v9.07: browser address (words -> search)''', '''        if (kbd_target_ == 95) // v9.17: Shop settings - a catalog from a link
        {
            std::string u = q;
            while (!u.empty() && u.back() == ' ') u.pop_back();
            while (!u.empty() && u.front() == ' ') u.erase(0, 1);
            if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0)
            {
                const std::string dir = psplay::data_root() + "/catalogs";
                ::mkdir(dir.c_str(), 0777);
                std::string name = u.substr(u.rfind('/') + 1);
                if (const std::size_t qm = name.find('?'); qm != std::string::npos) name.erase(qm);
                if (name.size() < 6 || name.compare(name.size() - 5, 5, ".json") != 0) name += ".json";
                start_download(name, u, dir);
                store_note_ = T("Catalog downloading - then Reload the catalogs", "Catalogo in download - poi Ricarica i cataloghi");
            }
            else
                store_note_ = T("A catalog link starts with http:// or https://", "Un link di catalogo inizia con http:// o https://");
            shs_dirty_ = true;
            return;
        }
        if (kbd_target_ == 93) // v9.07: browser address (words -> search)''')
save('src/concepts/psplay.cpp', p)
print('patch_v917_a_shop_settings: ok')
