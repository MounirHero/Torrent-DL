# v7.10: barra comandi unificata + shop a griglia + streaming reale + cache
#
#  1. Barra comandi: una sola riga di icone pulsante + funzione per tutte le pagine, con
#     ui::draw_hints del kit (prima: testo libero in punti diversi, doppioni nel file
#     manager e nell'IPTV, pagine senza indicazioni). A destra lo stato della pagina.
#  2. Shop: GridView del kit, 6 colonne x 2 righe visibili, scorre in verticale sotto
#     una fascia header sfumata. Un catalogo alla volta, predefinito PS5 exFAT; L1/R1
#     cambiano catalogo (PS5 -> PS4 -> PS3 -> PS2 -> PS1 -> Utilita'). Caricamento in
#     background con generazione (un risultato vecchio non sovrascrive mai il catalogo
#     scelto dopo); cataloghi gia' aperti restano in memoria (ritorno istantaneo) e il
#     fuoco e' ricordato per catalogo; cataloghi remoti salvati su disco (12 h, copia
#     offline se la rete manca). Copertine dalla nuova psplay::CoverCache.
#     Prima: catalogo scaricato SUL MAIN THREAD con 12 copertine sincrone, sinistra/destra
#     cambiavano sezione invece di muovere la griglia, risultati di una sezione mostrati
#     sotto un'altra se si cambiava durante il caricamento.
#  3. Streaming: la pagina era finta (15 nomi scritti nel codice, iniziali come copertine).
#     Ora cataloghi Cinemeta veri (film/serie popolari e in evidenza) nella stessa griglia,
#     L1/R1 per cambiare, pagine successive caricate scorrendo, scheda con trama,
#     anno, voto e generi; JSON salvati su disco 6 h. La riproduzione richiede gli addon
#     di stream (non ancora portati): la scheda lo dice.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()

def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:80], s.count(old))
    s = s.replace(old, new)

def cut(start, end, new):
    """sostituisce da `start` (incluso) a `end` (escluso), entrambi unici"""
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:60], s.count(start), end[:60], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]

# ------------------------------------------------------------------ include
rep('''#include "ppcore/ppcore_glue.hpp" // v7.9: moduli C dell'ELF (IPTV, EPG, Xtream)''',
    '''#include "ppcore/ppcore_glue.hpp" // v7.9: moduli C dell'ELF (IPTV, EPG, Xtream)
#include "ppcore/cJSON.h"            // v7.10: cataloghi Cinemeta
#include "psplay/cover_cache.hpp"    // v7.10: copertine asincrone con cache
#include "ui/components/grid.hpp"''')

# ------------------------------------------------------------------ frame: cache copertine
rep('''        fm_dt_ = dt;''', '''        fm_dt_ = dt;
        psplay::CoverCache::get().set_root(psplay::data_root()); // v7.10
        psplay::CoverCache::get().pump(3);''')

rep('''    void update_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (kbd_open_)''', '''    void update_page(const InputFrame &input, app::Feedback &feedback)
    {
        page_ate_back_ = false; // v7.10: una pagina puo' consumare Cerchio (scheda, filtro)
        if (kbd_open_)''')
rep('''        if (input.is_pressed(Action::back) && !(page_ == Page::files && fm_swallow_back_))''',
    '''        if (input.is_pressed(Action::back) && !(page_ == Page::files && fm_swallow_back_) &&
            !page_ate_back_)''')

# ------------------------------------------------------------------ hero home + raccolta risultati
rep('''        if (page_ == Page::home && focused_tile().page == Page::shop && shop_loaded_ &&
            shop_items_.empty() && !catalogs_.empty() && shop_busy_.exchange(1) == 0)
        {
            auto *u = new std::string(catalogs_[0].url);
            if (!psplay::spawn_worker("shop_worker", &PsPlay::shop_worker, u))
            {
                delete u;
                shop_busy_.store(0);
            }
        }''', '''        // v7.10: anteprima nella home = catalogo predefinito, stesso caricamento dello shop
        if (page_ == Page::home && focused_tile().page == Page::shop && shop_loaded_ &&
            shop_items_.empty() && shop_loading_.empty() && !shop_order_.empty())
            shop_select(shop_pos_);''')
rep('''        if (dlna_ready_.load())
        {
            dlna_ready_.store(false);''', '''        shop_poll();   // v7.10
        stream_poll(); // v7.10
        if (dlna_ready_.load())
        {
            dlna_ready_.store(false);''')

# ------------------------------------------------------------------ ingresso pagine
cut('''        else if (page == Page::shop)
        {
            if (!shop_loaded_)
                load_shop_catalogs();
            // v6.2: fetch automatico''', '''        else if (page == Page::recenti)
        {
            load_history();''', '''        else if (page == Page::shop)
        {
            if (!shop_loaded_)
                load_shop_catalogs();
            if (shop_items_.empty() && shop_loading_.empty())
                shop_select(shop_pos_); // v7.10: un catalogo alla volta, in background
            shop_grid_.enter();
        }
        else if (page == Page::streaming)
        {
            stream_detail_ = false;
            if (stream_items_.empty() && !stream_busy_)
                stream_select(stream_pos_); // v7.10: Cinemeta
            stream_grid_.enter();
        }
''')

# ------------------------------------------------------------------ input shop / streaming
cut('''        case Page::shop:
            if (!shop_autoload_''', '''        case Page::shopitem:
            {
                const StoreItem &item =''', '''        case Page::shop:
            update_shop(input, feedback); // v7.10
            break;
        case Page::streaming:
            update_streaming(input, feedback); // v7.10
            break;
''')

# ------------------------------------------------------------------ disegno
rep('''            case Page::shop:
                draw_grid(list, true);''', '''            case Page::shop:
                draw_shop(list); // v7.10''')
rep('''            case Page::streaming:
                draw_grid(list, false);''', '''            case Page::streaming:
                draw_streaming(list); // v7.10''')
rep('''        draw_hints(frame.overlay);''', '''        draw_shop_overlay(frame);   // v7.10
        draw_stream_overlay(frame); // v7.10
        draw_hints(frame.overlay);''')

