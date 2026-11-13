# v7.12: Payload Hub dall'ELF (logica in src/psplay/payload_hub.hpp, catalogo statico
# src/ppcore/psplay_pmstore_static.h importato invariato) con interfaccia a componenti.
# Le tile "Payload Store" e "Invia Payload" aprono lo stesso Hub (L1/R1 fra le schede):
#   Libreria | Coda | Store | Strumenti
# Sostituisce le pagine payloads/sender della v5-v7.11, che avevano:
#  - aggiornamento del catalogo SUL MAIN THREAD (Quadrato bloccava l'interfaccia)
#  - payload dello store scaricati nella coda download generica (cartella downloads),
#    nessuna versione registrata, nessun controllo SHA-256, nessun "aggiorna"
#  - scan_payload_files con un array static di psplay::dp(): due dp() nello stesso
#    inizializzatore condividono il buffer statico -> /data/ps_play/payloads non veniva
#    MAI scansionata (si vedeva solo downloads/)
#  - invio sul main thread
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()

def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:80], s.count(old))
    s = s.replace(old, new)

def cut(start, end, new):
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:60], s.count(start), end[:60], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]

rep('''#include "psplay/cover_cache.hpp"    // v7.10: copertine asincrone con cache''',
    '''#include "psplay/cover_cache.hpp"    // v7.10: copertine asincrone con cache
#include "psplay/payload_hub.hpp"    // v7.12: Payload Hub dall'ELF''')

# ---- disegno / input
rep('''            case Page::payloads:
                draw_payloads(list);
                break;
            case Page::sender:
                draw_sender(list);
                break;''', '''            case Page::payloads:
            case Page::sender:
                draw_payload_hub(list); // v7.12
                break;''')
cut('''        case Page::payloads:
        {
            const std::vector<int> view = store_view();''', '''        case Page::emuplay:
            update_emuplay(input, feedback);''', '''        case Page::payloads:
            update_payload_hub(input, feedback); // v7.12
            break;
''')
rep('''        case Page::sender:
            update_sender(input, feedback);
            break;''', '''        case Page::sender:
            update_payload_hub(input, feedback); // v7.12
            break;''')
rep('''        draw_stream_overlay(frame); // v7.10''', '''        draw_stream_overlay(frame); // v7.10
        draw_hub_overlay(frame);    // v7.12''')

# ---- ingresso nelle pagine: stesse tile, stesso Hub
cut('''        else if (page == Page::payloads)
        {
            load_payload_store();''', '''        else if (page == Page::torrent)''', '''        else if (page == Page::payloads || page == Page::sender)
        {
            // v7.12: Payload Hub; la tile Store apre la scheda Store, Invia la Libreria
            ph_tab_ = page == Page::payloads ? 2 : 0;
            hub_enter();
        }
''')

# ---- file manager: un .elf/.bin aperto da li' arriva in Libreria gia' scelto
rep('''                const std::string full = files_cwd_ + "/" + e.name;
                payload_files_.insert(payload_files_.begin(), full);
                sender_file_ = 0;
                page_ = Page::sender;''', '''                const std::string full = files_cwd_ + "/" + e.name;
                ph_picked_ = full; // v7.12: in cima alla Libreria del Payload Hub
                ph_tab_ = 0;
                hub_enter();
                page_ = Page::sender;''')

# ---- ogni frame: risultati del lavoro in background, coda di invio
rep('''        psplay::CoverCache::get().pump(3);''', '''        psplay::CoverCache::get().pump(3);
        hub_tick(); // v7.12: download/invii/catalogo del Payload Hub, anche fuori pagina''')

# ---- elfldr ascolta su 9021 (come l'ELF); 9020 resta selezionabile
rep('''    int sender_port_ = 9020;''', '''    int sender_port_ = 9021; // v7.12: elfldr (prima 9020)''')

# ---- suggerimenti
rep('''        case Page::streaming:
        case Page::stremio:
            stremio_hints(h, status, status_col);
            return;''', '''        case Page::streaming:
        case Page::stremio:
            stremio_hints(h, status, status_col);
            return;
        case Page::payloads:
        case Page::sender:
            hub_hints(h, status, status_col);
            return;''')

