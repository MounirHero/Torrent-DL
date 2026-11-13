# v7.76 (a): home - selettore fisso, tile, hero
#  - selettore FISSO: il tile scelto sta sempre nello stesso punto (il vicino di sinistra
#    intero, quello prima a meta'); sono i tile a scorrere. Prima il selettore si muoveva
#    finche' non raggiungeva un margine.
#  - tile un po' piu' piccoli (125 -> 116, selezionato 178 -> 164)
#  - nome del tile sotto la riga dei tile (prima copriva il fondo del tile a destra)
#  - hero appoggiata sulla dock in basso (stesso contenuto, traslato in blocco)
#  - hero: icona vera del tile al posto della lettera gigante
#  - giochi: artwork ufficiale a tutto schermo dietro la home (/user/appmeta/<id>/pic0.png o
#    pic1.png, poi sce_sys, poi la tabella pubblica ps5_art.json), caricata in background
#    dalla cache HD; nella hero l'ultimo backup dei salvataggi su usb0 (/mnt/usb0/saves)
#    letto una volta per gioco
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''constexpr float kTile = 125.0f;    // TILE_NORMAL''', '''constexpr float kTile = 116.0f;    // TILE_NORMAL (v7.76: 125 -> 116)''')
s = rep(s, '''constexpr float kTileSel = 178.0f; // TILE_SELECTED''', '''constexpr float kTileSel = 164.0f; // TILE_SELECTED (v7.76: 178 -> 164)
// v7.76: punto fisso del tile selezionato: il vicino di sinistra intero, quello prima a meta'
constexpr float kSelAnchorX = kTile * 0.5f + kTileGap + kTile + kTileGap;''')
s = rep(s, '''        // v5.9: selettore fisso al centro — le tile si spostano sotto di esso
        const float view_w = gfx::kVirtualWidth - kMargin;
        tab.scroll.reveal(start, start + kTileSel, view_w,
                          (view_w - kTileSel) * 0.5f - kMargin);''', '''        // v7.76: selettore davvero fisso: il tile scelto sta sempre in kSelAnchorX
        tab.scroll.position.target = start - kSelAnchorX;''')
s = rep(s, '''            ui::text(list, fonts.semibold, tile_label(focused_tile()).c_str(), sr.x + sr.w + 28,
                     kTileY + kTileSel - 42, 28, kWhite);''', '''            // v7.76: sotto la riga dei tile (prima copriva il fondo del tile a destra)
            ui::text(list, fonts.semibold, tile_label(focused_tile()).c_str(), sr.x + sr.w + 24,
                     kTileY + kTile + 40, 28, kWhite);''')
# sfondo del gioco dietro la home
s = rep(s, '''        draw_tabs(list);
        draw_tiles(list);
        draw_hero(list);''', '''        draw_home_backdrop(list); // v7.76: artwork del gioco evidenziato
        draw_tabs(list);
        draw_tiles(list);
        draw_hero(list);''')
# hero: traslata sulla dock, icona vera, artwork e backup
s = rep(s, '''        const float swap = 1.0f - hero_pulse_.value * 0.35f;
        list.push_opacity(in * swap);
''', '''        const float swap = 1.0f - hero_pulse_.value * 0.35f;
        list.push_opacity(in * swap);
        list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, kHeroDrop); // v7.76: appoggiata sulla dock
''')
s = rep(s, '''        char initial[2] = {tile.name.empty() ? '?' : tile.name[0], 0};
        ui::text(list, fonts.display, initial, 110, 590, 160, acc.with_alpha(0.9f));
        ui::text(list, fonts.display, tile_label(tile).c_str(), 300, 452, 46, kWhite);''', '''        // v7.76: icona vera al posto della lettera gigante
        {
            const Rect ic{70, 440, 190, 190};
            std::uint32_t t = 0;
            if (!tile.data.empty())
                t = game_icon(tile.data);
            if (t)
            {
                list.shadow({ic.x, ic.y + 10, ic.w, ic.h}, 20, 24, Color::rgb(0x000000, 0.45f));
                list.image(t, ic, gfx::kFullUv, kWhite, 22.0f);
            }
            else if (!draw_tile_icon(list, tile.name, ic.cx(), ic.cy(), 150.0f))
            {
                char initial[2] = {tile.name.empty() ? '?' : tile.name[0], 0};
                ui::text(list, fonts.display, initial, 110, 590, 160, acc.with_alpha(0.9f));
            }
        }
        ui::text(list, fonts.display, tile_label(tile).c_str(), 300, 452, 46, kWhite);
        if (!tile.data.empty() && (tile.data.rfind("PPSA", 0) == 0 || tile.data.rfind("CUSA", 0) == 0))
        {
            // v7.76: Title ID e ultimo backup dei salvataggi su usb0
            const std::string bk = hero_backup(tile.data);
            std::string line = tile.data + "   \\xC2\\xB7   " +
                               (bk.empty() ? std::string(T("No save backup on usb0", "Nessun backup dei salvataggi su usb0"))
                                           : std::string(T("Last save backup on usb0: ", "Ultimo backup salvataggi su usb0: ")) + bk);
            ui::text(list, fonts.regular, line.c_str(), 300, 692, 19, kWhite.with_alpha(0.6f));
        }''')
