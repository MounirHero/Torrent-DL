# v8.12 (a): Shop - Installed / Update badges, real update check, space check, filters
#  - Title ID, catalog version and size are read from each item (titleId field, or the
#    "PPSA12345"/"CUSA12345" pattern in name/url/description; "Size: 7.21 GB"; "Version: 01.04"
#    or "v01.04"), so it works with every catalog format.
#  - Installed version: PS5 param.json "contentVersion", PS4 param.sfo "APP_VER". The old check
#    looked for a "version" key that PS5 games don't have, and compared text instead of numbers.
#  - Grid: "INSTALLED" (green) or "UPDATE" (amber) chip on the cover.
#  - Item page: "Installed v01.02 · update v01.04" in the info line; if the download does not fit
#    in the free space of the download folder, a red warning under the button, and the first
#    Cross only warns (a second Cross within 6 s downloads anyway, sizes in catalogs can be wrong).
#  - Filters: R2 cycles All / Not installed / Installed / Updates, L2 sorts Catalog order / Name / Size.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

helpers = r'''    // ---- v8.12: what we know about a catalog item (title id, version, size) ----
    struct ItemFacts { std::string tid, ver; double gb = 0; };
    static std::string find_tid(const std::string &t)
    {
        for (std::size_t i = 0; i + 9 <= t.size(); ++i)
        {
            bool ok = true;
            for (int k = 0; k < 4 && ok; ++k) ok = t[i + k] >= 'A' && t[i + k] <= 'Z';
            for (int k = 4; k < 9 && ok; ++k) ok = t[i + k] >= '0' && t[i + k] <= '9';
            if (ok && (i == 0 || !std::isalnum(static_cast<unsigned char>(t[i - 1]))) &&
                (i + 9 == t.size() || !std::isdigit(static_cast<unsigned char>(t[i + 9]))))
            {
                const std::string p = t.substr(i, 4);
                if (p == "PPSA" || p == "CUSA" || p == "PLAS" || p == "PSPL" || p == "PCAS" || p == "PCJS" ||
                    p == "PLJM" || p == "PLJS" || p == "CUSA" || p == "PCSE" || p == "PCSB" || p == "ELJM")
                    return t.substr(i, 9);
            }
        }
        return "";
    }
    static std::string find_ver(const std::string &t)
    {
        for (const char *key : {"Version: ", "version: ", "\nv", "(v", " v"})
        {
            std::size_t a = t.find(key);
            while (a != std::string::npos)
            {
                std::size_t b = a + std::strlen(key);
                std::size_t e = b;
                while (e < t.size() && (std::isdigit(static_cast<unsigned char>(t[e])) || t[e] == '.')) ++e;
                if (e > b + 2 && t.find('.', b) < e) return t.substr(b, e - b);
                a = t.find(key, a + 1);
            }
        }
        return "";
    }
    static double find_gb(const std::string &t)
    {
        std::size_t a = t.find("Size:");
        if (a == std::string::npos) a = t.find("size:");
        if (a == std::string::npos) return 0;
        const char *p = t.c_str() + a + 5;
        char *end = nullptr;
        const double v = std::strtod(p, &end);
        if (!end || v <= 0) return 0;
        while (*end == ' ') ++end;
        if (*end == 'T' || *end == 't') return v * 1024.0;
        if (*end == 'M' || *end == 'm') return v / 1024.0;
        return v; // GB
    }
    mutable std::map<std::string, ItemFacts> facts_cache_;
    const ItemFacts &facts(const StoreItem &it) const
    {
        auto f = facts_cache_.find(it.name + "|" + it.url);
        if (f != facts_cache_.end()) return f->second;
        ItemFacts x;
        x.tid = find_tid(it.desc);
        if (x.tid.empty()) x.tid = find_tid(it.name);
        if (x.tid.empty()) x.tid = find_tid(it.url);
        for (const auto &m : it.mirrors)
            if (x.tid.empty()) x.tid = find_tid(m.second + " " + m.first);
        x.ver = find_ver(it.desc);
        if (x.ver.empty())
            for (const auto &m : it.mirrors)
                if (x.ver.empty()) x.ver = find_ver(" " + m.first);
        x.gb = find_gb(it.desc);
        return facts_cache_.emplace(it.name + "|" + it.url, x).first->second;
    }
    static std::string sfo_value(const std::string &d, const char *key)
    {
        if (d.size() < 20 || std::memcmp(d.data(), "\0PSF", 4) != 0) return "";
        auto u32 = [&](std::size_t o) { std::uint32_t v = 0; if (o + 4 <= d.size()) std::memcpy(&v, d.data() + o, 4); return v; };
        auto u16 = [&](std::size_t o) { std::uint16_t v = 0; if (o + 2 <= d.size()) std::memcpy(&v, d.data() + o, 2); return v; };
        const std::uint32_t kt = u32(8), dt = u32(12), n = u32(16);
        for (std::uint32_t i = 0; i < n && i < 256; ++i)
        {
            const std::size_t e = 20 + static_cast<std::size_t>(i) * 16;
            if (e + 16 > d.size()) break;
            const std::size_t ko = kt + u16(e);
            if (ko >= d.size() || std::strcmp(d.data() + ko, key) != 0) continue;
            const std::size_t len = u32(e + 4), off = dt + u32(e + 12);
            if (off >= d.size()) return "";
            return std::string(d.data() + off, ::strnlen(d.data() + off, std::min(len, d.size() - off)));
        }
        return "";
    }
    mutable std::map<std::string, std::string> inst_ver_cache_;
    // installed version of a title ("" = not installed)
    const std::string *installed_ver(const std::string &tid) const
    {
        if (tid.empty()) return nullptr;
        bool have = false;
        for (const auto &g : games_) if (g.second == tid) { have = true; break; }
        if (!have) return nullptr;
        auto it = inst_ver_cache_.find(tid);
        if (it != inst_ver_cache_.end()) return &it->second;
        std::string v;
        const std::string pj = read_head("/user/app/" + tid + "/sce_sys/param.json", 256 * 1024);
        const std::size_t a = pj.find("\"contentVersion\"");
        if (a != std::string::npos)
        {
            const std::size_t q1 = pj.find('"', pj.find(':', a) + 1), q2 = q1 == std::string::npos ? q1 : pj.find('"', q1 + 1);
            if (q2 != std::string::npos) v = pj.substr(q1 + 1, q2 - q1 - 1);
        }
        if (v.empty())
            for (const std::string &p : {"/user/app/" + tid + "/sce_sys/param.sfo", "/user/appmeta/" + tid + "/param.sfo"})
                if (v.empty())
                {
                    const std::string d = read_head(p, 64 * 1024);
                    v = sfo_value(d, "APP_VER");
                    if (v.empty()) v = sfo_value(d, "VERSION");
                }
        return &inst_ver_cache_.emplace(tid, v).first->second;
    }
    // numeric version compare: "01.018.000" vs "1.18" -> 0
    static int ver_cmp(const std::string &a, const std::string &b)
    {
        std::size_t i = 0, j = 0;
        while (i < a.size() || j < b.size())
        {
            long x = 0, y = 0;
            while (i < a.size() && a[i] != '.') { if (std::isdigit(static_cast<unsigned char>(a[i]))) x = x * 10 + (a[i] - '0'); ++i; }
            while (j < b.size() && b[j] != '.') { if (std::isdigit(static_cast<unsigned char>(b[j]))) y = y * 10 + (b[j] - '0'); ++j; }
            if (x != y) return x < y ? -1 : 1;
            ++i; ++j;
        }
        return 0;
    }
    // 0 not installed, 1 installed, 2 installed with an update in this catalog
    int install_state(const StoreItem &it) const
    {
        const ItemFacts &f = facts(it);
        const std::string *iv = installed_ver(f.tid);
        if (!iv) return 0;
        if (!f.ver.empty() && !iv->empty() && ver_cmp(*iv, f.ver) < 0) return 2;
        return 1;
    }
    mutable double free_gb_ = -1, free_gb_t_ = -10;
    double download_free_gb() const
    {
        if (clock_ - free_gb_t_ > 5.0)
        {
            free_gb_t_ = clock_;
            struct statvfs sv {};
            free_gb_ = ::statvfs(psplay::Downloader::kDir(), &sv) == 0
                           ? (double)sv.f_bavail * sv.f_frsize / 1073741824.0 : -1;
        }
        return free_gb_;
    }
    int shop_filter_ = 0, shop_sort_ = 0; // v8.12: R2 filter, L2 sort
    double space_warn_t_ = -100;
    void shop_apply_view()
    {
        auto m = shop_mem_.find(shop_cur_url_);
        if (m == shop_mem_.end()) return; // Library / Favourites / Settings: no filters
        std::vector<StoreItem> v;
        for (const StoreItem &it : m->second)
        {
            const int st = install_state(it);
            if ((shop_filter_ == 1 && st != 0) || (shop_filter_ == 2 && st == 0) || (shop_filter_ == 3 && st != 2))
                continue;
            v.push_back(it);
        }
        if (shop_sort_ == 1)
            std::stable_sort(v.begin(), v.end(), [](const StoreItem &a, const StoreItem &b) { return kbd_lower(a.name) < kbd_lower(b.name); });
        else if (shop_sort_ == 2)
            std::stable_sort(v.begin(), v.end(), [this](const StoreItem &a, const StoreItem &b) { return facts(a).gb > facts(b).gb; });
        shop_items_.swap(v);
        shop_filtered_ = shop_filter_ != 0;
        shop_grid_gen_ = -1;
        store_sel_ = 0;
    }

'''
s = rep(s, '        std::string bg; // v7.69: artwork di sfondo (se il catalogo lo ha)\n    };\n',
        '        std::string bg; // v7.69: artwork di sfondo (se il catalogo lo ha)\n    };\n' + helpers)

