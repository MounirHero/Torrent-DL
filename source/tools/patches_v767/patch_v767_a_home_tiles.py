# v7.67 (a): home - nomi dei giochi, ordinamento, tile
#  - game_title(): il param.json della PS5 non ha la chiave "title" ma
#    localizedParameters -> <lingua> -> "titleName": la vecchia ricerca falliva sempre e i
#    tile mostravano il Title ID. Ora: lingua predefinita, poi qualunque titleName, poi il
#    vecchio "title"; per i giochi PS4 il param.sfo (binario, chiave TITLE). Percorsi:
#    /user/app/<id>/sce_sys e /user/appmeta/<id>.
#  - ordine dei giochi: l'ultimo aperto per primo (dopo i tile fissi), poi PPSA, poi CUSA
#  - via il tile "Web Browser" (resta Ladybird); "Recenti" primo nella riga Media & tools;
#    Streaming senza Stremio nella descrizione
#  - nomi e descrizioni dei tile tradotti al momento del disegno (la logica usa i nomi
#    interni italiani, che restano invariati)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# ---- 1. nome del gioco
a = s.index('    static std::string game_title(const std::string &tid)\n')
b = s.index('    void scan_games()\n', a)
s = s[:a] + r'''    static std::string read_head(const std::string &path, std::size_t cap)
    {
        std::string out;
        if (FILE *f = std::fopen(path.c_str(), "rb"))
        {
            out.resize(cap);
            out.resize(std::fread(&out[0], 1, cap, f));
            std::fclose(f);
        }
        return out;
    }
    // valore stringa JSON che segue la posizione 'from' (dopo i due punti), con gli escape
    static std::string json_str_after(const std::string &js, std::size_t from)
    {
        const std::size_t c = js.find(':', from);
        if (c == std::string::npos)
            return "";
        const std::size_t q = js.find('"', c);
        if (q == std::string::npos || q - c > 8)
            return "";
        std::string out;
        for (std::size_t i = q + 1; i < js.size() && out.size() < 120; ++i)
        {
            const char ch = js[i];
            if (ch == '\\' && i + 1 < js.size())
            {
                const char e = js[++i];
                if (e == 'u' && i + 4 < js.size())
                {
                    // \uXXXX -> UTF-8 (i titoli usano spesso apostrofi tipografici, \u2019)
                    const unsigned cp = static_cast<unsigned>(std::strtoul(js.substr(i + 1, 4).c_str(), nullptr, 16));
                    i += 4;
                    if (cp < 0x80)
                        out += static_cast<char>(cp);
                    else if (cp < 0x800)
                    {
                        out += static_cast<char>(0xC0 | (cp >> 6));
                        out += static_cast<char>(0x80 | (cp & 0x3F));
                    }
                    else
                    {
                        out += static_cast<char>(0xE0 | (cp >> 12));
                        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (cp & 0x3F));
                    }
                }
                else
                    out += e == 'n' || e == 't' || e == 'r' ? ' ' : e;
                continue;
            }
            if (ch == '"')
                break;
            out += ch;
        }
        return out;
    }
    // chiave JSON "k" usata come chiave (seguita da ':'), non come valore
    static std::size_t json_key(const std::string &js, const std::string &k, std::size_t from = 0)
    {
        const std::string pat = "\"" + k + "\"";
        for (std::size_t p = js.find(pat, from); p != std::string::npos; p = js.find(pat, p + 1))
        {
            std::size_t e = p + pat.size();
            while (e < js.size() && (js[e] == ' ' || js[e] == '\t' || js[e] == '\r' || js[e] == '\n'))
                ++e;
            if (e < js.size() && js[e] == ':')
                return p;
        }
        return std::string::npos;
    }
    static std::string json_title(const std::string &js)
    {
        if (js.empty())
            return "";
        // PS5: localizedParameters -> defaultLanguage -> <lingua> -> titleName
        const std::size_t dl = json_key(js, "defaultLanguage");
        if (dl != std::string::npos)
        {
            const std::string lang = json_str_after(js, dl);
            const std::size_t lp = lang.empty() ? std::string::npos : json_key(js, lang);
            if (lp != std::string::npos)
            {
                const std::size_t tn = json_key(js, "titleName", lp);
                if (tn != std::string::npos)
                    if (std::string t = json_str_after(js, tn); !t.empty())
                        return t;
            }
        }
        for (const char *k : {"titleName", "title"})
            if (const std::size_t p = json_key(js, k); p != std::string::npos)
                if (std::string t = json_str_after(js, p); !t.empty())
                    return t;
        return "";
    }
    // PS4: param.sfo binario, chiave TITLE
    static std::string sfo_title(const std::string &d)
    {
        if (d.size() < 20 || std::memcmp(d.data(), "\0PSF", 4) != 0)
            return "";
        auto u32 = [&](std::size_t o) -> std::uint32_t {
            std::uint32_t v = 0;
            if (o + 4 <= d.size())
                std::memcpy(&v, d.data() + o, 4);
            return v;
        };
        auto u16 = [&](std::size_t o) -> std::uint16_t {
            std::uint16_t v = 0;
            if (o + 2 <= d.size())
                std::memcpy(&v, d.data() + o, 2);
            return v;
        };
        const std::uint32_t kt = u32(8), dt = u32(12), n = u32(16);
        for (std::uint32_t i = 0; i < n && i < 256; ++i)
        {
            const std::size_t e = 20 + static_cast<std::size_t>(i) * 16;
            if (e + 16 > d.size())
                break;
            const std::size_t ko = kt + u16(e);
            if (ko >= d.size() || std::strncmp(d.data() + ko, "TITLE", 6) != 0)
                continue;
            const std::size_t len = u32(e + 4), off = dt + u32(e + 12);
            if (off >= d.size())
                return "";
            const std::size_t m = std::min(len, d.size() - off);
            return std::string(d.data() + off, ::strnlen(d.data() + off, m));
        }
        return "";
    }
    static std::string game_title(const std::string &tid)
    {
        std::string t;
        for (const std::string &p : {"/user/app/" + tid + "/sce_sys/param.json",
                                     "/user/appmeta/" + tid + "/param.json"})
            if (t.empty())
                t = json_title(read_head(p, 256 * 1024));
        for (const std::string &p : {"/user/appmeta/" + tid + "/param.sfo",
                                     "/user/app/" + tid + "/sce_sys/param.sfo"})
            if (t.empty())
                t = sfo_title(read_head(p, 64 * 1024));
        std::string clean;
        for (const char ch : t)
            if (static_cast<unsigned char>(ch) >= 0x20)
                clean += ch;
        if (clean.size() > 90)
            clean.resize(90);
        return clean.empty() ? tid : clean;
    }

    // v7.67: ordine dei giochi - ultimo aperto per primo, poi PPSA, poi CUSA
    std::vector<std::string> games_mru_;
    bool games_mru_loaded_ = false;
    void games_mru_load()
    {
        if (games_mru_loaded_)
            return;
        games_mru_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/games_mru.txt"), "rb"))
        {
            char line[64];
            while (std::fgets(line, sizeof(line), f) && games_mru_.size() < 64)
            {
                line[std::strcspn(line, "\r\n")] = 0;
                if (line[0])
                    games_mru_.push_back(line);
            }
            std::fclose(f);
        }
    }
    void games_touch(const std::string &tid)
    {
        games_mru_load();
        games_mru_.erase(std::remove(games_mru_.begin(), games_mru_.end(), tid), games_mru_.end());
        games_mru_.insert(games_mru_.begin(), tid);
        if (games_mru_.size() > 64)
            games_mru_.resize(64);
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/games_mru.txt"), "wb"))
        {
            for (const std::string &g : games_mru_)
                std::fprintf(f, "%s\n", g.c_str());
            std::fclose(f);
        }
    }
    void sort_games()
    {
        games_mru_load();
        auto mru = [&](const std::string &tid) {
            const auto it = std::find(games_mru_.begin(), games_mru_.end(), tid);
            return it == games_mru_.end() ? 1000 : static_cast<int>(it - games_mru_.begin());
        };
        auto kind = [](const std::string &tid) {
            return tid.rfind("PPSA", 0) == 0 ? 0 : tid.rfind("CUSA", 0) == 0 ? 1 : 2;
        };
        std::stable_sort(games_.begin(), games_.end(), [&](const auto &x, const auto &y) {
            const int mx = mru(x.second), my = mru(y.second);
            if (mx != my)
                return mx < my;
            const int kx = kind(x.second), ky = kind(y.second);
            if (kx != ky)
                return kx < ky;
            return x.first < y.first;
        });
    }

''' + s[b:]
s = rep(s, '''        std::sort(games_.begin(), games_.end());
        games_sel_ = 0;''', '''        sort_games(); // v7.67: ultimo aperto, poi PPSA, poi CUSA
        games_sel_ = 0;''')