s = rep(s, '''        // v7.32: in basso a destra solo logo, autore e link ko-fi (niente QR ne' altre scritte)
        draw_logo(list, 1788.0f, 934.0f, 44);''', '''        list.pop_transform(); // v7.76: fine della hero traslata
        // v7.32: in basso a destra solo logo, autore e link ko-fi (niente QR ne' altre scritte)
        draw_logo(list, 1788.0f, 934.0f, 44);''')
# funzioni di supporto
s = rep(s, '''    void draw_hero(gfx::DrawList &list) const
    {''', '''    // ---- v7.76: hero della home ----
    static constexpr float kHeroDrop = 170.0f; // pannello 380..810 -> 550..980, sopra la dock
    mutable std::map<std::string, std::string> hero_art_, hero_bk_;
    // artwork del titolo: file locale ufficiale, altrimenti la tabella pubblica (una volta per titolo)
    const std::string &hero_art(const std::string &tid) const
    {
        auto it = hero_art_.find(tid);
        if (it != hero_art_.end())
            return it->second;
        std::string url;
        struct stat st {};
        for (const std::string &p : {"/user/appmeta/" + tid + "/pic0.png", "/user/appmeta/" + tid + "/pic1.png",
                                     "/user/app/" + tid + "/sce_sys/pic0.png", "/user/app/" + tid + "/sce_sys/pic1.png"})
            if (url.empty() && ::stat(p.c_str(), &st) == 0 && st.st_size > 0)
                url = p;
        if (url.empty())
            if (const GameArt *a = game_art(tid))
                url = a->hero;
        return hero_art_[tid] = url;
    }
    // data dell'ultimo backup dei salvataggi su usb0 (una volta per titolo)
    const std::string &hero_backup(const std::string &tid) const
    {
        auto it = hero_bk_.find(tid);
        if (it != hero_bk_.end())
            return it->second;
        time_t best = 0;
        if (DIR *d = ::opendir("/mnt/usb0/saves"))
        {
            while (dirent *de = ::readdir(d))
            {
                if (de->d_name[0] == '.' || !std::strstr(de->d_name, tid.c_str()))
                    continue;
                struct stat st {};
                const std::string p = std::string("/mnt/usb0/saves/") + de->d_name;
                if (::stat(p.c_str(), &st) == 0 && st.st_mtime > best)
                    best = st.st_mtime;
            }
            ::closedir(d);
        }
        std::string out;
        if (best > 0)
        {
            char b[32];
            struct tm tmv {};
            ::localtime_r(&best, &tmv);
            std::strftime(b, sizeof(b), "%d/%m/%Y %H:%M", &tmv);
            out = b;
        }
        return hero_bk_[tid] = out;
    }
    void draw_home_backdrop(gfx::DrawList &list) const
    {
        const Tile &tile = focused_tile();
        if (tile.data.empty() || (tile.data.rfind("PPSA", 0) != 0 && tile.data.rfind("CUSA", 0) != 0))
            return;
        draw_backdrop(list, hero_art(tile.data), 0.9f);
    }

    void draw_hero(gfx::DrawList &list) const
    {''')
if '#include <map>' not in s:
    s = rep(s, '#include <set>\n', '#include <map>\n#include <set>\n')
save('src/concepts/psplay.cpp', s)
print('patch_v776_a_home: ok')
