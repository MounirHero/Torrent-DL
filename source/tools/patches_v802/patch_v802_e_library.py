# v8.02 (e): Shop - scheda "Library" in stile Orbit Store
# In coda alle schede dei cataloghi (L1/R1) c'e' "Library": una griglia con
#   - i giochi installati (icona del gioco) -> X apre la pagina del gioco (trofei, cheat, PLAY)
#   - i file scaricati nella cartella download e torrent (.pkg/.zip/.rar/.7z/.iso...)
#       .pkg -> X installa; archivi -> X apre l'elenco dei contenuti
# La scheda e' disponibile anche senza cataloghi.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) etichetta "Library" in coda alle schede
s = rep(s, '''            label += " " + nm;
            shop_labels_.push_back(label);
        }
        shop_pos_ = 0; // predefinito: il primo = PS5 exFAT quando c'e'
''', '''            label += " " + nm;
            shop_labels_.push_back(label);
        }
        shop_labels_.push_back(T("Library", "Libreria")); // v8.02: scheda libreria in coda
        shop_pos_ = 0; // predefinito: il primo = PS5 exFAT quando c'e'
''')

# 2) shop_select: l'ultima posizione e' la libreria
s = rep(s, '''    void shop_select(int pos)
    {
        if (shop_order_.empty())
            return;
        const int n = static_cast<int>(shop_order_.size());
        pos = ((pos % n) + n) % n;
        if (!shop_cur_url_.empty() && !shop_items_.empty() && !shop_filtered_)
            shop_focus_mem_[shop_cur_url_] = shop_grid_.focus();
        shop_pos_ = pos;''', '''    // v8.02: libreria (giochi installati + file scaricati)
    std::vector<StoreItem> shop_library_build() const
    {
        std::vector<StoreItem> v;
        for (const auto &g : games_)
        {
            StoreItem it;
            it.name = g.first;
            it.url = "lib:game:" + g.second;
            it.desc = std::string(T("Installed", "Installato")) + "  \\xC2\\xB7  " + g.second;
            struct stat st {};
            for (const std::string &p : {"/user/appmeta/" + g.second + "/icon0.png",
                                         "/user/app/" + g.second + "/sce_sys/icon0.png"})
                if (it.poster.empty() && ::stat(p.c_str(), &st) == 0 && st.st_size > 0)
                    it.poster = p;
            v.push_back(std::move(it));
        }
        static const char *const kExt[] = {"pkg", "zip", "rar", "7z", "iso", "exfat", "ffpkg", "tar", "gz"};
        for (const std::string dir : {std::string(psplay::Downloader::kDir()),
                                      std::string(psplay::dp("/data/ps_play/torrents"))})
            if (DIR *d = ::opendir(dir.c_str()))
            {
                while (dirent *de = ::readdir(d))
                {
                    if (de->d_name[0] == '.') continue;
                    const std::string nm = de->d_name;
                    const std::size_t dot = nm.rfind('.');
                    if (dot == std::string::npos) continue;
                    std::string ext = nm.substr(dot + 1);
                    for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    bool ok = false;
                    for (const char *e : kExt) if (ext == e) ok = true;
                    if (!ok) continue;
                    const std::string full = dir + "/" + nm;
                    struct stat st {};
                    if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
                    StoreItem it;
                    it.name = nm;
                    it.url = "lib:file:" + full;
                    char sz[48];
                    std::snprintf(sz, sizeof(sz), "%.1f GB", st.st_size / 1073741824.0);
                    it.desc = std::string(T("Downloaded", "Scaricato")) + "  \\xC2\\xB7  " + sz + "  \\xC2\\xB7  " + full;
                    v.push_back(std::move(it));
                }
                ::closedir(d);
            }
        return v;
    }
    bool shop_is_library() const { return shop_cur_url_ == "lib:"; }

    void shop_select(int pos)
    {
        const int n = static_cast<int>(shop_order_.size()) + 1; // v8.02: +1 = Library
        pos = ((pos % n) + n) % n;
        if (!shop_cur_url_.empty() && !shop_items_.empty() && !shop_filtered_)
            shop_focus_mem_[shop_cur_url_] = shop_grid_.focus();
        if (pos == n - 1) // v8.02: libreria
        {
            shop_pos_ = pos;
            shop_cur_url_ = "lib:";
            shop_filtered_ = false;
            ++shop_gen_;
            shop_items_ = shop_library_build();
            shop_loading_.clear();
            shop_grid_gen_ = -1;
            shop_focus_restore_ = 0;
            store_note_ = std::string(T("Library: ", "Libreria: ")) + std::to_string(shop_items_.size()) +
                          T(" items", " elementi");
            return;
        }
        shop_pos_ = pos;''')