# apertura di un gioco: in testa alla riga, con il selettore su di lui
s = rep(s, '''            if (ft.page == Page::games && !ft.data.empty())
            {
                // gioco installato: hero page con trofei, salvataggi e cheats
                load_game_detail(ft.data);
                page_ = Page::gamedetail;''', '''            if (ft.page == Page::games && !ft.data.empty())
            {
                // gioco installato: hero page con trofei, salvataggi e cheats
                const std::string tid = ft.data; // ft non e' piu' valido dopo la ricostruzione
                load_game_detail(tid);
                if (tid.rfind("PPSA", 0) == 0 || tid.rfind("CUSA", 0) == 0)
                {
                    games_touch(tid); // v7.67: l'ultimo aperto va in testa
                    sort_games();
                    rebuild_home_tiles();
                    Tab &tg = tabs_[0];
                    for (int i = 0; i < static_cast<int>(tg.tiles.size()); ++i)
                        if (tg.tiles[static_cast<std::size_t>(i)].data == tid)
                            tg.column = i;
                }
                page_ = Page::gamedetail;''')

# ---- 2. tile
s = rep(s, '''        tm.tiles.push_back({"Streaming", "Stremio, Nuvio, Kodi, Emby, Xtream, Jellyfin",''',
        '''        // v7.67: Recenti per primo
        tm.tiles.push_back({"Recenti", "Riprendi da dove eri rimasto", Color::rgb(0x5dade2),
                            Page::recenti, FilesMode::all,
                            {{"Cronologia persistente", d}}, "Media", ""});
        tm.tiles.push_back({"Streaming", "Nuvio, Kodi, Emby, Xtream, Jellyfin",''')