# ------------------------------------------------------------------ niente suggerimenti doppi
cut('''        const bool manager = files_mode_ == FilesMode::all && !files_cwd_.empty();
        float hx = kMargin;''', '''    // menu, conferma e tastiera sopra tutto, con il vetro sfocato del kit''', '''        // v7.10: comandi e messaggi sono nella barra comandi unificata (draw_hints)
    }

''')
rep('''            ui::text(list, fonts.regular,
                     iptv_preview_ ? "Options: tutto schermo \\xC2\\xB7 O: stop anteprima"
                                   : "X: anteprima live (HLS/video o audio)",
                     pane.x + 36, pane.y + pane.h - 40, 20, kWhite.with_alpha(0.45f));
''', '')

# ------------------------------------------------------------------ ricerca da tastiera
rep('''            web_navigate(feedback, q);
            return;
        }
        int kept = 0;''', '''            web_navigate(feedback, q);
            return;
        }
        if (kbd_target_ == 4) // v7.10: streaming
        {
            std::vector<StreamItem> f;
            for (const StreamItem &it : stream_items_)
                if (kbd_lower(it.name).find(needle) != std::string::npos)
                    f.push_back(it);
            stream_note_ = "Ricerca \\"" + q + "\\": " + std::to_string(f.size()) + " risultati";
            if (!f.empty())
            {
                stream_items_ = std::move(f);
                stream_filtered_ = true;
                stream_grid_gen_ = -1;
            }
            feedback.play(stream_filtered_ ? audio::Cue::open : audio::Cue::error, 0.85f);
            return;
        }
        int kept = 0;''')
rep('''                shop_items_ = f;
                store_sel_ = 0;''', '''                shop_items_ = f;
                store_sel_ = 0;
                shop_filtered_ = true; // v7.10: Cerchio torna al catalogo intero
                shop_grid_gen_ = -1;''')

# ------------------------------------------------------------------ ordine cataloghi
rep('''        shop_section_ = 0;
        shop_cat_ = 0;
        psplay::plog("shop", "cataloghi: " + std::to_string(catalogs_.size()));''',
'''        shop_section_ = 0;
        shop_cat_ = 0;
        shop_build_order();
        psplay::plog("shop", "cataloghi: " + std::to_string(catalogs_.size()));''')

