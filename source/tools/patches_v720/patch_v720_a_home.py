# v7.20: home come richiesto
#  - due sezioni: "Games" e "Media & tools" (le tile di Tools confluiscono in Media)
#  - Games: Shop, PKG Install, Payload, Emulatori, poi i giochi installati (PPSA/CUSA)
#  - Media & tools: Streaming, IPTV, DLNA, Galleria, Musica, File Manager, Download, Recenti,
#    Torrent, Web Browser, app installate non PPSA/CUSA, Impostazioni
#  - le app installate dal PKG installer compaiono subito: a fine installazione si rilegge
#    /user/app e si ricostruiscono le tile
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
def cut(start, end, new):
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:60], s.count(start), end[:60], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)

cut('''        Tab &tg = tabs_[0];
        tg.title = "Games";''', '''        for (Tab &tab : tabs_)
        {
            if (tab.column >= static_cast<int>(tab.tiles.size()))''', r'''        tabs_.resize(2); // v7.20: Games + Media & tools
        if (tab_ >= static_cast<int>(tabs_.size()))
            tab_ = 0;
        Tab &tg = tabs_[0];
        tg.title = "Games";
        tg.tiles.clear();
        tg.tiles.push_back({"Shop", "Catalogo homebrew a sezioni PS5/PS4/PS3/PS2/PS1",
                            Color::rgb(0xf39c12), Page::shop, FilesMode::all,
                            {{"Sezioni e mirror", d}, {"Download in background", d}}, "Store", ""});
        tg.tiles.push_back({"PKG Install", "Installa .pkg da USB e /data",
                            Color::rgb(0xa04000), Page::pkg, FilesMode::all,
                            {{"Scansione PKG", d}, {"ShellCore", g}}, "Store", ""});
        tg.tiles.push_back({"Payload", "Catalogo payload + invio a elfldr (Triangolo)",
                            Color::rgb(0xc0392b), Page::payloads, FilesMode::all,
                            {{"Catalogo", d}, {"Invio a elfldr :9021", d}}, "Store", ""});
        tg.tiles.push_back({"Emulatori", "9 sistemi: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC",
                            Color::rgb(0xb03a2e), Page::emulators, FilesMode::all,
                            {{"Scansione ROM USB e /data", d}, {"Core nativi", g}}, "Store", ""});
        std::vector<Tile> sys_apps;
        for (const auto &game : games_)
        {
            const bool is_game = game.second.rfind("PPSA", 0) == 0 ||
                                 game.second.rfind("CUSA", 0) == 0;
            Tile t;
            t.name = game.first.empty() ? game.second : game.first;
            t.tagline = game.second;
            t.page = Page::games;
            t.mode = FilesMode::all;
            t.data = game.second;
            if (is_game)
            {
                t.accent = game.second.rfind("PPSA", 0) == 0 ? Color::rgb(0x0070d1)
                                                             : Color::rgb(0x2e86c1);
                t.group = "Giochi installati";
                t.features = {{"Installato in /user/app", d},
                              {"Aggiornamenti da catalogo nexgen", g}};
                tg.tiles.push_back(t);
            }
            else
            {
                t.accent = Color::rgb(0x5d6d7e);
                t.group = "App installate";
                t.features = {{"App/homebrew installata", d}};
                sys_apps.push_back(t);
            }
        }

        // ---- MEDIA & TOOLS
        Tab &tm = tabs_[1];
        tm.title = "Media & tools";
        tm.tiles.clear();
        tm.tiles.push_back({"Streaming", "Stremio, Nuvio, Kodi, Emby, Xtream, Jellyfin",
                            Color::rgb(0xe74c3c), Page::services, FilesMode::all,
                            {{"Hub servizi", d}, {"Cataloghi remoti", g}}, "Media", ""});
        tm.tiles.push_back({"IPTV", "Liste M3U/M3U8, anteprima e QR", Color::rgb(0x5499c7),
                            Page::iptv, FilesMode::all,
                            {{"Liste da USB e rete", d}, {"Player HLS", pl}}, "Media", ""});
        tm.tiles.push_back({"DLNA", "Scoperta SSDP e navigazione server", Color::rgb(0x48c9b0),
                            Page::dlna, FilesMode::all,
                            {{"Scoperta reale", d}, {"Browse contenuti", g}}, "Media", ""});
        tm.tiles.push_back({"Galleria", "Foto per album da console e USB", Color::rgb(0x1abc9c),
                            Page::gallery, FilesMode::photo,
                            {{"Scansione album", d}}, "Media", ""});
        tm.tiles.push_back({"Musica", "Libreria audio da USB e /data/ps_play",
                            Color::rgb(0x9b59b6), Page::music, FilesMode::audio,
                            {{"Scansione brani", d}, {"Player", g}}, "Media", ""});
        tm.tiles.push_back({"File Manager", "Tutto il filesystem: copia, ZIP, FTP, PKG",
                            Color::rgb(0x16a085), Page::files, FilesMode::all,
                            {{"Copia/elimina/ZIP", d}, {"Server FTP :2121", d}}, "Media", ""});
        tm.tiles.push_back({"Download", "Coda in background con analisi link e QR",
                            Color::rgb(0xd4ac0d), Page::downloads, FilesMode::all,
                            {{"Progress reali", d}, {"HTTPS mbedtls", d}}, "Media", ""});
        tm.tiles.push_back({"Recenti", "Riprendi da dove eri rimasto", Color::rgb(0x5dade2),
                            Page::recenti, FilesMode::all,
                            {{"Cronologia persistente", d}}, "Media", ""});
        tm.tiles.push_back({"Torrent", "Ricerca e download torrent/magnet",
                            Color::rgb(0x7b7d7d), Page::torrent, FilesMode::all,
                            {{"Interfaccia e coda", d}, {"Motore libtransmission", d}}, "Strumenti", ""});
        tm.tiles.push_back({"Web Browser", "Cronologia web e apertura via QR",
                            Color::rgb(0xaf7ac5), Page::browser, FilesMode::all,
                            {{"Cronologia reale", d}, {"Invio URL dal Web Panel", d}}, "Strumenti", ""});
        for (const Tile &t : sys_apps)
            tm.tiles.push_back(t);
        // v5.6: Bluetooth/Profili/Sviluppatore/Info vivono dentro Impostazioni
        tm.tiles.push_back({"Impostazioni", "Audio, video, profili, sviluppatore e info",
                            Color::rgb(0x4b8fe8), Page::settings, FilesMode::all,
                            {{"Tutte le opzioni", d}}, "Sistema", ""});
''')

# app installate dal PKG installer: rilettura a fine installazione
rep('''        bgm_tick();        // v7.14: musica in sottofondo''', '''        bgm_tick();        // v7.14: musica in sottofondo
        // v7.20: a fine installazione PKG la nuova app compare subito nelle tile
        {
            const bool installing = psplay::g_pkg_installing != 0;
            if (pkg_was_installing_ && !installing)
            {
                scan_games();
                PPL_I("pkg", "installazione terminata: tile delle app aggiornate");
            }
            pkg_was_installing_ = installing;
        }''')
rep('''    float webui_pub_ = 1.5f; // v7.15: istantanee per il WebUI''', '''    float webui_pub_ = 1.5f; // v7.15: istantanee per il WebUI
    bool pkg_was_installing_ = false; // v7.20''')
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v720_a_home: ok')