# grid chips
s = rep(s, '''                if (shop_is_fav(si)) // v7.73: preferito
                {
                    canvas.list.circle(art.x + art.w - 26, art.y + 26, 18, Color::rgb(0x000000, 0.55f));''',
        '''                if (const int ist = install_state(si)) // v8.12: Installed / Update
                {
                    const bool up = ist == 2;
                    const char *lbl = up ? T("UPDATE", "AGGIORNA") : T("INSTALLED", "INSTALLATO");
                    const float cw = context_.fonts.semibold.measure(lbl, 15) + 18;
                    canvas.list.rounded_rect({art.x + 8, art.y + 8, cw, 26}, 13,
                                             up ? Color::rgb(0xf5a623, 0.95f) : Color::rgb(0x2ecc71, 0.95f));
                    ui::text(canvas.list, context_.fonts.semibold, lbl, art.x + 8 + cw * 0.5f, art.y + 27, 15,
                             Color::rgb(0x0b0d16), gfx::Align::center);
                }
                if (shop_is_fav(si)) // v7.73: preferito
                {
                    canvas.list.circle(art.x + art.w - 26, art.y + 26, 18, Color::rgb(0x000000, 0.55f));''')

# item page: installed info in the meta line
s = rep(s, '''            ui::text(list, fonts.semibold, meta.c_str(), x, 452, 20, page_accent_);''',
        '''            {
                // v8.12: installed version / update
                const ItemFacts &f = facts(item);
                if (const std::string *iv = installed_ver(f.tid))
                {
                    std::string st = std::string(T("Installed", "Installato")) + (iv->empty() ? "" : " v" + *iv);
                    if (install_state(item) == 2)
                        st += std::string("  \\xE2\\x86\\x92  ") + T("update v", "aggiornamento v") + f.ver;
                    meta += std::string(meta.empty() ? "" : "   \\xC2\\xB7   ") + st;
                }
            }
            ui::text(list, fonts.semibold, meta.c_str(), x, 452, 20, page_accent_);''')
