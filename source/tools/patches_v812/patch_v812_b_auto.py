# v8.12 (b): filters on L2/R2, automatic PKG install, mirror fallback
#  - Shop grid: R2 cycles the filter (All / Not installed / Installed / Updates), L2 the order
#    (Catalog / Name / Size). Changing catalog resets both. The grid title says what is active.
#  - Install after download (Settings > System, new setting 57, on by default): when a .pkg
#    started from PS Play finishes, the install starts on its own (local and background downloads).
#  - Mirror fallback: when a Shop download fails (not a captcha), the next mirror of the same game
#    starts automatically, up to the last one; a note says which mirror is in use.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# --- filters on L2/R2 ---
s = rep(s, '''    void update_shop(const InputFrame &input, app::Feedback &feedback)
    {
        shop_ui_tick();''', '''    void update_shop(const InputFrame &input, app::Feedback &feedback)
    {
        shop_ui_tick();
        if (!shop_qr_ && shop_mem_.count(shop_cur_url_) &&
            (input.is_pressed(Action::jump_next) || input.is_pressed(Action::jump_prev))) // v8.12
        {
            if (input.is_pressed(Action::jump_next)) shop_filter_ = (shop_filter_ + 1) % 4;
            else shop_sort_ = (shop_sort_ + 1) % 3;
            shop_apply_view();
            static const char *const kF[] = {"All", "Not installed", "Installed", "Updates"};
            static const char *const kFi[] = {"Tutti", "Non installati", "Installati", "Aggiornamenti"};
            static const char *const kS[] = {"Catalog order", "Name", "Size"};
            static const char *const kSi[] = {"Ordine del catalogo", "Nome", "Dimensione"};
            store_note_ = std::string(T(kF[shop_filter_], kFi[shop_filter_])) + "  \\xC2\\xB7  " +
                          T(kS[shop_sort_], kSi[shop_sort_]) + "  \\xC2\\xB7  " + std::to_string(shop_items_.size());
            feedback.play(audio::Cue::tab, 0.85f);
            return;
        }''')
s = rep(s, '''    void shop_select(int pos)
    {''', '''    void shop_select(int pos)
    {
        shop_filter_ = 0; // v8.12: a new catalog starts unfiltered
        shop_sort_ = 0;''')
s = rep(s, '''                                          : shop_is_settings() ? T("Shop settings", "Impostazioni dello shop")''',
        '''                                          : shop_is_settings() ? T("Shop settings", "Impostazioni dello shop")
                                          : shop_filter_ == 1 ? T("Not installed", "Non installati")
                                          : shop_filter_ == 2 ? T("Installed", "Installati")
                                          : shop_filter_ == 3 ? T("Updates available", "Aggiornamenti disponibili")''')

# --- setting 57: install after download ---
s = rep(s, '''            {T("Night mode", "Modalità notte"), &night_mode_, 0, 1, kOnOff},                   // v8.11''',
        '''            {T("Night mode", "Modalità notte"), &night_mode_, 0, 1, kOnOff},                   // v8.11
            {T("Install after download", "Installa dopo il download"), &auto_install_, 0, 1, kOnOff}, // v8.12''')
s = rep(s, '''            {20, 49, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54 logs QR, 55 news)''',
        '''            {20, 49, 57, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54, 55; v8.12: + 57)''')
s = rep(s, '''        Row rows[57]; // v8.10: + send logs to phone, scene news; v8.11: + night mode''',
        '''        Row rows[58]; // v8.10: logs, news; v8.11: night mode; v8.12: install after download''')
s = rep(s, '''        rows[56] = {T("Night mode", "Modalità notte"), ""}; // v8.11''',
        '''        rows[57] = {T("Install after download", "Installa dopo il download"), ""}; // v8.12
        std::snprintf(rows[57].value, 32, "%s", auto_install_ ? T("On", "Attivo") : T("Off", "Spento"));
        rows[56] = {T("Night mode", "Modalità notte"), ""}; // v8.11''')
s = rep(s, '''            if (settings_sel_ == 56) // v8.11: night mode''', '''            if (settings_sel_ == 57) // v8.12: install after download
                if (FILE *af = std::fopen(psplay::dp("/data/ps_play/config/auto_install.txt"), "wb"))
                {
                    std::fprintf(af, "%d\\n", auto_install_);
                    std::fclose(af);
                }
            if (settings_sel_ == 56) // v8.11: night mode''')
