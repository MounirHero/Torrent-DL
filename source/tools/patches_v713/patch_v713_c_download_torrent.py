# v7.13: motore di download e client torrent dell'ELF nell'app nativa
#  - psplay::Downloader (download.hpp) diventa un adattatore sopra pp_dl_engine dell'ELF:
#    shop, repo, aggiornamenti, Web Panel e coda dal telefono passano tutti dal motore ELF
#    (scrittura diretta su file, pausa/ripresa HTTP Range, coda persistente che riparte
#    al riavvio, risoluzione delle pagine di hosting, TorBox/Real-Debrid, estrazione)
#  - torrent: libtransmission 3.00 dell'ELF (DHT, PEX, tracker HTTP/UDP, magnet, MSE,
#    3 torrent insieme, download sequenziale per guardare mentre scarica) al posto del
#    motore nativo riscritto a mano; ricerca torrent pp_torrent_search dell'ELF
#  - pagine Download e Torrent ricostruite con i componenti del kit
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')

# ------------------------------------------------------------------ download.hpp
D = os.path.join(ROOT, 'src/psplay/download.hpp')
d = io.open(D, encoding='utf-8').read()
assert d.count('\nclass Downloader\n{') == 1 and d.rstrip().endswith('} // namespace psplay')
d = d.replace('\nclass Downloader\n{', '\n// v7.13: motore v5-v7.12, sostituito dall\'adattatore Downloader qui sotto\nclass DownloaderLegacy\n{')
for a, b in [('\n    Downloader()', '\n    DownloaderLegacy()'), ('~Downloader()', '~DownloaderLegacy()'),
             ('static_cast<Downloader *>', 'static_cast<DownloaderLegacy *>')]:
    assert d.count(a) == 1, a
    d = d.replace(a, b)
d = d.rstrip()[:-len('} // namespace psplay')] + r'''// v7.13: stessa interfaccia di prima, motore = pp_dl_engine dell'ELF PS Play 3.0
class Downloader
{
  public:
    static const char *kDir() { return psplay::dp("/data/ps_play/downloads"); }

    // avvia il motore: carica la coda salvata e riprende i download interrotti
    void ensure()
    {
        if (!on_)
        {
            pp_dl_engine_init();
            on_ = true;
        }
    }

    int add(const std::string &name, const std::string &url)
    {
        ensure();
        const int id = pp_dl_add_ex(url.c_str(), kDir(), nullptr, name.c_str(), "APP", 1);
        if (id < 0)
            PPL_W("dl", "non accodato (coda piena o URL non valido): %s", redact_url(url).c_str());
        return id;
    }

    std::vector<DownloadItem> snapshot() const
    {
        std::vector<DownloadItem> v;
        if (!on_)
            return v;
        pp_dl_info info[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            DownloadItem it;
            it.name = info[i].label;
            it.url = info[i].url;
            it.dest = info[i].dest;
            it.done_bytes = info[i].have > 0 ? static_cast<std::uint64_t>(info[i].have) : 0;
            it.total_bytes = info[i].total > 0 ? static_cast<std::uint64_t>(info[i].total) : 0;
            switch (info[i].state)
            {
            case PP_DL_ACTIVE:
                it.state = 1;
                break;
            case PP_DL_DONE:
                it.state = 2;
                break;
            case PP_DL_ERROR:
            case PP_DL_CANCELED:
                it.state = -1;
                break;
            default: // in coda o in pausa
                it.state = 0;
                break;
            }
            it.error = info[i].err;
            it.info = info[i].source;
            v.push_back(std::move(it));
        }
        return v;
    }

    void clear_finished()
    {
        if (on_)
            pp_dl_clear_finished();
    }

  private:
    bool on_ = false;
};

} // namespace psplay
'''
d = d.replace('#include "psplay/paths.hpp"', '''#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
extern "C"
{
#include "ppcore/pp_dl_engine.h" // v7.13: motore di download dell'ELF
}''', 1)
io.open(D, 'w', encoding='utf-8').write(d)

# ------------------------------------------------------------------ psplay.cpp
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