# space warning under the Download pill
s = rep(s, '''            ui::text(list, fonts.semibold, act, b.x + 96, b.cy() + 11, 28, Color::rgb(0x0b0d16));''',
        '''            ui::text(list, fonts.semibold, act, b.x + 96, b.cy() + 11, 28, Color::rgb(0x0b0d16));
            if (!lib_item) // v8.12: will it fit?
            {
                const double need = facts(item).gb, fr = download_free_gb();
                if (need > 0 && fr >= 0 && need > fr)
                {
                    char w[160];
                    std::snprintf(w, sizeof(w), T("Not enough space: needs %.1f GB, %.1f GB free",
                                                  "Spazio insufficiente: servono %.1f GB, liberi %.1f GB"), need, fr);
                    ui::text(list, fonts.semibold, w, b.x, b.y + b.h + 30, 20, Color::rgb(0xff6b6b));
                }
            }''')
# Cross: first press warns when it does not fit
s = rep(s, '''                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''',
        '''                    {
                        // v8.12: space check (a second Cross within 6 s downloads anyway)
                        const double need = facts(item).gb, fr = download_free_gb();
                        if (need > 0 && fr >= 0 && need > fr && clock_ - space_warn_t_ > 6.0)
                        {
                            space_warn_t_ = clock_;
                            char w[200];
                            std::snprintf(w, sizeof(w), T("Not enough space (needs %.1f GB, %.1f GB free). Press Cross again to download anyway.",
                                                          "Spazio insufficiente (servono %.1f GB, liberi %.1f GB). Premi di nuovo Croce per scaricare comunque."),
                                          need, fr);
                            store_note_ = w;
                            feedback.play(audio::Cue::error, 0.8f);
                            break;
                        }
                    }
                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''')
save('src/concepts/psplay.cpp', s)
print('patch_v812_a_shop_status: ok')