# ---- codice dell'Hub
rep('''    // ================= v7.10: shop a griglia =================''', r'''    // ================= v7.12: Payload Hub =================

    std::string ph_target() const
    {
        return sender_ip_.empty() ? std::string("127.0.0.1") : sender_ip_;
    }

    void hub_enter()
    {
        ph_.set_root(psplay::data_root());
        ph_.scan_library();
        ph_.refresh_catalog(false); // online se la cache manca o ha piu' di 24 h
        ph_dirty_ = true;
    }

    void hub_tick()
    {
        if (!ph_started_)
            return;
        ph_.set_root(psplay::data_root());
        for (const psplay::PayloadHub::Msg &m : ph_.poll(clock_))
        {
            ph_note_ = m.text;
            ph_note_err_ = m.error;
            ph_dirty_ = true;
        }
    }

    static std::string ph_size(long long b)
    {
        char t[32];
        if (b >= (1 << 20))
            std::snprintf(t, sizeof(t), "%.1f MB", b / 1048576.0);
        else
            std::snprintf(t, sizeof(t), "%lld KB", (b + 1023) / 1024);
        return t;
    }

    void hub_rebuild()
    {
        ph_dirty_ = false;
        std::vector<ui::ListItem> v;
        auto header = [&](std::string t) {
            ui::ListItem it;
            it.title = std::move(t);
            it.header = true;
            v.push_back(std::move(it));
        };
        const std::string base = ph_.dir();
        if (ph_tab_ == 0) // Libreria
        {
            if (!ph_picked_.empty())
            {
                ui::ListItem it;
                it.title = ph_picked_.substr(ph_picked_.rfind('/') + 1);
                it.subtitle = "Dal file manager: " + ph_picked_;
                it.badge = "SCELTO";
                it.tag = -2;
                v.push_back(std::move(it));
            }
            const auto &lib = ph_.library();
            for (std::size_t i = 0; i < lib.size(); ++i)
            {
                ui::ListItem it;
                it.title = lib[i].name;
                const std::string dir = lib[i].path.substr(0, lib[i].path.rfind('/'));
                it.subtitle = dir.size() > base.size() ? "payloads" + dir.substr(base.size()) : "payloads";
                it.value = ph_size(lib[i].size);
                const auto q = std::find(ph_.queue.begin(), ph_.queue.end(), lib[i].path);
                if (q != ph_.queue.end())
                    it.badge = "CODA " + std::to_string(q - ph_.queue.begin() + 1);
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
            if (lib.empty() && ph_picked_.empty())
                header("Nessun payload in " + base + ": scaricane dallo Store (R1)");
        }
        else if (ph_tab_ == 1) // Coda
        {
            ui::ListItem d;
            d.title = "Ritardo fra un invio e l'altro";
            d.subtitle = "Sinistra/destra per cambiarlo";
            d.value = std::to_string(ph_.delay_s) + " s";
            d.tag = -1;
            v.push_back(std::move(d));
            for (std::size_t i = 0; i < ph_.queue.size(); ++i)
            {
                ui::ListItem it;
                const std::string &p = ph_.queue[i];
                it.title = std::to_string(i + 1) + ".  " + p.substr(p.rfind('/') + 1);
                it.subtitle = p;
                if (ph_.queue_running() && static_cast<int>(i) == ph_.queue_step() - 1)
                    it.badge = "IN INVIO";
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
            if (ph_.queue.empty())
                header("Coda vuota: in Libreria Quadrato aggiunge un payload (max 16)");
        }
        else if (ph_tab_ == 2) // Store
        {
            const auto &items = ph_.items();
            std::string cat;
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                if (items[i].cat != cat)
                {
                    cat = items[i].cat;
                    header(cat.empty() ? "Altro" : cat);
                }
                ui::ListItem it;
                it.title = items[i].name;
                it.subtitle = items[i].desc.substr(0, 140);
                it.value = items[i].ver.empty() ? "" : "v" + items[i].ver;
                const int idx = static_cast<int>(i);
                if (ph_.downloading(idx))
                    it.badge = "IN DOWNLOAD";
                else if (ph_.update_avail(idx))
                    it.badge = "AGGIORNA";
                else if (ph_.installed(idx))
                    it.badge = "INSTALLATO";
                it.tag = idx;
                v.push_back(std::move(it));
            }
        }
        else // Strumenti
        {
            auto act = [&](int tag, const char *t, std::string value, const char *sub) {
                ui::ListItem it;
                it.title = t;
                it.value = std::move(value);
                it.subtitle = sub;
                it.tag = tag;
                v.push_back(std::move(it));
            };
            header("Invio");
            act(0, ph_.queue_running() ? "Ferma la coda" : "Invia la coda",
                ph_.queue_running() ? std::to_string(ph_.queue_step()) + " / " + std::to_string(ph_.queue.size())
                                    : std::to_string(ph_.queue.size()) + " payload",
                "In ordine, col ritardo scelto nella scheda Coda");
            const int ls = ph_.loader_state();
            act(1, "Prova il loader",
                ls == 1 ? "raggiungibile" : ls == -1 ? "assente" : ls == 2 ? "prova..." : "non provato",
                "Apre una connessione verso destinazione e porta");
            act(2, "Destinazione", ph_target() + (sender_ip_.empty() ? " (questa console)" : ""),
                "Croce: alterna questa console / PS5 trovata in LAN");
            act(3, "Porta", std::to_string(sender_port_), "9021 elfldr, 9020 loader alternativo");
            act(4, "Scrivi un IP", "", "Tastiera: indirizzo di un'altra console");
            act(5, "Cerca una PS5 in LAN",
                ph_.scanning() ? "ricerca..." : (ph_.lan_found().empty() ? "" : ph_.lan_found()),
                "Host con la porta 9021 aperta nella tua rete");
            header("Libreria e store");
            act(6, "Riscansiona la libreria", std::to_string(ph_.library().size()) + " payload", "");
            act(7, "Svuota la coda", "", "");
            act(8, "Aggiorna il catalogo",
                ph_.catalog_state() == 1 ? "in corso..." : std::to_string(ph_.items().size()) + " voci",
                "AIO Store di nexgen999 unito a quello incorporato");
            const int up = ph_.updates_count();
            act(9, "Aggiorna tutti i payload", up ? std::to_string(up) + " disponibili" : "tutto aggiornato",
                "Solo quelli installati dallo store con una versione nuova");
            act(10, "Carica dal telefono (Web Panel)", "", "QR del pannello web: i file finiscono in payloads");
        }
        const int f = ph_list_.focus();
        ph_list_.set_items(std::move(v));
        ph_list_.set_focus(std::max(0, f), true);
    }

    void hub_send(const std::string &path, app::Feedback &feedback)
    {
        ph_.send(path, ph_target(), sender_port_);
        ph_note_ = "Invio di " + path.substr(path.rfind('/') + 1) + " a " + ph_target() + ":" +
                   std::to_string(sender_port_) + "...";
        ph_note_err_ = false;
        feedback.play(audio::Cue::open, 0.9f);
    }

    void update_payload_hub(const InputFrame &input, app::Feedback &feedback)
    {
        if (!ph_started_)
        {
            ph_started_ = true;
            ph_list_.set_bounds({kMargin, 268, 1824 - kMargin, 740});
            ph_list_.style.row_height = 74.0f;
            ph_list_.style.title_size = 24.0f;
            ph_list_.style.subtitle_size = 16.0f;
            ph_list_.style.highlight.kind = ui::HighlightKind::bar;
            hub_enter();
            ph_.own_ip_ = psplay::WebPanel::local_ip();
        }
        ui::Theme t = ui::default_theme();
        t.primary = t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.6f);
        ph_list_.style.theme = t;
        ph_list_.update(fm_dt_);
        if (ph_dirty_)
            hub_rebuild();
        if (ph_qr_)
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm) ||
                input.is_pressed(Action::menu))
            {
                ph_qr_ = false;
                page_ate_back_ = true;
                ph_.scan_library(); // i file caricati dal telefono compaiono subito
                ph_dirty_ = true;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            ph_tab_ = (ph_tab_ + (input.is_pressed(Action::page_next) ? 1 : 3)) % 4;
            ph_list_.set_focus(0, true);
            ph_dirty_ = true;
            feedback.play(audio::Cue::tab, 0.9f);
            return;
        }
        const auto &items = ph_list_.items();
        const int f = ph_list_.focus();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) ? items[static_cast<std::size_t>(f)].tag : -100;
        if (ph_tab_ == 1 && tag == -1 && (input.nav == Direction::left || input.nav == Direction::right))
        {
            ph_.delay_s = std::clamp(ph_.delay_s + (input.nav == Direction::right ? 1 : -1), 0, 120);
            ph_.save_config();
            ph_dirty_ = true;
            feedback.play(audio::Cue::focus, 0.8f);
            return;
        }
        const bool activated = !input.is_pressed(Action::back) &&
                               ph_list_.handle(input, feedback) == ui::Event::activated;
        const auto &lib = ph_.library();
        switch (ph_tab_)
        {
        case 0: // Libreria
        {
            const std::string path = tag == -2 ? ph_picked_
                                     : tag >= 0 && tag < static_cast<int>(lib.size()) ? lib[static_cast<std::size_t>(tag)].path
                                                                                      : std::string();
            if (activated && !path.empty())
                hub_send(path, feedback);
            if (input.is_pressed(Action::west) && !path.empty())
            {
                if (!ph_.toggle_queue(path))
                    ph_note_ = "Coda piena (16 payload)";
                else
                    ph_note_ = ph_.in_queue(path) ? "Aggiunto alla coda (salvata in config.txt)" : "Tolto dalla coda";
                ph_dirty_ = true;
                feedback.play(audio::Cue::toggle, 0.8f);
            }
            if (input.is_pressed(Action::north))
            {
                ph_.scan_library();
                ph_note_ = std::to_string(ph_.library().size()) + " payload in " + ph_.dir();
                ph_dirty_ = true;
                feedback.play(audio::Cue::open, 0.8f);
            }
            break;
        }
        case 1: // Coda
            if (tag >= 0)
            {
                if (activated)
                    hub_send(ph_.queue[static_cast<std::size_t>(tag)], feedback);
                if (input.is_pressed(Action::north))
                {
                    ph_.remove_at(tag);
                    ph_dirty_ = true;
                    feedback.play(audio::Cue::back, 0.8f);
                }
                if (input.is_pressed(Action::west) && tag > 0)
                {
                    ph_.move_up(tag);
                    ph_list_.set_focus(f - 1, false);
                    ph_dirty_ = true;
                    feedback.play(audio::Cue::focus, 0.9f);
                }
            }
            break;
        case 2: // Store
            if (activated && tag >= 0)
            {
                if (ph_.download(tag))
                {
                    ph_note_ = (ph_.installed(tag) ? "Aggiorno " : "Scarico ") + ph_.items()[static_cast<std::size_t>(tag)].name +
                               " in " + ph_.dir();
                    ph_note_err_ = false;
                    feedback.play(audio::Cue::open, 0.9f);
                }
                ph_dirty_ = true;
            }
            if (input.is_pressed(Action::west))
            {
                const int q = ph_.update_all();
                ph_note_ = q ? std::to_string(q) + " aggiornamenti in download" : "Nessun aggiornamento disponibile";
                ph_dirty_ = true;
                feedback.play(q ? audio::Cue::open : audio::Cue::error, 0.8f);
            }
            if (input.is_pressed(Action::north))
            {
                ph_.refresh_catalog(true);
                ph_note_ = "Aggiorno il catalogo...";
                ph_dirty_ = true;
                feedback.play(audio::Cue::open, 0.8f);
            }
            break;
        default: // Strumenti
            if (!activated)
                break;
            switch (tag)
            {
            case 0:
                if (ph_.queue_running())
                    ph_.stop_queue();
                else if (ph_.queue.empty())
                    ph_note_ = "Coda vuota";
                else
                    ph_.run_queue(ph_target(), sender_port_);
                break;
            case 1:
                ph_.test_loader(ph_target(), sender_port_);
                break;
            case 2:
                sender_ip_ = sender_ip_.empty() ? ph_.lan_found() : std::string();
                if (sender_ip_.empty() && ph_.lan_found().empty())
                    ph_note_ = "Nessuna PS5 trovata in LAN: usa Cerca o Scrivi un IP";
                break;
            case 3:
                sender_port_ = sender_port_ == 9021 ? 9020 : 9021;
                break;
            case 4:
                kbd_open(5, feedback);
                break;
            case 5:
                ph_.lan_scan();
                ph_note_ = "Cerco una PS5 in LAN (fino a ~40 s)...";
                break;
            case 6:
                ph_.scan_library();
                break;
            case 7:
                ph_.clear_queue();
                break;
            case 8:
                ph_.refresh_catalog(true);
                break;
            case 9:
            {
                const int q = ph_.update_all();
                ph_note_ = q ? std::to_string(q) + " aggiornamenti in download" : "Nessun aggiornamento disponibile";
                break;
            }
            case 10:
                ph_qr_ = true;
                break;
            default:
                break;
            }
            ph_dirty_ = true;
            break;
        }
        if (input.is_pressed(Action::menu) && ph_tab_ < 2)
        {
            if (ph_.queue_running())
                ph_.stop_queue();
            else
                ph_.run_queue(ph_target(), sender_port_);
            ph_note_ = ph_.queue_running() ? "Coda avviata verso " + ph_target() : "Coda fermata";
            ph_dirty_ = true;
            feedback.play(audio::Cue::open, 0.9f);
        }
    }

    void hub_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        auto add = [&](B b, const char *label, B second = B::none) {
            h.push_back(ui::Hint{b, label, second});
        };
        add(B::l1, "Scheda", B::r1);
        if (ph_qr_)
        {
            add(B::circle, "Chiudi");
            return;
        }
        switch (ph_tab_)
        {
        case 0:
            add(B::cross, "Invia");
            add(B::square, "Coda");
            add(B::triangle, "Riscansiona");
            add(B::options, ph_.queue_running() ? "Ferma coda" : "Avvia coda");
            break;
        case 1:
            add(B::cross, "Invia");
            add(B::square, "Sposta su");
            add(B::triangle, "Togli");
            add(B::options, ph_.queue_running() ? "Ferma coda" : "Avvia coda");
            break;
        case 2:
            add(B::cross, "Scarica / aggiorna");
            add(B::square, "Aggiorna tutti");
            add(B::triangle, "Aggiorna catalogo");
            break;
        default:
            add(B::cross, "Esegui");
            break;
        }
        add(B::circle, "Indietro");
        status = ph_note_;
        if (ph_note_err_)
            status_col = Color::rgb(0xe74c3c);
    }

    void draw_payload_hub(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        ph_list_.draw(canvas);
        draw_header_band(list);
        page_header(list, "Tools", "Payload Hub");
        static const std::vector<std::string> kTabs = {"Libreria", "Coda", "Store", "Strumenti"};
        draw_switcher(list, kTabs, ph_tab_, 128.0f);
        const int ls = ph_.loader_state();
        std::string line = "Destinazione " + ph_target() + ":" + std::to_string(sender_port_) + "  \xC2\xB7  loader " +
                           (ls == 1 ? "raggiungibile" : ls == -1 ? "assente" : ls == 2 ? "in prova" : "non provato") +
                           "  \xC2\xB7  " + std::to_string(ph_.library().size()) + " payload  \xC2\xB7  coda " +
                           std::to_string(ph_.queue.size());
        if (ph_.queue_running())
            line += " (in invio " + std::to_string(ph_.queue_step()) + "/" + std::to_string(ph_.queue.size()) + ")";
        ui::text(list, fonts.regular, line.c_str(), 48, 232, 18, kWhite.with_alpha(0.5f));
    }

    void draw_hub_overlay(app::Frame &frame) const
    {
        if ((page_ != Page::payloads && page_ != Page::sender) || !ph_qr_)
            return;
        const ui::Fonts &fonts = context_.fonts;
        gfx::DrawList &list = frame.overlay;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.85f));
        const Rect panel{960 - 420, 540 - 300, 840, 600};
        list.rounded_rect(panel, 28, Color::rgb(0x0d1220, 0.98f));
        list.bordered_rect(panel, 28, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.6f));
        ui::text(list, fonts.semibold, "CARICA PAYLOAD DAL TELEFONO", panel.cx(), panel.y + 70, 22, page_accent_,
                 gfx::Align::center, 3.0f);
        draw_qr_small(list, webpanel_.url(), panel.cx() - 140, panel.y + 120, 280);
        ui::paragraph(list, fonts.regular,
                      "Inquadra il QR e carica .elf o .bin nella cartella payloads: chiudendo questa "
                      "finestra la Libreria si aggiorna.",
                      panel.x + 80, panel.y + 450, 23, panel.w - 160, 34, kWhite.with_alpha(0.85f), 3);
    }

    // ================= v7.10: shop a griglia =================''')

# l'aggiornamento automatico una volta a sessione ora e' refresh_catalog(false): flag inutile
rep('''    bool pl_updated_ = false;
''', '')

# ---- membri
rep('''    // v7.11: Stremio / Streaming''', '''    // v7.12: Payload Hub
    psplay::PayloadHub ph_;
    ui::ListView ph_list_;
    int ph_tab_ = 0;
    bool ph_started_ = false, ph_dirty_ = true, ph_qr_ = false, ph_note_err_ = false;
    std::string ph_note_, ph_picked_;
    // v7.11: Stremio / Streaming''')

io.open(P, 'w', encoding='utf-8').write(s)

V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.011"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.011"', '"contentVersion": "01.007.012"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.11");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.11");',
                                                   'psplay::log::init("PS Play Native GL v7.12");'))
print('patch_v712_a: ok')
