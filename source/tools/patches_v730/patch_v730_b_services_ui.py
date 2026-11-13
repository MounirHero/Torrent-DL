# v7.30: servizi Jellyfin, Emby, Xtream, Kodi - accesso e navigazione nell'app; Nuvio
# Prima: configurazione solo da file di testo, solo verifica del login/nomi delle librerie,
# nessuna navigazione ne' riproduzione; la pagina "catalogo" era un segnaposto con 12 riquadri.
#  - src/psplay/media_servers.hpp: client in background (login, elenco nodi), account salvati
#    in /data/ps_play/services/<servizio>.cfg; importati da svc_accounts.txt se presenti
#  - accesso: indirizzo, utente, password (tastiera, partendo dal valore attuale) + Accedi
#  - navigazione: lista con locandine, percorso in alto; Croce apre/riproduce, Cerchio indietro
#    (cartelle gia' viste ripristinate subito), Triangolo account; dal player si torna qui
#  - Nuvio non ha un server: usa gli addon Stremio -> apre il catalogo Stremio (detto a schermo)
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'media_servers.hpp'), os.path.join(ROOT, 'src/psplay/media_servers.hpp'))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "ppcore/ppcore_webui_glue.hpp"
''', '''#include "ppcore/ppcore_webui_glue.hpp"
#include "psplay/media_servers.hpp" // v7.30
''')

# tastiera con testo iniziale
s = rep(s, '''    void kbd_open(int target, app::Feedback &feedback)
    {
        kbd_target_ = target;
        kbd_text_.clear();''', '''    void kbd_open(int target, app::Feedback &feedback, const std::string &initial = std::string())
    {
        kbd_target_ = target;
        kbd_text_ = initial; // v7.30: si puo' partire dal valore attuale''')
s = rep(s, '''            const int rc = pp_ime_open(T("PS Play", "PS Play"), "", 128, 0);''',
        '''            const int rc = pp_ime_open(T("PS Play", "PS Play"), initial.c_str(), 128, 0);''')
s = rep(s, '''        const std::string q = kbd_text_;''', '''        const std::string q = kbd_text_;
        if (kbd_target_ >= 30 && kbd_target_ <= 32) // v7.30: campi dell'accesso ai servizi
        {
            (kbd_target_ == 30 ? ms_acct_.url : kbd_target_ == 31 ? ms_acct_.user : ms_acct_.pass) = q;
            feedback.play(audio::Cue::select, 0.8f);
            return;
        }''')

# apertura del catalogo
s = rep(s, '''        page_ = Page::catalog;
        page_accent_ = s.accent;
        apply_palette(false);
        feedback.play(audio::Cue::open);
    }''', '''        if (std::strcmp(s.kind, "nuvio") == 0) // v7.30: Nuvio = addon Stremio
        {
            page_ = Page::stremio;
            page_accent_ = s.accent;
            apply_palette(false);
            stream_detail_ = false;
            if (!sx_init_)
                sx_init();
            store_note_ = T("Nuvio has no server to log into: it uses Stremio addons, shown here",
                            "Nuvio non ha un server a cui accedere: usa gli addon Stremio, mostrati qui");
            feedback.play(audio::Cue::open);
            return;
        }
        page_ = Page::catalog;
        page_accent_ = s.accent;
        apply_palette(false);
        ms_open(s.kind, s.name); // v7.30
        feedback.play(audio::Cue::open);
    }

    // ---------------- v7.30: media server (Jellyfin, Emby, Xtream, Kodi) ----------------
    void ms_open(const std::string &kind, const std::string &name)
    {
        ms_name_ = name;
        ms_stack_.clear();
        ms_hist_.clear();
        ms_items_.clear();
        ms_note_.clear();
        if (!ms_ui_)
        {
            ms_ui_ = true;
            list_setup(ms_list_);
            ms_list_.set_bounds({kMargin, 300, 1824 - kMargin, 690});
            ms_list_.style.row_height = 96.0f;
            ms_list_.style.leading_width = 70.0f;
            ms_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                if (it.tag < 0 || it.tag >= static_cast<int>(ms_items_.size()))
                    return;
                const psplay::ms::Item &m = ms_items_[static_cast<std::size_t>(it.tag)];
                const gfx::Rect r{row.x + 12, row.y + 8, 54, row.h - 16};
                const std::uint32_t tex = m.image.empty() ? 0 : psplay::CoverCache::get().texture(m.image);
                if (tex)
                    c.list.image(tex, r, gfx::kFullUv, kWhite, 6.0f);
                else
                    c.list.rounded_rect(r, 6, m.folder ? page_accent_.with_alpha(0.35f) : kWhite.with_alpha(0.08f));
            };
        }
        if (!psplay::ms::load_account(kind, ms_acct_))
        {
            // vecchio formato: svc_accounts.txt  kind=url|user|pass
            ms_acct_.kind = kind;
            const std::string old = cfg_read(psplay::dp("/data/ps_play/svc_accounts.txt"), kind.c_str());
            std::vector<std::string> f;
            std::size_t at = 0;
            while (!old.empty())
            {
                const std::size_t sep = old.find('|', at);
                f.push_back(old.substr(at, sep == std::string::npos ? std::string::npos : sep - at));
                if (sep == std::string::npos)
                    break;
                at = sep + 1;
            }
            if (f.size() >= 1)
                ms_acct_.url = f[0];
            if (f.size() >= 2)
                ms_acct_.user = f[1];
            if (f.size() >= 3)
                ms_acct_.pass = f[2];
            if (ms_acct_.url.empty())
                ms_acct_.url = cfg_read(psplay::dp("/data/ps_play/services.cfg"), ("url_" + kind).c_str());
        }
        ms_form_ = ms_acct_.token.empty();
        ms_form_sel_ = ms_acct_.url.empty() ? 0 : 3;
        if (!ms_form_)
            ms_load("", ms_name_);
    }
    void ms_load(const std::string &node, const std::string &title)
    {
        ms_stack_.push_back({node, title});
        ms_loading_ = true;
        ms_note_ = T("Loading...", "Caricamento...");
        ms_client_.list(ms_acct_, node, ++ms_gen_);
    }
    void ms_set_items(std::vector<psplay::ms::Item> items)
    {
        ms_items_ = std::move(items);
        std::vector<ui::ListItem> v;
        for (std::size_t i = 0; i < ms_items_.size(); ++i)
        {
            const psplay::ms::Item &m = ms_items_[i];
            ui::ListItem it;
            it.title = m.title;
            it.subtitle = m.sub;
            it.chevron = m.folder;
            if (!m.folder)
                it.badge = "PLAY";
            it.tag = static_cast<int>(i);
            v.push_back(std::move(it));
        }
        ms_list_.set_items(std::move(v));
        ms_list_.set_focus(0, true);
    }
    void ms_poll()
    {
        psplay::ms::Result r;
        while (ms_client_.take(r))
        {
            if (r.gen != ms_gen_)
                continue;
            ms_loading_ = false;
            if (r.kind == 1)
            {
                if (r.ok)
                {
                    ms_acct_ = r.acct;
                    psplay::ms::save_account(ms_acct_);
                    ms_form_ = false;
                    ms_note_.clear();
                    ms_load("", ms_name_);
                }
                else
                    ms_note_ = T("Login failed: ", "Accesso non riuscito: ") + r.err;
            }
            else if (r.ok)
            {
                ms_note_ = r.items.empty() ? T("Nothing here", "Nessun contenuto") : "";
                ms_set_items(std::move(r.items));
            }
            else
            {
                ms_note_ = T("Error: ", "Errore: ") + r.err;
                if (r.err.find("sessione") != std::string::npos) // token scaduto: di nuovo l'accesso
                {
                    ms_acct_.token.clear();
                    ms_form_ = true;
                    ms_form_sel_ = 3;
                }
                if (!ms_stack_.empty())
                    ms_stack_.pop_back();
            }
        }
    }
    void ms_play(const psplay::ms::Item &m, app::Feedback &feedback)
    {
        PPL_I("services", "riproduco '%s' da %s", m.title.c_str(), ms_acct_.kind.c_str());
        if (!video_.open(m.play))
        {
            ms_note_ = T("Not playable: ", "Non riproducibile: ") + video_.error();
            feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return;
        }
        if (context_.mixer && !context_.mixer->swap_stream(1, &video_.ring_))
            context_.mixer->attach_stream(1, &video_.ring_);
        if (context_.mixer)
            context_.mixer->set_stream_gain(1, vol_, 0.05f);
        media_name_ = m.title + (m.sub.empty() ? "" : "  " + m.sub);
        media_path_ = ms_acct_.kind + ":" + m.id; // ripresa per titolo
        resume_checked_ = false;
        playing_ = true;
        play_time_ = 0.0f;
        osd_t_ = 0.0f;
        sx_return_ = true;
        sx_return_page_ = Page::catalog;
        page_ = Page::video;
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);
    }
    void ms_update(const InputFrame &input, app::Feedback &feedback)
    {
        ms_poll();
        if (ms_form_)
        {
            if (input.nav == Direction::up && ms_form_sel_ > 0)
            {
                --ms_form_sel_;
                feedback.play(audio::Cue::focus, 0.8f);
            }
            if (input.nav == Direction::down && ms_form_sel_ < 3)
            {
                ++ms_form_sel_;
                feedback.play(audio::Cue::focus, 0.8f);
            }
            if (input.is_pressed(Action::confirm))
            {
                if (ms_form_sel_ < 3)
                    kbd_open(30 + ms_form_sel_, feedback,
                             ms_form_sel_ == 0 ? ms_acct_.url : ms_form_sel_ == 1 ? ms_acct_.user : ms_acct_.pass);
                else if (ms_acct_.url.empty())
                {
                    ms_note_ = T("Enter the server address first", "Inserisci prima l'indirizzo del server");
                    feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
                }
                else if (!ms_loading_)
                {
                    ms_loading_ = true;
                    ms_note_ = T("Logging in...", "Accesso in corso...");
                    ms_client_.login(ms_acct_, ++ms_gen_);
                    feedback.play(audio::Cue::select, 0.8f);
                }
            }
            return;
        }
        list_theme(ms_list_);
        ms_list_.update(1.0f / 60.0f);
        if (input.is_pressed(Action::north)) // account: modifica / nuovo accesso
        {
            ms_form_ = true;
            ms_form_sel_ = 0;
            ms_note_ = T("Edit the account, then Log in. Logging in again replaces the saved one.",
                         "Modifica l'account, poi Accedi. Il nuovo accesso sostituisce quello salvato.");
            feedback.play(audio::Cue::modal_open, 0.8f);
            return;
        }
        if (input.is_pressed(Action::back) && ms_stack_.size() > 1)
        {
            page_ate_back_ = true;
            ms_stack_.pop_back();
            ++ms_gen_; // ignora un caricamento in corso
            ms_loading_ = false;
            ms_note_.clear();
            if (!ms_hist_.empty())
            {
                ms_set_items(std::move(ms_hist_.back()));
                ms_hist_.pop_back();
            }
            feedback.play(audio::Cue::back, 0.8f);
            return;
        }
        if (!input.is_pressed(Action::back) && ms_list_.handle(input, feedback) == ui::Event::activated && !ms_loading_)
        {
            const int f = ms_list_.focus();
            if (f >= 0 && f < static_cast<int>(ms_items_.size()))
            {
                const psplay::ms::Item m = ms_items_[static_cast<std::size_t>(f)];
                if (m.folder)
                {
                    ms_hist_.push_back(ms_items_);
                    ms_load(m.id, m.title);
                }
                else
                    ms_play(m, feedback);
            }
        }
    }
    void draw_ms(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        page_header(list, T("Services", "Servizi"), ms_name_.c_str());
        if (ms_form_)
        {
            const Rect card{kMargin, 290, 1100, 560};
            list.rounded_rect(card, 22, Color::rgb(0x0d1220, 0.94f));
            list.bordered_rect(card, 22, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
            ui::text(list, fonts.semibold, T("Account", "Account"), card.x + 40, card.y + 56, 30, kWhite);
            const char *hint = ms_acct_.kind == "xtream" ? T("Xtream Codes panel address, e.g. http://server:8080",
                                                              "Indirizzo del pannello Xtream Codes, es. http://server:8080")
                               : ms_acct_.kind == "kodi" ? T("Kodi web server (Settings > Services > Control), e.g. 192.168.1.20:8080",
                                                             "Server web di Kodi (Impostazioni > Servizi > Controllo), es. 192.168.1.20:8080")
                                                         : T("Server address, e.g. http://192.168.1.10:8096",
                                                             "Indirizzo del server, es. http://192.168.1.10:8096");
            ui::text(list, fonts.regular, hint, card.x + 40, card.y + 92, 19, kWhite.with_alpha(0.55f));
            const char *labels[3] = {T("Server", "Server"), T("Username", "Utente"), T("Password", "Password")};
            for (int i = 0; i < 4; ++i)
            {
                const Rect row{card.x + 40, card.y + 120 + i * 92.0f, card.w - 80, 72};
                const bool sel = i == ms_form_sel_;
                if (i == 3)
                {
                    const Rect b{row.x, row.y + 10, 360, 64};
                    list.rounded_rect(b, 32, sel ? page_accent_ : kWhite.with_alpha(0.12f));
                    ui::text(list, fonts.semibold, ms_loading_ ? T("Logging in...", "Accesso...") : T("Log in", "Accedi"),
                             b.cx(), b.cy() + 10, 26, sel ? Color::rgb(0x0b0d16) : kWhite, gfx::Align::center);
                    continue;
                }
                list.rounded_rect(row, 14, sel ? page_accent_.with_alpha(0.2f) : kWhite.with_alpha(0.06f));
                if (sel)
                    list.bordered_rect(row, 14, Color::rgb(0x000000, 0.0f), 2, page_accent_);
                ui::text(list, fonts.regular, labels[i], row.x + 24, row.y + 44, 20, kWhite.with_alpha(0.6f));
                std::string v = i == 0 ? ms_acct_.url : i == 1 ? ms_acct_.user : std::string(ms_acct_.pass.size(), '*');
                if (v.empty())
                    v = T("(Cross to type)", "(Croce per scrivere)");
                ui::text(list, fonts.semibold, v.c_str(), row.x + 220, row.y + 45, 22, kWhite);
            }
            if (!ms_note_.empty())
                ui::text(list, fonts.regular, ms_note_.c_str(), card.x + 40, card.y + card.h + 50, 21, page_accent_);
            ui::text(list, fonts.regular,
                     T("The account is saved on the console (/data/ps_play/services)",
                       "L'account resta salvato sulla console (/data/ps_play/services)"),
                     card.x + 40, card.y + card.h + 84, 18, kWhite.with_alpha(0.4f));
            return;
        }
        std::string path;
        for (const auto &p : ms_stack_)
            path += (path.empty() ? "" : "  \\xE2\\x80\\xBA  ") + p.second;
        ui::text(list, fonts.semibold, path.c_str(), kMargin, 268, 22, kWhite.with_alpha(0.8f));
        ui::Canvas canvas{list, fonts, 0, clock_};
        ms_list_.draw(canvas);
        ui::text(list, fonts.regular,
                 !ms_note_.empty() ? ms_note_.c_str()
                                   : T("Cross: open/play  \\xC2\\xB7  Circle: back  \\xC2\\xB7  Triangle: account",
                                       "Croce: apri/riproduci  \\xC2\\xB7  Cerchio: indietro  \\xC2\\xB7  Triangolo: account"),
                 kMargin, 1018, 20, ms_note_.empty() ? kWhite.with_alpha(0.5f) : page_accent_);
    }''')

# instradamento input e disegno
s = rep(s, '''        case Page::catalog:
            update_list_nav(input, feedback, 12, grid_sel_, 4);
            if (input.is_pressed(Action::west))
                ping_service(feedback);
            break;''', '''        case Page::catalog:
            ms_update(input, feedback); // v7.30
            break;''')
s = rep(s, '''            case Page::catalog:
                draw_catalog(list);
                break;''', '''            case Page::catalog:
                draw_ms(list); // v7.30
                break;''')
# membri
s = rep(s, '''    bool notif_open_ = false;''', '''    bool notif_open_ = false;
    // v7.30: media server
    psplay::ms::Client ms_client_;
    psplay::ms::Account ms_acct_;
    std::string ms_name_, ms_note_;
    std::vector<std::pair<std::string, std::string>> ms_stack_; // nodo, titolo
    std::vector<std::vector<psplay::ms::Item>> ms_hist_;
    std::vector<psplay::ms::Item> ms_items_;
    mutable ui::ListView ms_list_;
    int ms_gen_ = 0, ms_form_sel_ = 0;
    bool ms_form_ = false, ms_loading_ = false, ms_ui_ = false;''')
save('src/concepts/psplay.cpp', s)
print('patch_v730_b_services_ui: ok')
