# v8.06 (e): Shop - schede "Favourites" e "Settings" (stile Orbit Store)
# Dopo i cataloghi, con L1/R1, ora ci sono tre schede: Library, Favourites, Settings.
#  - Favourites: i titoli col cuore, da tutti i cataloghi (X apre la scheda, Triangolo toglie).
#  - Settings: spazio libero su /data e sulle chiavette, cartella di download, download in
#    background, download simultanei, risoluzione dei link, versione e Title ID.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
if '#include <sys/statvfs.h>' not in s:
    s = s.replace('#include "ppcore/pp_cheats.h"', '#include <sys/statvfs.h>\n#include "ppcore/pp_cheats.h"', 1)

# etichette: Library, Favourites, Settings
s = rep(s, '        shop_labels_.push_back(T("Library", "Libreria")); // v8.02: scheda libreria in coda',
        '''        shop_labels_.push_back(T("Library", "Libreria"));       // v8.02
        shop_labels_.push_back(T("Favourites", "Preferiti"));   // v8.06
        shop_labels_.push_back(T("Settings", "Impostazioni"));  // v8.06''')

# costruzione delle due nuove viste
s = rep(s, '    bool shop_is_library() const { return shop_cur_url_ == "lib:"; }',
        '''    bool shop_is_library() const { return shop_cur_url_ == "lib:"; }
    bool shop_is_favs() const { return shop_cur_url_ == "favs:"; }
    bool shop_is_settings() const { return shop_cur_url_ == "set:"; }
    // v8.06: i preferiti di tutti i cataloghi (la chiave e' "sezione|nome")
    std::vector<StoreItem> shop_favs_build()
    {
        shop_favs_load();
        std::vector<StoreItem> v;
        for (const std::string &k : shop_favs_)
        {
            const std::size_t bar = k.find('|');
            StoreItem it;
            it.name = bar == std::string::npos ? k : k.substr(bar + 1);
            it.desc = bar == std::string::npos ? std::string() : k.substr(0, bar);
            it.url = "fav:" + k;
            for (const auto &mem : shop_mem_)      // copertina dal catalogo gia' letto
                for (const StoreItem &si : mem.second)
                    if (si.name == it.name && it.poster.empty())
                    { it.poster = si.poster; it.url = si.url; it.mirrors = si.mirrors; it.bg = si.bg; }
            v.push_back(std::move(it));
        }
        std::sort(v.begin(), v.end(), [](const StoreItem &a, const StoreItem &b) { return a.name < b.name; });
        return v;
    }
    static std::string shop_human_bytes(unsigned long long b)
    {
        char t[48];
        if (b >= (1ULL << 40)) std::snprintf(t, sizeof(t), "%.1f TB", b / 1099511627776.0);
        else if (b >= (1ULL << 30)) std::snprintf(t, sizeof(t), "%.1f GB", b / 1073741824.0);
        else std::snprintf(t, sizeof(t), "%.0f MB", b / 1048576.0);
        return t;
    }
    // v8.06: spazio, cartelle e opzioni dei download (riga = voce informativa)
    std::vector<StoreItem> shop_settings_build()
    {
        std::vector<StoreItem> v;
        auto add = [&v](const std::string &name, const std::string &desc) {
            StoreItem it; it.name = name; it.desc = desc; it.url = "set:"; v.push_back(std::move(it));
        };
        for (const char *mp : {"/data", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"})
        {
            struct statvfs sv {};
            if (::statvfs(mp, &sv) != 0 || sv.f_blocks == 0)
                continue;
            const unsigned long long freeb = (unsigned long long)sv.f_bavail * sv.f_frsize;
            const unsigned long long totb = (unsigned long long)sv.f_blocks * sv.f_frsize;
            const int pct = totb ? (int)(100ULL * (totb - freeb) / totb) : 0;
            add(std::string(mp) + "  \\xC2\\xB7  " + shop_human_bytes(freeb) + T(" free", " liberi"),
                shop_human_bytes(totb) + T(" total  \\xC2\\xB7  used ", " in totale  \\xC2\\xB7  usato ") +
                std::to_string(pct) + "%");
        }
        add(T("Download folder", "Cartella dei download"), psplay::Downloader::kDir());
        add(T("Torrent folder", "Cartella dei torrent"), psplay::dp("/data/ps_play/torrents"));
        add(T("Background downloads", "Download in background"),
            psplay::BgDl::get().enabled() ? T("On: they continue with the app closed",
                                              "Attivi: continuano ad app chiusa")
                                          : T("Off: they stop when the app closes",
                                              "Spenti: si fermano chiudendo l'app"));
        add(T("Simultaneous downloads", "Download simultanei"), std::to_string(dl_parallel_));
        add(T("Link handling", "Gestione dei link"),
            T("Direct file, host resolver or system browser, chosen automatically",
              "File diretto, risolutore dell'host o browser di sistema, scelti da soli"));
        add(T("Catalogs", "Cataloghi"), std::to_string(catalogs_.size()) +
            T(" loaded  \\xC2\\xB7  /data/ps_play/catalogs", " caricati  \\xC2\\xB7  /data/ps_play/catalogs"));
        add("PS Play Native GL v8.06", "PSPL47000");
        return v;
    }''')