rep('''#include "psplay/payload_hub.hpp"    // v7.12: Payload Hub dall'ELF''',
    '''#include "psplay/payload_hub.hpp"    // v7.12: Payload Hub dall'ELF
#include "vendor/ppbt/pp_bt_download.h"  // v7.13: client torrent dell'ELF (libtransmission)
extern "C"
{
#include "ppcore/pp_torrent_search.h" // v7.13: ricerca torrent dell'ELF
void ppcore_set_unzip_mode(int mode);
int ppcore_take_done_sound(void);
}''')

# ogni frame: motore download (eventi, suono), indipendente dalla pagina
rep('''        hub_tick(); // v7.12: download/invii/catalogo del Payload Hub, anche fuori pagina''',
    '''        hub_tick(); // v7.12: download/invii/catalogo del Payload Hub, anche fuori pagina
        dl_tick(feedback); // v7.13: motore download e torrent dell'ELF''')

# disegno
rep('''            case Page::downloads:
                draw_downloads(list);
                break;
            case Page::torrent:
                draw_torrent(list);
                break;''', '''            case Page::downloads:
                draw_dl_page(list); // v7.13
                break;
            case Page::torrent:
                draw_tr_page(list); // v7.13
                break;''')
# input
cut('''        case Page::downloads:
            intake_download_queue(); // raccoglie link aggiunti dal telefono''', '''        case Page::gallery:
            if (albums_.empty())''', '''        case Page::downloads:
            intake_download_queue(); // raccoglie link aggiunti dal telefono
            update_dl_page(input, feedback); // v7.13
            break;
''')
cut('''        case Page::torrent:
        {
            const int total = static_cast<int>(tor_results_.size()) +''', '''        case Page::bluetooth:
            // v6.8: device manager''', '''        case Page::torrent:
            update_tr_page(input, feedback); // v7.13
            break;
''')

# tastiera: ricerca (2), magnet (6), URL da scaricare (9)
cut('''        if (kbd_target_ == 6)
        {
            // magnet: avvio diretto nel motore torrent''', '''        if (kbd_target_ == 5)''', '''        if (kbd_target_ == 6)
        {
            // v7.13: magnet nel client torrent dell'ELF
            tr_start_magnet(q, feedback);
            return;
        }
        if (kbd_target_ == 9)
        {
            // v7.13: scarica un file da URL direttamente sulla console
            if (q.rfind("http://", 0) != 0 && q.rfind("https://", 0) != 0)
            {
                dl_note_ = "Scrivi un link http:// o https://";
                feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
                return;
            }
            downloader_.ensure();
            const int id = pp_dl_add_ex(q.c_str(), psplay::Downloader::kDir(), nullptr, q.substr(q.rfind('/') + 1).c_str(),
                                        "CONSOLE", 1);
            dl_note_ = id >= 0 ? "In coda: il link viene risolto se e' una pagina di hosting" : "Coda piena (12 download)";
            dl_dirty_ = true;
            feedback.play(id >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
            return;
        }
''')

# ricerca: pp_torrent_search dell'ELF su un thread
S = s.find('    void torrent_search(app::Feedback &feedback, const std::string &q)\n')
assert s.count('    void torrent_search(app::Feedback &feedback, const std::string &q)\n') == 1
E = s.find('\n    }\n', S) + len('\n    }\n')
s = s[:S] + r'''    void torrent_search(app::Feedback &feedback, const std::string &q)
    {
        // v7.13: pp_torrent_search dell'ELF su un thread (piu' provider, unione risultati)
        if (ts_busy_.exchange(true))
        {
            tr_note_ = "Ricerca gia' in corso...";
            feedback.play(audio::Cue::error, 0.7f, 0.0f, 0.7f);
            return;
        }
        tr_note_ = "Cerco \"" + q + "\"...";
        auto *arg = new std::string(q);
        if (!psplay::spawn_worker("torrent_search", &PsPlay::ts_worker, arg))
        {
            delete arg;
            ts_busy_.store(false);
            tr_note_ = "Impossibile avviare la ricerca";
            return;
        }
        feedback.play(audio::Cue::open, 0.8f);
    }

    static void *ts_worker(void *arg)
    {
        std::string *q = static_cast<std::string *>(arg);
        std::vector<pp_ts_result> res(PP_TS_MAX_RESULTS);
        const int n = pp_torrent_search(q->c_str(), res.data(), PP_TS_MAX_RESULTS);
        res.resize(static_cast<std::size_t>(std::max(0, n)));
        const bool netfail = pp_torrent_search_netfail() != 0;
        PPL_I("torrent", "ricerca: %d risultati%s", n, netfail ? " (nessun provider raggiungibile)" : "");
        ::pthread_mutex_lock(&ts_mx_);
        ts_res_ = std::move(res);
        ts_netfail_ = netfail;
        ts_ready_ = true;
        ::pthread_mutex_unlock(&ts_mx_);
        ts_busy_.store(false);
        delete q;
        return nullptr;
    }
''' + s[E:]