# ------------------------------------------------------------------ barra comandi
cut('''    void draw_hints(gfx::DrawList &list) const
''', '''    void list_scroll_for(int sel, float row_h, float view) const
''', r'''    // v7.10: barra comandi unificata. Una sola riga di [icona pulsante] funzione per
    // tutte le pagine (ui::draw_hints del kit), su una piastra scura; a destra lo stato.
    void page_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        auto add = [&](B b, const char *label, B second = B::none) {
            h.push_back(ui::Hint{b, label, second});
        };
        switch (page_)
        {
        case Page::home:
            add(B::cross, "Apri");
            add(B::square, "Notifiche");
            add(B::triangle, "Tab e riquadri");
            return;
        case Page::files:
            if (fm_menu_.is_open() || fm_dialog_.is_open() || fm_prompt_.is_open())
            {
                add(B::dpad, "Scegli");
                add(B::cross, "Conferma");
                add(B::circle, "Annulla");
                return;
            }
            add(B::dpad, "Sfoglia");
            add(B::cross, "Apri");
            if (files_mode_ == FilesMode::all && !files_cwd_.empty())
            {
                add(B::square, "Copia");
                add(B::triangle, "Elimina");
                add(B::l1, "Marca");
                add(B::options, "Azioni");
            }
            add(B::circle, files_cwd_.empty() ? "Indietro" : "Su");
            status = fm_flash_;
            return;
        case Page::iptv:
            add(B::dpad, "Canali");
            add(B::cross, iptv_preview_ ? "Cambia canale" : "Anteprima");
            if (iptv_preview_)
                add(B::options, "Schermo intero");
            add(B::triangle, "Aggiorna guida");
            add(B::circle, iptv_preview_ ? "Ferma anteprima" : "Indietro");
            status = store_note_;
            return;
        case Page::shop:
            if (shop_qr_)
            {
                add(B::options, "Chiudi");
                add(B::circle, "Chiudi");
                return;
            }
            add(B::dpad, "Sfoglia");
            add(B::l1, "Catalogo", B::r1);
            add(B::cross, "Dettagli");
            add(B::square, "Cerca");
            add(B::options, "Aggiungi catalogo");
            add(B::circle, shop_filtered_ ? "Tutti i titoli" : "Indietro");
            status = store_note_;
            return;
        case Page::shopitem:
            add(B::cross, "Scarica");
            add(B::circle, "Indietro");
            status = store_note_;
            return;
        case Page::streaming:
            if (stream_detail_)
            {
                add(B::circle, "Chiudi scheda");
                return;
            }
            add(B::dpad, "Sfoglia");
            add(B::l1, "Categoria", B::r1);
            add(B::cross, "Scheda");
            add(B::square, "Cerca");
            add(B::circle, stream_filtered_ ? "Tutti i titoli" : "Indietro");
            status = stream_note_;
            if (stream_busy_)
                status_col = Color::rgb(0xf5b041);
            return;
        default:
            break;
        }
        add(B::circle, "Indietro");
        if (page_ == Page::gallery || page_ == Page::music || page_ == Page::stremio)
            add(B::cross, "Apri");
        if (page_ == Page::dlna)
            add(B::cross, "Connetti");
        if (page_ == Page::games)
            add(B::triangle, "Verifica aggiornamenti");
        if (page_ == Page::services)
            add(B::cross, "Apri catalogo");
        if (page_ == Page::catalog)
            add(B::square, "Verifica connessione");
        if (page_ == Page::downloads)
            add(B::triangle, "Pulisci terminati");
        if (page_ == Page::bluetooth)
            add(B::cross, "Scansione");
        if (page_ == Page::pkg || page_ == Page::payloads || page_ == Page::sender)
            add(B::cross, "Conferma");
        if (page_ == Page::settings)
            add(B::dpad, "Scegli e cambia");
    }

    void draw_hints(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        std::vector<ui::Hint> h;
        std::string status;
        Color status_col = Color::rgb(0x58d68d);
        page_hints(h, status, status_col);
        ui::HintLayout lay;
        lay.size = 26.0f;
        lay.text_size = 19.0f;
        lay.cy = 1048.0f;
        lay.item_gap = 30.0f;
        float used = kMargin;
        if (!h.empty())
        {
            const int n = static_cast<int>(h.size());
            const float w = ui::measure_hints(fonts, h.data(), n, lay);
            const Rect plate{kMargin - 18, lay.cy - 22, w + 36, 44};
            list.rounded_rect(plate, 22, Color::rgb(0x080b14, 0.72f));
            list.bordered_rect(plate, 22, Color::rgb(0x000000, 0.0f), 1.0f,
                               kWhite.with_alpha(0.09f));
            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), h.data(), n, kMargin, false, lay);
            used = plate.x + plate.w;
        }
        if (!status.empty())
        {
            const float room = 1872.0f - used - 60.0f;
            if (room < 120.0f)
                return;
            if (fonts.regular.measure(status.c_str(), 19.0f) > room)
            {
                while (status.size() > 4 &&
                       fonts.regular.measure((status + "...").c_str(), 19.0f) > room)
                {
                    status.pop_back();
                    while (!status.empty() &&
                           (static_cast<unsigned char>(status.back()) & 0xC0) == 0x80)
                        status.pop_back(); // mai a meta' di un carattere UTF-8
                }
                status += "...";
            }
            const float sw = fonts.regular.measure(status.c_str(), 19.0f);
            const Rect plate{1872 - sw - 36, lay.cy - 22, sw + 36, 44};
            list.rounded_rect(plate, 22, Color::rgb(0x080b14, 0.72f));
            ui::text(list, fonts.regular, status.c_str(), 1872 - 18, lay.cy + 7, 19, status_col,
                     gfx::Align::right);
        }
    }

    // ================= v7.10: shop a griglia =================

    void shop_build_order()
    {
        static const char *kRank[] = {"PS5", "PS4", "PS3", "PS2", "PS1", "UTILITIES"};
        auto rank = [&](const ShopCatalog &c) {
            std::string sec = c.section;
            for (char &ch : sec)
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            int r = 6;
            for (int i = 0; i < 6; ++i)
                if (sec == kRank[i])
                    r = i;
            const bool exfat = kbd_lower(c.name).find("exfat") != std::string::npos;
            return r * 2 + (exfat ? 0 : 1); // in ogni sezione exFAT viene prima
        };
        shop_order_.clear();
        for (int i = 0; i < static_cast<int>(catalogs_.size()); ++i)
            shop_order_.push_back(i);
        std::stable_sort(shop_order_.begin(), shop_order_.end(), [&](int a, int b) {
            const ShopCatalog &ca = catalogs_[static_cast<std::size_t>(a)];
            const ShopCatalog &cb = catalogs_[static_cast<std::size_t>(b)];
            const int ra = rank(ca), rb = rank(cb);
            return ra != rb ? ra < rb : kbd_lower(ca.name) < kbd_lower(cb.name);
        });
        shop_labels_.clear();
        for (int idx : shop_order_)
        {
            const ShopCatalog &c = catalogs_[static_cast<std::size_t>(idx)];
            std::string label = c.section == "UTILITIES" || c.section == "Utilities"
                                    ? "Utilita'"
                                    : c.section;
            std::string nm = c.name;
            for (char &ch : nm)
                if (ch == '-' || ch == '_')
                    ch = ' ';
            label += " " + nm;
            shop_labels_.push_back(label);
        }
        shop_pos_ = 0; // predefinito: il primo = PS5 exFAT quando c'e'
        shop_mem_.clear();
        shop_focus_mem_.clear();
        shop_cur_url_.clear();
    }

    std::string shop_cache_path(const std::string &url, const char *kind) const
    {
        std::uint32_t h = 2166136261u;
        for (char c : url)
            h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
        const std::string dir = psplay::data_root() + "/cache";
        ::mkdir(dir.c_str(), 0755);
        ::mkdir((dir + "/" + kind).c_str(), 0755);
        char name[32];
        std::snprintf(name, sizeof(name), "/%08x.json", h);
        return dir + "/" + kind + name;
    }

    static bool read_whole(const std::string &path, std::string &out)
    {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f)
            return false;
        char buf[16384];
        std::size_t rn;
        out.clear();
        while ((rn = std::fread(buf, 1, sizeof(buf), f)) > 0)
            out.append(buf, rn);
        std::fclose(f);
        return !out.empty();
    }

    static void write_atomic(const std::string &path, const std::string &body)
    {
        const std::string tmp = path + ".part";
        if (FILE *f = std::fopen(tmp.c_str(), "wb"))
        {
            const bool ok = std::fwrite(body.data(), 1, body.size(), f) == body.size();
            std::fclose(f);
            if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0)
                std::remove(tmp.c_str());
        }
    }

    // scarica (o legge dalla cache su disco) il JSON di un catalogo remoto
    static bool fetch_cached(const std::string &url, const std::string &cache, int ttl_s,
                             std::string &body, std::string &source)
    {
        if (url.rfind("file://", 0) == 0)
        {
            source = "file locale";
            return read_whole(url.substr(7), body);
        }
        struct stat st {};
        const bool have = ::stat(cache.c_str(), &st) == 0 && st.st_size > 0;
        if (have && ::time(nullptr) - st.st_mtime < ttl_s && read_whole(cache, body))
        {
            source = "dalla cache";
            return true;
        }
        if (psplay::http_get(url, body, 24 << 20) == 200 && !body.empty())
        {
            write_atomic(cache, body);
            source = "aggiornato dalla rete";
            return true;
        }
        if (have && read_whole(cache, body))
        {
            source = "offline: copia salvata";
            return true;
        }
        source = "non raggiungibile";
        return false;
    }

    struct ShopReq
    {
        int gen;
        std::string url, cache, name;
    };

    static void *shop_worker2(void *arg)
    {
        ShopReq *r = static_cast<ShopReq *>(arg);
        std::string body, source;
        const bool ok = fetch_cached(r->url, r->cache, 12 * 3600, body, source);
        std::vector<StoreItem> items;
        if (ok)
            shop_parse(body, items);
        PPL_I("shop", "%s: %zu titoli (%s, %zu B)", r->name.c_str(), items.size(), source.c_str(),
              body.size());
        ::pthread_mutex_lock(&shop_mx_);
        if (r->gen == shop_gen_.load())
        {
            shop_res_gen_ = r->gen;
            shop_res_items_.swap(items);
            shop_res_note_ = source;
            shop_res_ok_ = ok;
        }
        ::pthread_mutex_unlock(&shop_mx_);
        delete r;
        return nullptr;
    }

    void shop_select(int pos)
    {
        if (shop_order_.empty())
            return;
        const int n = static_cast<int>(shop_order_.size());
        pos = ((pos % n) + n) % n;
        if (!shop_cur_url_.empty() && !shop_items_.empty() && !shop_filtered_)
            shop_focus_mem_[shop_cur_url_] = shop_grid_.focus();
        shop_pos_ = pos;
        const ShopCatalog &c = catalogs_[static_cast<std::size_t>(shop_order_[static_cast<std::size_t>(pos)])];
        shop_cur_url_ = c.url;
        shop_filtered_ = false;
        const int gen = ++shop_gen_; // ogni risultato precedente diventa vecchio
        const auto m = shop_mem_.find(c.url);
        const auto f = shop_focus_mem_.find(c.url);
        shop_focus_restore_ = f != shop_focus_mem_.end() ? f->second : 0;
        if (m != shop_mem_.end())
        {
            shop_items_ = m->second;
            shop_loading_.clear();
            shop_grid_gen_ = -1;
            store_note_ = shop_labels_[static_cast<std::size_t>(pos)] + ": " +
                          std::to_string(shop_items_.size()) + " titoli";
            return;
        }
        shop_items_.clear();
        shop_grid_gen_ = -1;
        shop_loading_ = c.url;
        store_note_ = "Carico " + shop_labels_[static_cast<std::size_t>(pos)] + "...";
        auto *r = new ShopReq{gen, c.url, shop_cache_path(c.url, "catalogs"),
                              shop_labels_[static_cast<std::size_t>(pos)]};
        if (!psplay::spawn_worker("shop_worker", &PsPlay::shop_worker2, r))
        {
            delete r;
            shop_loading_.clear();
            store_note_ = "Impossibile avviare il caricamento";
        }
    }

    void shop_poll()
    {
        ::pthread_mutex_lock(&shop_mx_);
        if (shop_res_gen_ >= 0)
        {
            if (shop_res_gen_ == shop_gen_.load() && !shop_loading_.empty())
            {
                shop_items_.swap(shop_res_items_);
                shop_mem_[shop_loading_] = shop_items_;
                const std::string &label = shop_labels_[static_cast<std::size_t>(shop_pos_)];
                store_note_ = shop_res_ok_ ? label + ": " + std::to_string(shop_items_.size()) +
                                                 " titoli (" + shop_res_note_ + ")"
                                           : label + ": " + shop_res_note_;
                shop_loading_.clear();
                shop_grid_gen_ = -1;
                for (std::size_t i = 0; i < shop_items_.size() && i < 24; ++i)
                    psplay::CoverCache::get().prefetch(shop_items_[i].poster);
            }
            shop_res_gen_ = -1;
            shop_res_items_.clear();
        }
        ::pthread_mutex_unlock(&shop_mx_);
    }

    void grid_theme(ui::GridView &g) const
    {
        ui::Theme t = ui::default_theme();
        t.primary = page_accent_;
        t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.7f);
        g.style.theme = t;
    }

    // copertina che riempie la cella (ritaglio centrale), segnaposto finche' non c'e'
    void draw_cover_fill(ui::Canvas &canvas, const gfx::Rect &art, float radius,
                         const std::string &url, const std::string &name, float focus) const
    {
        int w = 0, h = 0;
        const std::uint32_t tex = psplay::CoverCache::get().texture(url, &w, &h);
        if (tex && w > 0 && h > 0)
        {
            const float ar = art.w / art.h, ir = static_cast<float>(w) / static_cast<float>(h);
            gfx::Rect uv = gfx::kFullUv;
            if (ir > ar)
            {
                const float u = ar / ir;
                uv = {(1.0f - u) * 0.5f, 0.0f, u, 1.0f};
            }
            else
            {
                const float v = ir / ar;
                uv = {0.0f, (1.0f - v) * 0.5f, 1.0f, v};
            }
            canvas.list.image(tex, art, uv, Color::rgb(0xffffff), radius);
            return;
        }
        canvas.list.gradient_rect(art, radius,
                                  gfx::mix(Color::rgb(0x111829), page_accent_, 0.22f + 0.2f * focus),
                                  Color::rgb(0x0b0f1a));
        char initial[2] = {name.empty() ? '?' : name[0], 0};
        ui::text(canvas.list, canvas.fonts.display, initial, art.cx(), art.cy() + 26, 72,
                 kWhite.with_alpha(0.35f), gfx::Align::center);
    }

    void grid_setup(ui::GridView &g, bool posters)
    {
        g.style.columns = 6;
        g.style.gap_x = 22.0f;
        g.style.gap_y = 26.0f;
        g.style.cell_height = 352.0f;
        g.style.card.art_aspect = 0.0f; // l'arte riempie la cella sopra il titolo
        g.style.card.title_size = 19.0f;
        g.style.card.subtitle_size = posters ? 16.0f : 0.0f;
        g.style.card.text = posters ? ui::CardText::over : ui::CardText::below;
        g.style.card.glow = true;
        g.style.card.focus_scale = 1.05f;
        g.style.edge_fade = 0.9f;
        g.set_bounds({kMargin - 10, 228, 1920 - 2 * kMargin + 20, 800});
    }

    // segnaposto pulsanti mentre il catalogo arriva
    void draw_grid_skeleton(gfx::DrawList &list) const
    {
        const float cw = (1920 - 2 * kMargin - 5 * 22.0f) / 6.0f;
        const float a = 0.05f + 0.04f * (0.5f + 0.5f * std::sin(clock_ * 3.0f));
        for (int i = 0; i < 12; ++i)
        {
            const int col = i % 6, row = i / 6;
            const Rect r{kMargin + col * (cw + 22), 250.0f + static_cast<float>(row) * 378.0f, cw, 300};
            list.rounded_rect(r, 18, kWhite.with_alpha(a));
            list.rounded_rect({r.x, r.y + r.h + 14, cw * 0.7f, 16}, 8, kWhite.with_alpha(a));
        }
    }

    // fascia dell'header: le righe della griglia ci scorrono sotto sfumando
    void draw_header_band(gfx::DrawList &list) const
    {
        list.gradient_rect({0, 0, gfx::kVirtualWidth, 268}, 0, Color::rgb(0x060912, 0.96f),
                           Color::rgb(0x060912, 0.0f));
    }

    // selettore L1/R1: finestra di pillole attorno a quella scelta
    void draw_switcher(gfx::DrawList &list, const std::vector<std::string> &labels, int cur,
                       float cy) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const int n = static_cast<int>(labels.size());
        if (n == 0)
            return;
        const int win = std::min(n, 6);
        int first = std::clamp(cur - win / 2, 0, n - win);
        float total = 0;
        for (int i = first; i < first + win; ++i)
            total += fonts.semibold.measure(labels[static_cast<std::size_t>(i)].c_str(), 19.0f) + 40 + 10;
        const float gw = ui::button_width(ui::Button::l1, 30.0f);
        float x = 1872 - total - gw - 14 - gw - 14;
        ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::l1, x, cy, 30.0f);
        x += gw + 14;
        for (int i = first; i < first + win; ++i)
        {
            const std::string &l = labels[static_cast<std::size_t>(i)];
            const float w = fonts.semibold.measure(l.c_str(), 19.0f) + 40;
            const bool on = i == cur;
            const Rect pill{x, cy - 20, w, 40};
            list.rounded_rect(pill, 20, on ? page_accent_ : kWhite.with_alpha(0.08f));
            ui::text(list, fonts.semibold, l.c_str(), pill.cx(), cy + 7, 19,
                     on ? Color::rgb(0x0b0d16) : kWhite.with_alpha(0.65f), gfx::Align::center);
            x += w + 10;
        }
        x += 4;
        ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::r1, x, cy, 30.0f);
        if (first > 0 || first + win < n)
        {
            char pos[24];
            std::snprintf(pos, sizeof(pos), "%d / %d", cur + 1, n);
            ui::text(list, fonts.regular, pos, 1872, cy + 46, 16, kWhite.with_alpha(0.4f),
                     gfx::Align::right);
        }
    }

    void shop_ui_tick()
    {
        if (!shop_ui_init_)
        {
            shop_ui_init_ = true;
            grid_setup(shop_grid_, false);
            shop_grid_.art = [this](ui::Canvas &canvas, const gfx::Rect &art, float radius,
                                    const ui::CardItem &it, float focus) {
                if (it.tag < 0 || it.tag >= static_cast<int>(shop_items_.size()))
                    return;
                const StoreItem &si = shop_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);
            };
        }
        grid_theme(shop_grid_);
        if (shop_grid_gen_ < 0)
        {
            shop_grid_gen_ = 0;
            std::vector<ui::CardItem> cards;
            cards.reserve(shop_items_.size());
            for (std::size_t i = 0; i < shop_items_.size(); ++i)
            {
                ui::CardItem c;
                c.title = shop_items_[i].name;
                c.tag = static_cast<int>(i);
                cards.push_back(std::move(c));
            }
            shop_grid_.set_items(std::move(cards));
            if (!shop_items_.empty())
                shop_grid_.set_focus(
                    std::clamp(shop_filtered_ ? 0 : shop_focus_restore_, 0,
                               static_cast<int>(shop_items_.size()) - 1),
                    true);
        }
        shop_grid_.update(fm_dt_);
        // copertine: la riga a fuoco e le due successive arrivano prima di servire
        const int f = shop_grid_.focus(), n = static_cast<int>(shop_items_.size());
        for (int i = std::max(0, (f / 6 - 1) * 6); i < std::min(n, (f / 6 + 3) * 6); ++i)
            psplay::CoverCache::get().prefetch(shop_items_[static_cast<std::size_t>(i)].poster);
    }

    void update_shop(const InputFrame &input, app::Feedback &feedback)
    {
        shop_ui_tick();
        if (shop_qr_)
        {
            if (input.is_pressed(Action::menu) || input.is_pressed(Action::back))
            {
                shop_qr_ = false;
                page_ate_back_ = true;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            if (shop_order_.size() > 1)
            {
                shop_select(shop_pos_ + (input.is_pressed(Action::page_next) ? 1 : -1));
                feedback.play(audio::Cue::tab, 0.9f);
            }
            return;
        }
        if (!shop_items_.empty() && !input.is_pressed(Action::back) &&
            shop_grid_.handle(input, feedback) == ui::Event::activated)
        {
            shop_item_idx_ = std::clamp(shop_grid_.focus(), 0,
                                        static_cast<int>(shop_items_.size()) - 1);
            shop_mirror_ = 0;
            page_ = Page::shopitem;
            apply_palette(false);
            feedback.play(audio::Cue::open, 0.9f);
            return;
        }
        if (input.is_pressed(Action::back) && shop_filtered_)
        {
            const auto m = shop_mem_.find(shop_cur_url_);
            if (m != shop_mem_.end())
                shop_items_ = m->second;
            shop_filtered_ = false;
            shop_grid_gen_ = -1;
            store_note_ = shop_labels_.empty() ? "" : shop_labels_[static_cast<std::size_t>(shop_pos_)];
            page_ate_back_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }
        if (input.is_pressed(Action::west))
            kbd_open(0, feedback);
        if (input.is_pressed(Action::menu))
        {
            shop_qr_ = true;
            feedback.play(audio::Cue::open, 0.8f);
        }
    }

    void draw_shop(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        if (!shop_items_.empty())
            shop_grid_.draw(canvas);
        else if (!shop_loading_.empty())
            draw_grid_skeleton(list);
        else
            ui::paragraph(list, fonts.regular,
                          catalogs_.empty()
                              ? "Nessun catalogo. Options: aggiungine uno dal telefono."
                              : "Catalogo vuoto o non raggiungibile. L1/R1: cambia catalogo.",
                          kMargin, 360, 26, 1200, 38, kWhite.with_alpha(0.55f), 3);
        draw_header_band(list);
        page_header(list, "Tools", "Shop");
        draw_switcher(list, shop_labels_, shop_pos_, 128.0f);
        if (!shop_items_.empty())
        {
            char cnt[64];
            std::snprintf(cnt, sizeof(cnt), "%d / %d%s", shop_grid_.focus() + 1,
                          static_cast<int>(shop_items_.size()), shop_filtered_ ? "  (ricerca)" : "");
            ui::text(list, fonts.regular, cnt, 48, 232, 18, kWhite.with_alpha(0.45f));
        }
    }

    void draw_shop_overlay(app::Frame &frame) const
    {
        if (page_ != Page::shop || !shop_qr_)
            return;
        const ui::Fonts &fonts = context_.fonts;
        gfx::DrawList &list = frame.overlay;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                          Color::rgb(0x05070f, 0.85f));
        const Rect panel{960 - 420, 540 - 300, 840, 600};
        list.rounded_rect(panel, 28, Color::rgb(0x0d1220, 0.98f));
        list.bordered_rect(panel, 28, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.6f));
        ui::text(list, fonts.semibold, "AGGIUNGI CATALOGO", panel.cx(), panel.y + 70, 22,
                 page_accent_, gfx::Align::center, 3.0f);
        draw_qr_small(list, webpanel_.url(), panel.cx() - 140, panel.y + 120, 280);
        ui::paragraph(list, fonts.regular,
                      "Inquadra dal telefono e incolla l'URL di un catalogo JSON. "
                      "Comparira' tra quelli di L1/R1 al prossimo ingresso nello shop.",
                      panel.x + 80, panel.y + 450, 23, panel.w - 160, 34, kWhite.with_alpha(0.85f),
                      3);
    }

    // ================= v7.10: streaming (Cinemeta) =================

    struct StreamSource
    {
        const char *label;
        const char *type;
        const char *catalog;
    };
    static constexpr StreamSource kStreamSources[] = {
        {"Film popolari", "movie", "top"},
        {"Serie popolari", "series", "top"},
        {"Film in evidenza", "movie", "imdbRating"},
        {"Serie in evidenza", "series", "imdbRating"},
    };
    static constexpr int kStreamCount = 4;

    struct StreamItem
    {
        std::string id, type, name, poster, year, rating, genres, desc;
    };

    struct StreamReq
    {
        int gen, pos, skip;
        std::string url, cache;
    };

    static std::string jstr(cJSON *o, const char *key)
    {
        cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
        if (cJSON_IsString(v) && v->valuestring)
            return v->valuestring;
        if (cJSON_IsNumber(v))
        {
            char b[32];
            std::snprintf(b, sizeof(b), "%g", v->valuedouble);
            return b;
        }
        return "";
    }

    static void stream_parse(const std::string &body, std::vector<StreamItem> &out)
    {
        cJSON *root = cJSON_Parse(body.c_str());
        cJSON *metas = root ? cJSON_GetObjectItemCaseSensitive(root, "metas") : nullptr;
        if (cJSON_IsArray(metas))
        {
            const int n = cJSON_GetArraySize(metas);
            for (int i = 0; i < n; ++i)
            {
                cJSON *m = cJSON_GetArrayItem(metas, i);
                StreamItem it;
                it.id = jstr(m, "id");
                it.type = jstr(m, "type");
                it.name = jstr(m, "name");
                it.poster = jstr(m, "poster");
                it.year = jstr(m, "releaseInfo");
                it.rating = jstr(m, "imdbRating");
                it.desc = jstr(m, "description");
                cJSON *g = cJSON_GetObjectItemCaseSensitive(m, "genres");
                if (!cJSON_IsArray(g))
                    g = cJSON_GetObjectItemCaseSensitive(m, "genre");
                for (int k = 0; cJSON_IsArray(g) && k < cJSON_GetArraySize(g) && k < 3; ++k)
                {
                    cJSON *gi = cJSON_GetArrayItem(g, k);
                    if (cJSON_IsString(gi) && gi->valuestring)
                        it.genres += std::string(it.genres.empty() ? "" : ", ") + gi->valuestring;
                }
                if (!it.name.empty())
                    out.push_back(std::move(it));
            }
        }
        cJSON_Delete(root);
    }

    static void *stream_worker(void *arg)
    {
        StreamReq *r = static_cast<StreamReq *>(arg);
        std::string body, source;
        const bool ok = fetch_cached(r->url, r->cache, 6 * 3600, body, source);
        std::vector<StreamItem> items;
        if (ok)
            stream_parse(body, items);
        PPL_I("stream", "catalogo %d skip %d: %zu titoli (%s)", r->pos, r->skip, items.size(),
              source.c_str());
        ::pthread_mutex_lock(&stream_mx_);
        if (r->gen == stream_gen_.load())
        {
            stream_res_gen_ = r->gen;
            stream_res_items_.swap(items);
            stream_res_note_ = source;
            stream_res_ok_ = ok;
            stream_res_skip_ = r->skip;
        }
        ::pthread_mutex_unlock(&stream_mx_);
        delete r;
        return nullptr;
    }

    void stream_request(int skip)
    {
        const StreamSource &src = kStreamSources[stream_pos_];
        std::string url = std::string("https://v3-cinemeta.strem.io/catalog/") + src.type + "/" +
                          src.catalog;
        if (skip > 0)
            url += "/skip=" + std::to_string(skip);
        url += ".json";
        const int gen = ++stream_gen_;
        auto *r = new StreamReq{gen, stream_pos_, skip, url, shop_cache_path(url, "streaming")};
        stream_busy_ = true;
        stream_note_ = skip > 0 ? "Carico altri titoli..." : std::string("Carico ") + src.label + "...";
        if (!psplay::spawn_worker("stream_worker", &PsPlay::stream_worker, r))
        {
            delete r;
            stream_busy_ = false;
            stream_note_ = "Impossibile avviare il caricamento";
        }
    }

    void stream_select(int pos)
    {
        pos = ((pos % kStreamCount) + kStreamCount) % kStreamCount;
        if (!stream_items_.empty() && !stream_filtered_)
        {
            stream_mem_[stream_pos_] = stream_items_;
            stream_focus_mem_[stream_pos_] = stream_grid_.focus();
        }
        stream_pos_ = pos;
        stream_filtered_ = false;
        stream_detail_ = false;
        const auto m = stream_mem_.find(pos);
        stream_focus_restore_ = stream_focus_mem_.count(pos) ? stream_focus_mem_[pos] : 0;
        if (m != stream_mem_.end())
        {
            ++stream_gen_; // un caricamento in corso dell'altra categoria non vale piu'
            stream_busy_ = false;
            stream_items_ = m->second;
            stream_grid_gen_ = -1;
            stream_note_ = std::string(kStreamSources[pos].label) + ": " +
                           std::to_string(stream_items_.size()) + " titoli";
            return;
        }
        stream_items_.clear();
        stream_more_ = true;
        stream_grid_gen_ = -1;
        stream_request(0);
    }

    void stream_poll()
    {
        ::pthread_mutex_lock(&stream_mx_);
        if (stream_res_gen_ >= 0)
        {
            if (stream_res_gen_ == stream_gen_.load())
            {
                const std::size_t got = stream_res_items_.size();
                if (stream_res_skip_ == 0)
                    stream_items_.clear();
                std::set<std::string> have;
                for (const StreamItem &it : stream_items_)
                    have.insert(it.id);
                std::size_t added = 0;
                for (StreamItem &it : stream_res_items_)
                    if (have.insert(it.id).second)
                    {
                        stream_items_.push_back(std::move(it));
                        ++added;
                    }
                stream_more_ = stream_res_ok_ && added > 0;
                stream_busy_ = false;
                stream_mem_[stream_pos_] = stream_items_;
                stream_note_ = stream_res_ok_
                                   ? std::string(kStreamSources[stream_pos_].label) + ": " +
                                         std::to_string(stream_items_.size()) + " titoli (" +
                                         stream_res_note_ + ")"
                                   : std::string(kStreamSources[stream_pos_].label) + ": " +
                                         stream_res_note_;
                if (stream_res_skip_ == 0)
                    stream_grid_gen_ = -1;
                else if (added > 0)
                    stream_grid_gen_ = -2; // aggiunta in coda: si tiene il fuoco
                (void)got;
            }
            stream_res_gen_ = -1;
            stream_res_items_.clear();
        }
        ::pthread_mutex_unlock(&stream_mx_);
    }

    void stream_ui_tick()
    {
        if (!stream_ui_init_)
        {
            stream_ui_init_ = true;
            grid_setup(stream_grid_, true);
            stream_grid_.art = [this](ui::Canvas &canvas, const gfx::Rect &art, float radius,
                                      const ui::CardItem &it, float focus) {
                if (it.tag < 0 || it.tag >= static_cast<int>(stream_items_.size()))
                    return;
                const StreamItem &si = stream_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);
            };
        }
        grid_theme(stream_grid_);
        if (stream_grid_gen_ != 0)
        {
            const int keep = stream_grid_gen_ == -2 ? stream_grid_.focus()
                                                    : (stream_filtered_ ? 0 : stream_focus_restore_);
            stream_grid_gen_ = 0;
            std::vector<ui::CardItem> cards;
            cards.reserve(stream_items_.size());
            for (std::size_t i = 0; i < stream_items_.size(); ++i)
            {
                ui::CardItem c;
                c.title = stream_items_[i].name;
                c.subtitle = stream_items_[i].year;
                if (!stream_items_[i].rating.empty())
                    c.badge = stream_items_[i].rating;
                c.tag = static_cast<int>(i);
                cards.push_back(std::move(c));
            }
            stream_grid_.set_items(std::move(cards));
            if (!stream_items_.empty())
                stream_grid_.set_focus(
                    std::clamp(keep, 0, static_cast<int>(stream_items_.size()) - 1), true);
        }
        stream_grid_.update(fm_dt_);
        const int f = stream_grid_.focus(), n = static_cast<int>(stream_items_.size());
        for (int i = std::max(0, (f / 6 - 1) * 6); i < std::min(n, (f / 6 + 3) * 6); ++i)
            psplay::CoverCache::get().prefetch(stream_items_[static_cast<std::size_t>(i)].poster);
        // pagina successiva quando il fuoco arriva alle ultime due righe
        if (!stream_busy_ && stream_more_ && !stream_filtered_ && n > 0 && f >= n - 12)
            stream_request(n);
    }

    void update_streaming(const InputFrame &input, app::Feedback &feedback)
    {
        stream_ui_tick();
        if (stream_detail_)
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                stream_detail_ = false;
                page_ate_back_ = true;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            stream_select(stream_pos_ + (input.is_pressed(Action::page_next) ? 1 : -1));
            feedback.play(audio::Cue::tab, 0.9f);
            return;
        }
        if (!stream_items_.empty() && !input.is_pressed(Action::back) &&
            stream_grid_.handle(input, feedback) == ui::Event::activated)
        {
            stream_detail_ = true;
            feedback.play(audio::Cue::modal_open, 0.9f);
            return;
        }
        if (input.is_pressed(Action::back) && stream_filtered_)
        {
            const auto m = stream_mem_.find(stream_pos_);
            if (m != stream_mem_.end())
                stream_items_ = m->second;
            stream_filtered_ = false;
            stream_grid_gen_ = -1;
            page_ate_back_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }
        if (input.is_pressed(Action::west))
            kbd_open(4, feedback);
    }

    void draw_streaming(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        if (!stream_items_.empty())
            stream_grid_.draw(canvas);
        else if (stream_busy_)
            draw_grid_skeleton(list);
        else
            ui::paragraph(list, fonts.regular,
                          "Catalogo non raggiungibile (serve la rete). "
                          "L1/R1: cambia categoria e riprova.",
                          kMargin, 360, 26, 1200, 38, kWhite.with_alpha(0.55f), 3);
        draw_header_band(list);
        page_header(list, "Media", "Streaming");
        std::vector<std::string> labels;
        for (const StreamSource &src : kStreamSources)
            labels.push_back(src.label);
        draw_switcher(list, labels, stream_pos_, 128.0f);
        if (!stream_items_.empty())
        {
            char cnt[64];
            std::snprintf(cnt, sizeof(cnt), "%d / %d%s  \xC2\xB7  metadati Cinemeta",
                          stream_grid_.focus() + 1, static_cast<int>(stream_items_.size()),
                          stream_more_ && !stream_filtered_ ? "+" : "");
            ui::text(list, fonts.regular, cnt, 48, 232, 18, kWhite.with_alpha(0.45f));
        }
    }

    void draw_stream_overlay(app::Frame &frame) const
    {
        if (page_ != Page::streaming || !stream_detail_ || stream_items_.empty())
            return;
        const int f = std::clamp(stream_grid_.focus(), 0, static_cast<int>(stream_items_.size()) - 1);
        const StreamItem &it = stream_items_[static_cast<std::size_t>(f)];
        const ui::Fonts &fonts = context_.fonts;
        gfx::DrawList &list = frame.overlay;
        frame.glass = true;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                          Color::rgb(0x03050b, 0.6f));
        const Rect panel{240, 170, 1440, 700};
        if (frame.glass_texture)
            list.glass(frame.glass_texture, panel, 30, Color::rgb(0x0d1220, 0.82f));
        else
            list.rounded_rect(panel, 30, Color::rgb(0x0d1220, 0.97f));
        list.bordered_rect(panel, 30, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.12f));
        ui::Canvas canvas{list, fonts, frame.glass_texture, clock_};
        const Rect poster{panel.x + 40, panel.y + 40, 413, 620};
        list.shadow({poster.x, poster.y + 10, poster.w, poster.h}, 18, 30, Color::rgb(0x000000, 0.5f));
        draw_cover_fill(canvas, poster, 18, it.poster, it.name, 1.0f);
        const float tx = poster.x + poster.w + 48, tw = panel.x + panel.w - 48 - tx;
        ui::paragraph(list, fonts.display, it.name.c_str(), tx, panel.y + 96, 44, tw, 52, kWhite, 2);
        std::string meta = it.type == "series" ? "Serie" : "Film";
        if (!it.year.empty())
            meta += "  \xC2\xB7  " + it.year;
        if (!it.rating.empty())
            meta += "  \xC2\xB7  IMDb " + it.rating;
        ui::text(list, fonts.semibold, meta.c_str(), tx, panel.y + 196, 22, page_accent_);
        if (!it.genres.empty())
            ui::text(list, fonts.regular, it.genres.c_str(), tx, panel.y + 232, 21,
                     kWhite.with_alpha(0.6f));
        ui::paragraph(list, fonts.regular,
                      it.desc.empty() ? "Nessuna trama nei metadati." : it.desc.c_str(), tx,
                      panel.y + 290, 23, tw, 34, kWhite.with_alpha(0.85f), 9);
        list.rounded_rect({tx, panel.y + panel.h - 96, tw, 56}, 16, kWhite.with_alpha(0.06f));
        ui::paragraph(list, fonts.regular,
                      "Riproduzione: servono gli addon di stream di Stremio, non ancora portati "
                      "nell'app nativa. Per ora qui trovi catalogo e schede.",
                      tx + 20, panel.y + panel.h - 74, 18, tw - 40, 24, kWhite.with_alpha(0.55f), 2);
    }

    // ---------------- vecchio helper di scorrimento ----------------

''')