s = rep(s, '''        tm.tiles.push_back({"Recenti", "Riprendi da dove eri rimasto", Color::rgb(0x5dade2),
                            Page::recenti, FilesMode::all,
                            {{"Cronologia persistente", d}}, "Media", ""});
        tm.tiles.push_back({"Torrent",''', '''        tm.tiles.push_back({"Torrent",''')
s = rep(s, '''        tm.tiles.push_back({"Web Browser", "Cronologia web e apertura via QR",
                            Color::rgb(0xaf7ac5), Page::browser, FilesMode::all,
                            {{"Cronologia reale", d}, {"Invio URL dal Web Panel", d}}, "Strumenti", ""});
''', '')

# ---- 3. traduzione al disegno
s = rep(s, '''    const char *T(const char *en, const char *it) const
    {''', '''    // v7.67: nomi e descrizioni dei tile nella lingua scelta. La logica confronta i nomi
    // interni (italiani): qui si cambia solo cio' che si disegna.
    std::string tile_label(const Tile &t) const
    {
        static const struct { const char *it, *en; } k[] = {
            {"Emulatori", "Emulators"}, {"Galleria", "Gallery"}, {"Musica", "Music"},
            {"Recenti", "Recent"}, {"Impostazioni", "Settings"}, {"Foto", "Photos"},
            {"Trofei", "Trophies"}, {"Salvataggi", "Saves"}, {"Invia Payload", "Send Payload"}};
        for (const auto &e : k)
            if (t.name == e.it)
                return T(e.en, e.it);
        return t.name;
    }
    std::string tile_tagline(const Tile &t) const
    {
        static const struct { const char *it, *en; } k[] = {
            {"Catalogo homebrew a sezioni PS5/PS4/PS3/PS2/PS1", "Homebrew catalog: PS5, PS4, PS3, PS2, PS1"},
            {"Installa .pkg da USB e /data", "Install .pkg from USB and /data"},
            {"Catalogo payload + invio a elfldr (Triangolo)", "Payload catalog + send to elfldr (Triangle)"},
            {"9 sistemi: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC", "9 systems: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC"},
            {"Riprendi da dove eri rimasto", "Pick up where you left off"},
            {"Nuvio, Kodi, Emby, Xtream, Jellyfin", "Nuvio, Kodi, Emby, Xtream, Jellyfin"},
            {"Liste M3U/M3U8, anteprima e QR", "M3U/M3U8 lists, preview and QR"},
            {"Scoperta SSDP e navigazione server", "SSDP discovery and server browsing"},
            {"Foto per album da console e USB", "Photos by album from console and USB"},
            {"Libreria audio da USB e /data/ps_play", "Audio library from USB and /data/ps_play"},
            {"Tutto il filesystem: copia, ZIP, FTP, PKG", "Whole filesystem: copy, ZIP, FTP, PKG"},
            {"Coda in background con analisi link e QR", "Background queue with link analysis and QR"},
            {"Ricerca e download torrent/magnet", "Torrent and magnet search and download"},
            {"Programmi Windows sulla PS5", "Windows programs on PS5"},
            {"Browser web indipendente (in sviluppo)", "Independent web browser (in development)"},
            {"Audio, video, profili, sviluppatore e info", "Audio, video, profiles, developer and info"}};
        for (const auto &e : k)
            if (t.tagline == e.it)
                return T(e.en, e.it);
        return t.tagline;
    }

    const char *T(const char *en, const char *it) const
    {''')
s = rep(s, '''            ui::text(list, fonts.semibold, focused_tile().name.c_str(), sr.x + sr.w + 28,''',
        '''            ui::text(list, fonts.semibold, tile_label(focused_tile()).c_str(), sr.x + sr.w + 28,''')
s = rep(s, '''        ui::text(list, fonts.display, tile.name.c_str(), 300, 452, 46, kWhite);''',
        '''        ui::text(list, fonts.display, tile_label(tile).c_str(), 300, 452, 46, kWhite);''')
s = rep(s, '''        ui::paragraph(list, fonts.regular, tile.tagline.c_str(), 300, 566, 21, 860, 32,''',
        '''        ui::paragraph(list, fonts.regular, tile_tagline(tile).c_str(), 300, 566, 21, 860, 32,''')
save('src/concepts/psplay.cpp', s)
print('patch_v767_a_home_tiles: ok')