# shop_select: tre schede speciali in coda
s = rep(s, '''        const int n = static_cast<int>(shop_order_.size()) + 1; // v8.02: +1 = Library''',
        '''        const int n = static_cast<int>(shop_order_.size()) + 3; // v8.06: Library, Favourites, Settings''')
s = rep(s, '''        if (pos == n - 1) // v8.02: libreria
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
        }''', '''        if (pos >= n - 3) // v8.06: Library, Favourites, Settings
        {
            const int which = pos - (n - 3);
            shop_pos_ = pos;
            shop_cur_url_ = which == 0 ? "lib:" : which == 1 ? "favs:" : "set:";
            shop_filtered_ = false;
            ++shop_gen_;
            shop_items_ = which == 0 ? shop_library_build()
                        : which == 1 ? shop_favs_build()
                                     : shop_settings_build();
            shop_loading_.clear();
            shop_grid_gen_ = -1;
            shop_focus_restore_ = 0;
            static const char *const kN[] = {"Library", "Favourites", "Settings"};
            static const char *const kI[] = {"Libreria", "Preferiti", "Impostazioni"};
            store_note_ = std::string(T(kN[which], kI[which])) + ": " +
                          std::to_string(shop_items_.size()) + T(" items", " elementi");
            return;
        }''')

# intestazione della griglia
s = rep(s, '''                                          : shop_is_library() ? T("Your library", "La tua libreria")''',
        '''                                          : shop_is_library() ? T("Your library", "La tua libreria")
                                          : shop_is_favs() ? T("Your favourites", "I tuoi preferiti")
                                          : shop_is_settings() ? T("Shop settings", "Impostazioni dello shop")''')
s = rep(s, '''                              : shop_is_library() ? T("Library is empty: install games or download files.",
                                                      "Libreria vuota: installa giochi o scarica file.")''',
        '''                              : shop_is_library() ? T("Library is empty: install games or download files.",
                                                      "Libreria vuota: installa giochi o scarica file.")
                              : shop_is_favs() ? T("No favourites yet: press Triangle on a game.",
                                                   "Nessun preferito: premi Triangolo su un gioco.")''')

# nella scheda delle impostazioni X non scarica
s = rep(s, '''                if (input.is_pressed(Action::confirm) && item.url.rfind("lib:", 0) == 0) // v8.02''',
        '''                if (input.is_pressed(Action::confirm) && item.url.rfind("set:", 0) == 0) // v8.06: sola lettura
                    break;
                if (input.is_pressed(Action::confirm) && item.url.rfind("lib:", 0) == 0) // v8.02''')
s = rep(s, '''        const bool lib_item = item.url.rfind("lib:", 0) == 0; // v8.02''',
        '''        const bool lib_item = item.url.rfind("lib:", 0) == 0 || item.url.rfind("set:", 0) == 0; // v8.02/v8.06''')
s = rep(s, '''            const char *act = !lib_item ? T("Download", "Scarica")
                              : item.url.rfind("lib:game:", 0) == 0 ? T("Play", "Gioca")''',
        '''            const char *act = item.url.rfind("set:", 0) == 0 ? T("Info", "Info")
                              : !lib_item ? T("Download", "Scarica")
                              : item.url.rfind("lib:game:", 0) == 0 ? T("Play", "Gioca")''')
save('src/concepts/psplay.cpp', s)
print('patch_v806_e_shop_tabs: ok')