# il caricamento automatico ora e' shop_select(): il vecchio flag resterebbe inutilizzato
rep('''    bool shop_autoload_ = false;
''', '')

# ------------------------------------------------------------------ membri
rep('''    float fm_dt_ = 1.0f / 60.0f;''', '''    float fm_dt_ = 1.0f / 60.0f;
    // v7.10: pagine che consumano Cerchio (scheda aperta, ricerca da annullare)
    bool page_ate_back_ = false;
    // v7.10: shop a griglia
    ui::GridView shop_grid_;
    bool shop_ui_init_ = false;
    int shop_grid_gen_ = -1;
    std::vector<int> shop_order_;
    std::vector<std::string> shop_labels_;
    int shop_pos_ = 0;
    std::string shop_cur_url_, shop_loading_;
    bool shop_filtered_ = false;
    int shop_focus_restore_ = 0;
    std::map<std::string, std::vector<StoreItem>> shop_mem_; // cataloghi gia' aperti
    std::map<std::string, int> shop_focus_mem_;
    static inline pthread_mutex_t shop_mx_ = PTHREAD_MUTEX_INITIALIZER;
    static inline std::atomic<int> shop_gen_{0};
    static inline int shop_res_gen_ = -1; // sotto shop_mx_
    static inline std::vector<StoreItem> shop_res_items_;
    static inline std::string shop_res_note_;
    static inline bool shop_res_ok_ = false;
    // v7.10: streaming
    ui::GridView stream_grid_;
    bool stream_ui_init_ = false, stream_busy_ = false, stream_more_ = true;
    bool stream_filtered_ = false, stream_detail_ = false;
    int stream_grid_gen_ = -1, stream_pos_ = 0, stream_focus_restore_ = 0;
    std::vector<StreamItem> stream_items_;
    std::map<int, std::vector<StreamItem>> stream_mem_;
    std::map<int, int> stream_focus_mem_;
    std::string stream_note_;
    static inline pthread_mutex_t stream_mx_ = PTHREAD_MUTEX_INITIALIZER;
    static inline std::atomic<int> stream_gen_{0};
    static inline int stream_res_gen_ = -1, stream_res_skip_ = 0; // sotto stream_mx_
    static inline std::vector<StreamItem> stream_res_items_;
    static inline std::string stream_res_note_;
    static inline bool stream_res_ok_ = false;''')