# ------------------------------------------------------------------ pagine
rep('''    // ================= v7.12: Payload Hub =================''', r'''    // ================= v7.13: download e torrent (motori dell'ELF) =================

    static std::string mb(long long b)
    {
        char t[32];
        if (b >= (1LL << 30))
            std::snprintf(t, sizeof(t), "%.2f GB", static_cast<double>(b) / (1LL << 30));
        else
            std::snprintf(t, sizeof(t), "%.1f MB", static_cast<double>(b) / (1 << 20));
        return t;
    }

    void dl_tick(app::Feedback &feedback)
    {
        if (!dl_started_)
        {
            dl_started_ = true;
            downloader_.ensure(); // la coda salvata riparte da sola
            ppcore_set_unzip_mode(dl_unzip_);
        }
        char msg[200];
        while (pp_dl_poll_event(msg, sizeof(msg)))
        {
            dl_note_ = msg;
            dl_dirty_ = true;
            PPL_I("dl", "%s", msg);
        }
        if (ppcore_take_done_sound())
            feedback.play(audio::Cue::open, 0.7f, 0.0f, 1.25f);
        // risultati della ricerca torrent
        ::pthread_mutex_lock(&ts_mx_);
        if (ts_ready_)
        {
            ts_ready_ = false;
            tr_results_ = ts_res_;
            tr_note_ = ts_netfail_ ? "Nessun provider di ricerca raggiungibile (rete o DNS)"
                                   : std::to_string(tr_results_.size()) + " risultati per \"" + tor_query_ + "\"";
            tr_dirty_ = true;
        }
        ::pthread_mutex_unlock(&ts_mx_);
        // aggiornamento periodico delle righe con avanzamento
        dl_refresh_ += fm_dt_;
        if (dl_refresh_ > 0.5f)
        {
            dl_refresh_ = 0.0f;
            if (page_ == Page::downloads)
                dl_dirty_ = true;
            if (page_ == Page::torrent)
                tr_dirty_ = true;
        }
    }

    static const char *bt_state(const pp_bt_dl_status &st)
    {
        if (st.paused)
            return "in pausa";
        switch (st.status)
        {
        case 1:
            return "in download";
        case 2:
            return "pronto da guardare";
        case 3:
            return "in riproduzione";
        case 4:
            return "completato";
        case 5:
            return "errore";
        default:
            return "metadati...";
        }
    }

    // righe dei torrent attivi (comuni alle due pagine): tag 1000 + slot
    void add_bt_rows(std::vector<ui::ListItem> &v)
    {
        int n = 0;
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st;
            if (pp_bt_dl_slot_status(sl, &st) != 0)
                continue;
            ++n;
            ui::ListItem it;
            it.title = st.name[0] ? st.name : "Torrent (metadati in arrivo)";
            char sub[200];
            std::snprintf(sub, sizeof(sub), "%s  \xC2\xB7  %d peer  \xC2\xB7  %.0f KB/s  \xC2\xB7  pronto dall'inizio %d%%%s%s",
                          bt_state(st), st.peers_connected, st.down_speed_kbps, st.ready_percent,
                          st.error_msg[0] ? "  \xC2\xB7  " : "", st.error_msg);
            it.subtitle = sub;
            it.value = std::to_string(st.progress) + "%";
            it.badge = st.paused ? "PAUSA" : st.status == 4 ? "FINITO" : st.status == 5 ? "ERRORE"
                                                             : st.ready_percent >= 2 ? "GUARDA" : "";
            it.tag = 1000 + sl;
            v.push_back(std::move(it));
        }
        if (n == 0)
        {
            ui::ListItem it;
            it.title = "Nessun torrent attivo (fino a 3 insieme)";
            it.header = true;
            v.push_back(std::move(it));
        }
    }

    void list_setup(ui::ListView &l)
    {
        l.set_bounds({kMargin, 268, 1824 - kMargin, 740});
        l.style.row_height = 76.0f;
        l.style.title_size = 23.0f;
        l.style.subtitle_size = 16.0f;
        l.style.highlight.kind = ui::HighlightKind::bar;
    }

    void list_theme(ui::ListView &l)
    {
        ui::Theme t = ui::default_theme();
        t.primary = t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.6f);
        l.style.theme = t;
    }

    void rebuild_keep(ui::ListView &l, std::vector<ui::ListItem> v)
    {
        // tiene il fuoco sulla stessa voce (tag) anche se l'elenco cambia
        const auto &old = l.items();
        const int f = l.focus();
        const int tag = f >= 0 && f < static_cast<int>(old.size()) ? old[static_cast<std::size_t>(f)].tag : -999;
        int nf = std::min(std::max(0, f), std::max(0, static_cast<int>(v.size()) - 1));
        for (std::size_t i = 0; i < v.size(); ++i)
            if (!v[i].header && v[i].tag == tag)
                nf = static_cast<int>(i);
        l.set_items(std::move(v));
        l.set_focus(nf, false);
    }

    void dl_rebuild()
    {
        dl_dirty_ = false;
        std::vector<ui::ListItem> v;
        pp_dl_info info[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
        {
            ui::ListItem h;
            h.title = "File  (" + std::to_string(n) + "/" + std::to_string(PP_DL_MAX_ITEMS) + ")";
            h.header = true;
            v.push_back(std::move(h));
        }
        static const char *kState[] = {"in coda", "in download", "in pausa", "completato", "errore", "annullato"};
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = info[i];
            ui::ListItem it;
            it.title = d.label[0] ? d.label : d.dest;
            std::string sub = kState[std::clamp(d.state, 0, 5)];
            sub += "  \xC2\xB7  " + mb(d.have) + (d.total > 0 ? " / " + mb(d.total) : "");
            if (d.state == PP_DL_ACTIVE)
            {
                char sp[32];
                std::snprintf(sp, sizeof(sp), "  \xC2\xB7  %.0f KB/s", d.kbps);
                sub += sp;
            }
            if (d.source[0])
                sub += std::string("  \xC2\xB7  ") + d.source;
            if (d.err[0])
                sub += std::string("  \xC2\xB7  ") + d.err;
            it.subtitle = sub;
            if (d.total > 0)
                it.value = std::to_string(static_cast<int>(100.0 * d.have / d.total)) + "%";
            it.badge = d.state == PP_DL_PAUSED ? "PAUSA" : d.state == PP_DL_DONE ? "FATTO"
                       : d.state == PP_DL_ERROR ? "ERRORE" : "";
            it.tag = d.id;
            v.push_back(std::move(it));
        }
        if (n == 0)
        {
            ui::ListItem it;
            it.title = "Nessun download. Quadrato: scarica da un link";
            it.header = true;
            v.push_back(std::move(it));
        }
        {
            ui::ListItem h;
            h.title = "Torrent";
            h.header = true;
            v.push_back(std::move(h));
        }
        add_bt_rows(v);
        rebuild_keep(dl_list_, std::move(v));
    }

    void tr_rebuild()
    {
        tr_dirty_ = false;
        std::vector<ui::ListItem> v;
        {
            ui::ListItem h;
            h.title = "Attivi";
            h.header = true;
            v.push_back(std::move(h));
        }
        add_bt_rows(v);
        if (!tr_results_.empty())
        {
            ui::ListItem h;
            h.title = "Risultati: " + tor_query_;
            h.header = true;
            v.push_back(std::move(h));
            for (std::size_t i = 0; i < tr_results_.size(); ++i)
            {
                const pp_ts_result &r = tr_results_[i];
                ui::ListItem it;
                it.title = r.name;
                char sub[96];
                std::snprintf(sub, sizeof(sub), "%s  \xC2\xB7  seed %d  \xC2\xB7  leech %d", r.size, r.seeds, r.leech);
                it.subtitle = sub;
                it.value = r.seeds > 0 ? std::to_string(r.seeds) + " seed" : "";
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        }
        if (!torrent_files_.empty())
        {
            ui::ListItem h;
            h.title = "File .torrent nella cartella downloads";
            h.header = true;
            v.push_back(std::move(h));
            for (std::size_t i = 0; i < torrent_files_.size(); ++i)
            {
                ui::ListItem it;
                it.title = torrent_files_[i].substr(torrent_files_[i].rfind('/') + 1);
                it.subtitle = torrent_files_[i];
                it.tag = 2000 + static_cast<int>(i);
                v.push_back(std::move(it));
            }
        }
        rebuild_keep(tr_list_, std::move(v));
    }

    void tr_start_magnet(const std::string &m, app::Feedback &feedback)
    {
        if (m.rfind("magnet:", 0) != 0)
        {
            tr_note_ = "Incolla un link magnet:";
            feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return;
        }
        const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::Downloader::kDir());
        tr_note_ = sl >= 0 ? "Torrent avviato: prima i metadati, poi il download in ordine (si puo' guardare presto)"
                           : "Non avviato: 3 torrent gia' attivi o magnet non valido";
        tr_dirty_ = dl_dirty_ = true;
        feedback.play(sl >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
    }

    // azioni su una riga torrent (tag 1000+slot), comuni alle due pagine
    bool bt_row_action(int tag, const InputFrame &input, bool activated, app::Feedback &feedback)
    {
        if (tag < 1000 || tag >= 1003)
            return false;
        const int sl = tag - 1000;
        pp_bt_dl_status st;
        if (pp_bt_dl_slot_status(sl, &st) != 0)
            return false;
        if (activated)
        {
            const char *path = pp_bt_dl_slot_stream_path(sl);
            if (!path || !path[0] || (st.ready_percent < 2 && st.status != 4))
            {
                tr_note_ = dl_note_ = "Non ancora pronto: serve l'inizio del file (sequenziale)";
                feedback.play(audio::Cue::error, 0.7f, 0.0f, 0.7f);
            }
            else if (video_.open(path))
            {
                if (context_.mixer && !context_.mixer->swap_stream(1, &video_.ring_))
                    context_.mixer->attach_stream(1, &video_.ring_);
                media_name_ = st.name;
                media_path_ = path;
                resume_checked_ = false;
                playing_ = true;
                play_time_ = 0.0f;
                sx_return_ = true;
                sx_return_page_ = page_;
                page_ = Page::video;
                apply_palette(false);
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
                tr_note_ = dl_note_ = "Non riproducibile: " + video_.error();
            return true;
        }
        if (input.is_pressed(Action::menu))
        {
            pp_bt_dl_slot_pause(sl, st.paused ? 0 : 1);
            tr_dirty_ = dl_dirty_ = true;
            feedback.play(audio::Cue::toggle, 0.8f);
            return true;
        }
        if (input.is_pressed(Action::north))
        {
            pp_bt_dl_slot_stop(sl);
            tr_note_ = dl_note_ = std::string("Torrent fermato: ") + st.name;
            tr_dirty_ = dl_dirty_ = true;
            feedback.play(audio::Cue::back, 0.8f);
            return true;
        }
        return false;
    }

    void update_dl_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (!dl_ui_)
        {
            dl_ui_ = true;
            list_setup(dl_list_);
            dl_dirty_ = true;
        }
        list_theme(dl_list_);
        dl_list_.update(fm_dt_);
        if (dl_dirty_)
            dl_rebuild();
        const bool activated = !input.is_pressed(Action::back) && dl_list_.handle(input, feedback) == ui::Event::activated;
        const auto &items = dl_list_.items();
        const int f = dl_list_.focus();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) && !items[static_cast<std::size_t>(f)].header
                            ? items[static_cast<std::size_t>(f)].tag
                            : -1;
        if (input.is_pressed(Action::west))
        {
            kbd_open(9, feedback);
            return;
        }
        if (bt_row_action(tag, input, activated, feedback))
            return;
        if (input.is_pressed(Action::menu))
        {
            pp_dl_clear_finished();
            dl_note_ = "Completati e falliti tolti dall'elenco";
            dl_dirty_ = true;
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        if (tag < 0 || tag >= 1000)
            return;
        pp_dl_info info[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
        const pp_dl_info *d = nullptr;
        for (int i = 0; i < n; ++i)
            if (info[i].id == tag)
                d = &info[i];
        if (!d)
            return;
        if (activated)
        {
            if (d->state == PP_DL_ACTIVE || d->state == PP_DL_QUEUED)
                pp_dl_pause(d->id);
            else if (d->state == PP_DL_PAUSED || d->state == PP_DL_ERROR)
                pp_dl_resume(d->id); // riprende da dove era (HTTP Range)
            dl_dirty_ = true;
            feedback.play(audio::Cue::toggle, 0.8f);
        }
        if (input.is_pressed(Action::north))
        {
            if (d->state == PP_DL_DONE || d->state == PP_DL_ERROR || d->state == PP_DL_CANCELED)
                pp_dl_remove(d->id); // dall'elenco; il file completato resta
            else
            {
                pp_dl_cancel(d->id); // ferma ed elimina il file parziale
                dl_note_ = std::string("Annullato: ") + d->label;
            }
            dl_dirty_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }
    }

    void update_tr_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (!tr_ui_)
        {
            tr_ui_ = true;
            list_setup(tr_list_);
            scan_torrent_dir();
            tr_dirty_ = true;
        }
        list_theme(tr_list_);
        tr_list_.update(fm_dt_);
        if (tr_dirty_)
            tr_rebuild();
        const bool activated = !input.is_pressed(Action::back) && tr_list_.handle(input, feedback) == ui::Event::activated;
        const auto &items = tr_list_.items();
        const int f = tr_list_.focus();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) && !items[static_cast<std::size_t>(f)].header
                            ? items[static_cast<std::size_t>(f)].tag
                            : -1;
        if (input.is_pressed(Action::west))
        {
            kbd_open(2, feedback);
            return;
        }
        if (bt_row_action(tag, input, activated, feedback))
            return;
        if (input.is_pressed(Action::north))
        {
            kbd_open(6, feedback); // incolla un magnet
            return;
        }
        if (!activated)
            return;
        if (tag >= 0 && tag < static_cast<int>(tr_results_.size()))
            tr_start_magnet(tr_results_[static_cast<std::size_t>(tag)].magnet, feedback);
        else if (tag >= 2000 && tag - 2000 < static_cast<int>(torrent_files_.size()))
        {
            const int sl = pp_bt_dl_start_torrent_file(torrent_files_[static_cast<std::size_t>(tag - 2000)].c_str(),
                                                       psplay::Downloader::kDir());
            tr_note_ = sl >= 0 ? "Torrent avviato" : "Non avviato: 3 torrent gia' attivi o file non valido";
            tr_dirty_ = true;
            feedback.play(sl >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
        }
    }

    void tr_hints_common(std::vector<ui::Hint> &h, int tag) const
    {
        using B = ui::Button;
        if (tag >= 1000 && tag < 1003)
        {
            h.push_back({B::cross, "Guarda", B::none});
            h.push_back({B::options, "Pausa / riprendi", B::none});
            h.push_back({B::triangle, "Ferma", B::none});
        }
    }

    void dl_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        const auto &items = dl_list_.items();
        const int f = dl_list_.focus();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) ? items[static_cast<std::size_t>(f)].tag : -1;
        if (tag >= 1000)
            tr_hints_common(h, tag);
        else if (tag >= 0)
        {
            h.push_back({B::cross, "Pausa / riprendi", B::none});
            h.push_back({B::triangle, "Annulla / togli", B::none});
        }
        h.push_back({B::square, "Scarica da link", B::none});
        if (tag < 1000)
            h.push_back({B::options, "Togli completati", B::none});
        h.push_back({B::circle, "Indietro", B::none});
        status = dl_note_;
        (void)status_col;
    }

    void tr_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        const auto &items = tr_list_.items();
        const int f = tr_list_.focus();
        const int tag = f >= 0 && f < static_cast<int>(items.size()) ? items[static_cast<std::size_t>(f)].tag : -1;
        if (tag >= 1000 && tag < 1003)
            tr_hints_common(h, tag);
        else
        {
            h.push_back({B::cross, "Scarica", B::none});
            h.push_back({B::triangle, "Incolla magnet", B::none});
        }
        h.push_back({B::square, "Cerca", B::none});
        h.push_back({B::circle, "Indietro", B::none});
        status = tr_note_;
        if (ts_busy_.load())
            status_col = Color::rgb(0xf5b041);
    }

    void draw_dl_page(gfx::DrawList &list) const
    {
        ui::Canvas canvas{list, context_.fonts, 0, clock_};
        dl_list_.draw(canvas);
        draw_header_band(list);
        page_header(list, "Tools", "Download");
        ui::text(list, context_.fonts.regular,
                 "File in /data/ps_play/downloads  \xC2\xB7  la coda riparte da sola al riavvio  \xC2\xB7  "
                 "chiavi debrid in config/realdebrid.key o torbox.key",
                 48, 232, 18, kWhite.with_alpha(0.5f));
    }

    void draw_tr_page(gfx::DrawList &list) const
    {
        ui::Canvas canvas{list, context_.fonts, 0, clock_};
        tr_list_.draw(canvas);
        draw_header_band(list);
        page_header(list, "Media", "Torrent");
        ui::text(list, context_.fonts.regular,
                 "libtransmission 3.00: DHT, PEX, tracker, magnet  \xC2\xB7  download in ordine: "
                 "si guarda mentre scarica  \xC2\xB7  file in /data/ps_play/downloads",
                 48, 232, 18, kWhite.with_alpha(0.5f));
    }

    // ================= v7.12: Payload Hub =================''')