s = rep(s, '''    int night_mode_ = 0; // v8.11''', '''    int night_mode_ = 0; // v8.11
    int auto_install_ = 1; // v8.12: install .pkg downloads on their own
    std::set<std::string> auto_installed_; // .pkg paths already installed (kept on disk)
    bool auto_installed_loaded_ = false;
    bool auto_install_seen(const std::string &dest)
    {
        if (!auto_installed_loaded_)
        {
            auto_installed_loaded_ = true;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/auto_installed.txt"), "rb"))
            {
                char ln[1024];
                while (std::fgets(ln, sizeof(ln), f))
                {
                    ln[std::strcspn(ln, "\\r\\n")] = 0;
                    if (ln[0]) auto_installed_.insert(ln);
                }
                std::fclose(f);
            }
        }
        if (auto_installed_.count(dest)) return true;
        auto_installed_.insert(dest);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/auto_installed.txt"), "ab"))
        {
            std::fprintf(f, "%s\\n", dest.c_str());
            std::fclose(f);
        }
        return false;
    }
    // v8.12: mirrors of the games started from the Shop (url -> name, dir, mirrors, current index)
    struct MirrorPlan { std::string name, dir; std::vector<std::string> urls; std::size_t at = 0; };
    std::map<std::string, MirrorPlan> mirror_plans_;''')
s = rep(s, '''            video_.set_night(night_mode_ != 0);
        }''', '''            video_.set_night(night_mode_ != 0);
            if (FILE *af = std::fopen(psplay::dp("/data/ps_play/config/auto_install.txt"), "rb")) // v8.12
            {
                int av = 1;
                if (std::fscanf(af, "%d", &av) == 1) auto_install_ = av ? 1 : 0;
                std::fclose(af);
            }
        }''')

# --- remember the mirrors when a Shop download starts ---
s = rep(s, '''                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''',
        '''                    if (item.mirrors.size() > 1) // v8.12: fallback to the other mirrors
                    {
                        MirrorPlan mp;
                        mp.name = item.name;
                        mp.dir = psplay::Downloader::kDir();
                        for (std::size_t mi = 0; mi < item.mirrors.size(); ++mi)
                            mp.urls.push_back(item.mirrors[(static_cast<std::size_t>(shop_mirror_) + mi) % item.mirrors.size()].second);
                        mirror_plans_[url] = mp;
                    }
                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''')

# --- in probe_tick's scan: auto-install finished .pkg, next mirror on failure ---
s = rep(s, '''            const pp_dl_info &d = items[i];
            if (d.state != PP_DL_ERROR || browser_opened_ids_.count(d.id)) continue;''',
        '''            const pp_dl_info &d = items[i];
            // v8.12: install a finished .pkg on its own
            if (d.state == PP_DL_DONE && auto_install_ && d.dest[0] && has_ext(d.dest, {"pkg"}) &&
                !auto_install_seen(d.dest)) // once per file, also across restarts
            {
                const std::string dest = d.dest;
                const int rc = psplay::pkg_install_start(dest.c_str());
                store_note_ = rc == 0 ? std::string(T("Installing: ", "Installazione: ")) + d.label
                                      : std::string(T("Could not start the install: ", "Installazione non avviata: ")) + d.label;
                PPL_I("dl", "auto-install %s -> rc=%d", dest.c_str(), rc);
                continue;
            }
            if (d.state != PP_DL_ERROR || browser_opened_ids_.count(d.id)) continue;
            {
                // v8.12: not a captcha -> try the next mirror of the same game
                std::string el = d.err;
                for (char &c : el) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool captcha = el.find("captcha") != std::string::npos || el.find("cloudflare") != std::string::npos ||
                                     el.find("browser") != std::string::npos;
                auto mp = mirror_plans_.find(d.url);
                if (!captcha && mp != mirror_plans_.end() && mp->second.at + 1 < mp->second.urls.size())
                {
                    MirrorPlan next = mp->second;
                    ++next.at;
                    const std::string nurl = next.urls[next.at], from = d.label;
                    browser_opened_ids_.insert(d.id); // handled
                    pp_dl_remove(d.id);
                    mirror_plans_.erase(mp);
                    mirror_plans_[nurl] = next;
                    start_download(next.name, nurl, next.dir);
                    char nb[200];
                    std::snprintf(nb, sizeof(nb), T("Mirror failed: trying mirror %d of %d for ", "Mirror non riuscito: provo il mirror %d di %d per "),
                                  static_cast<int>(next.at + 1), static_cast<int>(next.urls.size()));
                    store_note_ = nb + from;
                    PPL_I("dl", "mirror fallback %s -> %s", from.c_str(), nurl.c_str());
                    continue;
                }
                if (!captcha)
                    continue;
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v812_b_auto: ok')