io.open(P, 'w', encoding='utf-8').write(s)

# ------------------------------------------------------------------ nanojpeg: stato globale
I = os.path.join(ROOT, 'src/psplay/image.hpp')
t = io.open(I, encoding='utf-8').read()
old = '''    psplay::crumb(std::string("njDecode:") + path);
    njInit();'''
assert t.count(old) == 1
t = t.replace(old, '''    psplay::crumb(std::string("njDecode:") + path);
    // v7.10: nanojpeg ha uno stato globale e ora decodificano anche i thread delle copertine
    static pthread_mutex_t nj_lock = PTHREAD_MUTEX_INITIALIZER;
    ::pthread_mutex_lock(&nj_lock);
    struct Unlock
    {
        pthread_mutex_t *m;
        ~Unlock()
        {
            ::pthread_mutex_unlock(m);
        }
    } nj_unlock{&nj_lock};
    njInit();''')
old = '''#include <map>
#include <sys/stat.h>'''
assert t.count(old) == 1
t = t.replace(old, '''#include <map>
#include <pthread.h>
#include <sys/stat.h>''')
io.open(I, 'w', encoding='utf-8').write(t)

# ------------------------------------------------------------------ versione
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.009"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.009"', '"contentVersion": "01.007.010"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.9");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.9");',
                                                   'psplay::log::init("PS Play Native GL v7.10");'))
print('patch_v710_a: ok')