# 3) intestazione della griglia
s = rep(s, '''            ui::text(list, fonts.display, shop_filtered_ ? T("Search results", "Risultati della ricerca")
                                                         : T("All games", "Tutti i giochi"),''',
        '''            ui::text(list, fonts.display, shop_filtered_ ? T("Search results", "Risultati della ricerca")
                                          : shop_is_library() ? T("Your library", "La tua libreria")
                                                         : T("All games", "Tutti i giochi"),''')
s = rep(s, '''                              : "Catalogo vuoto o non raggiungibile. L1/R1: cambia catalogo.",''',
        '''                              : shop_is_library() ? T("Library is empty: install games or download files.",
                                                      "Libreria vuota: installa giochi o scarica file.")
                              : T("Empty or unreachable catalog. L1/R1: change catalog.",
                                  "Catalogo vuoto o non raggiungibile. L1/R1: cambia catalogo."),''')

# 4) scheda del titolo: azione per le voci della libreria
s = rep(s, '''                shop_mirror_ = std::clamp(shop_mirror_, 0, std::max(0, nm - 1));
                if (input.is_pressed(Action::confirm))
                {''', '''                shop_mirror_ = std::clamp(shop_mirror_, 0, std::max(0, nm - 1));
                if (input.is_pressed(Action::confirm) && item.url.rfind("lib:", 0) == 0) // v8.02
                {
                    if (item.url.rfind("lib:game:", 0) == 0)
                    {
                        load_game_detail(item.url.substr(9));
                        page_ = Page::gamedetail;
                        apply_palette(false);
                        feedback.play(audio::Cue::open, 0.9f);
                    }
                    else
                    {
                        const std::string path = item.url.substr(9);
                        if (has_ext(path.c_str(), {"pkg"}))
                        {
                            store_note_ = psplay::pkg_install_start(path.c_str()) == 0
                                ? T("PKG install started", "Installazione PKG avviata")
                                : T("Could not start the PKG install", "Impossibile avviare l'installazione");
                            feedback.play(audio::Cue::open, 0.9f);
                        }
                        else
                            av_open(path, feedback);
                    }
                    break;
                }
                if (input.is_pressed(Action::confirm))
                {''')

# 5) disegno della scheda: niente stato download per le voci della libreria, pulsante giusto
s = rep(s, '''        std::uint64_t dl_done_b = 0, dl_tot_b = 0;
        for (const auto &di : downloader_.snapshot())''', '''        std::uint64_t dl_done_b = 0, dl_tot_b = 0;
        const bool lib_item = item.url.rfind("lib:", 0) == 0; // v8.02
        if (!lib_item)
        for (const auto &di : downloader_.snapshot())''')
s = rep(s, '''        if (!dl_active && !dl_done)
            if (const pp_dl_info *q = shop_dl_find(item.name))''',
        '''        if (!dl_active && !dl_done && !lib_item)
            if (const pp_dl_info *q = shop_dl_find(item.name))''')
s = rep(s, '''            ui::text(list, fonts.semibold, T("Download", "Scarica"), b.x + 96, b.cy() + 11,
                     28, Color::rgb(0x0b0d16));''', '''            const char *act = !lib_item ? T("Download", "Scarica")
                              : item.url.rfind("lib:game:", 0) == 0 ? T("Play", "Gioca")
                              : has_ext(item.url.c_str(), {"pkg"}) ? T("Install", "Installa")
                              : T("Open", "Apri");
            ui::text(list, fonts.semibold, act, b.x + 96, b.cy() + 11, 28, Color::rgb(0x0b0d16));''')
# 6) L1/R1 funziona anche con un solo catalogo (o nessuno): c'e' sempre la Library
s = rep(s, '''            if (shop_order_.size() > 1)
            {
                shop_select(shop_pos_ + (input.is_pressed(Action::page_next) ? 1 : -1));''',
        '''            if (!shop_labels_.empty()) // v8.02: cataloghi + Library
            {
                shop_select(shop_pos_ + (input.is_pressed(Action::page_next) ? 1 : -1));''')
save('src/concepts/psplay.cpp', s)
print('patch_v802_e_library: ok')