rep('''        case Page::payloads:
        case Page::sender:
            hub_hints(h, status, status_col);
            return;''', '''        case Page::payloads:
        case Page::sender:
            hub_hints(h, status, status_col);
            return;
        case Page::downloads:
            dl_hints(h, status, status_col);
            return;
        case Page::torrent:
            tr_hints(h, status, status_col);
            return;''')

rep('''    // v7.12: Payload Hub
    psplay::PayloadHub ph_;''', '''    // v7.13: download e torrent dell'ELF
    ui::ListView dl_list_, tr_list_;
    bool dl_started_ = false, dl_ui_ = false, tr_ui_ = false, dl_dirty_ = true, tr_dirty_ = true;
    int dl_unzip_ = 1; // estrai gli archivi scaricati e conserva l'originale
    float dl_refresh_ = 0.0f;
    std::string dl_note_, tr_note_;
    std::vector<pp_ts_result> tr_results_;
    static inline pthread_mutex_t ts_mx_ = PTHREAD_MUTEX_INITIALIZER;
    static inline std::vector<pp_ts_result> ts_res_;
    static inline bool ts_ready_ = false, ts_netfail_ = false;
    static inline std::atomic<bool> ts_busy_{false};
    // v7.12: Payload Hub
    psplay::PayloadHub ph_;''')

io.open(P, 'w', encoding='utf-8').write(s)

V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.012"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.012"', '"contentVersion": "01.007.013"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.12");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.12");',
                                                   'psplay::log::init("PS Play Native GL v7.13");'))
print('patch_v713_c: ok')
