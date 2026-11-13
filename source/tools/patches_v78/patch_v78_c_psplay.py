# v7.8 - diagnostica completa in psplay.cpp + fix gallery + fix root dati
import io, re
p = '/mnt/agents/work/bbr/ps5-homebrew-ui/src/concepts/psplay.cpp'
s = io.open(p, encoding='utf-8').read()

def rep(old, new, n=1):
    global s
    c = s.count(old)
    assert c == n, (old[:70], c)
    s = s.replace(old, new)

# ---------- include
rep('#include "psplay/log.hpp"\n', '#include "psplay/log.hpp"\n#include "psplay/plog.hpp"\n')

# ---------- tabella pagine generata dall'enum (mai disallineata)
m = re.search(r'enum class Page : std::uint8_t\n\{\n(.*?)\n\};', s, re.S)
pages = [l.strip().split(',')[0].split('//')[0].strip() for l in m.group(1).split('\n')]
pages = [x for x in pages if x]
ELF = {
 'home':'SCREEN_MAIN_MENU','files':'SCREEN_USB_BROWSER, SCREEN_WEB_MEDIA',
 'games':'SCREEN_APP_PAGES','gamedetail':'SCREEN_APP_PAGES (dettaglio)',
 'shop':'SCREEN_SHOP, SCREEN_STORE','shopitem':'SCREEN_SHOP (dettaglio)',
 'streaming':'SCREEN_STREAMING_HOME','settings':'SCREEN_SETTINGS, SCREEN_APPEARANCE, SCREEN_WALLPICK',
 'webpanel':'pp_webui (QR)','services':'SCREEN_SERVICES','catalog':'SCREEN_STREAMING_CATALOG',
 'downloads':'SCREEN_DOWNLOADS','torrent':'SCREEN_TORRENT_RESULTS, SCREEN_TORRENT_DOWNLOAD, SCREEN_TORRMGR, SCREEN_MAGNET',
 'bluetooth':'SCREEN_BLUETOOTH','iptv':'SCREEN_IPTV, SCREEN_IPTV_CHANNELS, SCREEN_IPTV_M3U, SCREEN_IPTV_XTREAM',
 'pkg':'SCREEN_PKG_BROWSER, SCREEN_PKG_INSTALL','payloads':'SCREEN_PAYLOAD_MANAGER, SCREEN_PAYLOAD_AUTOLOADER',
 'sender':'SCREEN_PAYLOAD_MANAGER (invio)','stremio':'SCREEN_STREAMING_ADDONS, SCREEN_STREAMING_DETAIL, SCREEN_STREAMING_STREAMS',
 'gallery':'SCREEN_GALLERY, SCREEN_IMGVIEW','music':'SCREEN_MUSIC',
 'emulators':'SCREEN_EMULATORS, SCREEN_EMULATOR_SELECT, SCREEN_EMULATOR_BROWSER',
 'player':'SCREEN_PLAYER (foto/audio)','video':'SCREEN_PLAYER, SCREEN_MEDIA_INFO, SCREEN_RESUME_PROMPT, SCREEN_PLAYBACK_FINISHED',
 'recenti':'SCREEN_RECENT_FILES','dlna':'SCREEN_DLNA_HUB, SCREEN_DLNA_SERVERS, SCREEN_DLNA_BROWSE, SCREEN_CAST_DEVICES, SCREEN_DMR',
 'profiles':'SCREEN_PROFILE_SELECT','saves':'emu/savedata','cheats':'cheats HEN','trophies':'(non nell ELF)',
 'about':'SCREEN_ABOUT_SUPPORT','devtools':'SCREEN_DEVELOPER_TOOLS','stub':'(pagina segnaposto)',
 'browser':'SCREEN_WEB_BROWSER, SCREEN_URL_ENTRY, SCREEN_BRPICK','wizard':'(primo avvio)',
 'emuplay':'SCREEN_EMULATOR_PLAYING',
}
for pg in pages:
    assert pg in ELF, pg
names = ', '.join('"%s"' % x for x in pages)
elfs = ',\n        '.join('"%s"' % ELF[x] for x in pages)
table = '''
// v7.8: nomi pagina e schermate ELF equivalenti, generati dall'enum Page.
constexpr const char *kPageNames[] = {%s};
constexpr const char *kPageElf[] = {
        %s};
static_assert(sizeof(kPageNames) / sizeof(kPageNames[0]) == %d, "kPageNames fuori sync con Page");
inline const char *page_name(Page pg)
{
    const auto i = static_cast<std::size_t>(pg);
    return i < sizeof(kPageNames) / sizeof(kPageNames[0]) ? kPageNames[i] : "?";
}
inline const char *page_elf(Page pg)
{
    const auto i = static_cast<std::size_t>(pg);
    return i < sizeof(kPageElf) / sizeof(kPageElf[0]) ? kPageElf[i] : "?";
}
''' % (names, elfs, len(pages))
rep('enum class FilesMode : std::uint8_t\n', table + '\nenum class FilesMode : std::uint8_t\n')

# ---------- costruttore: logger per primo, crash handler nuovo
rep('''        ::signal(SIGPIPE, SIG_IGN);
''', '''        ::signal(SIGPIPE, SIG_IGN);
        // v7.8: log diagnostico attivo PRIMA del jailbreak (righe tenute in RAM
        // e scritte su file appena la root dati e' nota)
        psplay::log::init("PS Play Native GL v7.8");
''')
i0 = s.index('        // v6.3: crash logging')
end_anchor = '''                g_text_base = reinterpret_cast<std::uint64_t>(di.dli_fbase);
        }
'''
i1 = s.index(end_anchor, i0) + len(end_anchor)
assert i1 - i0 < 1500
s = s[:i0] + '''        // v7.8: crash handler async-signal-safe -> logs/crash_last.log con
        // registri, backtrace, breadcrumb, contesto e ultime righe di log
        psplay::log::install_crash_handler();
''' + s[i1:]

rep('''        psplay::init_data_root();
        psplay::plog("boot", "PS Play Native GL v7.7 avviato, root=" + psplay::data_root());''',
'''        psplay::init_data_root();
        psplay::log::set_root(psplay::data_root());
        psplay::log::start_watchdog(2500);
        PPL_I("jb", "jailbreak all'avvio: fase %d (%s) | root dati %s", jb_phase_.load(),
              psplay::g_root ? "root" : "sandbox", psplay::data_root().c_str());
        if (psplay::data_root() != "/data/ps_play")
            PPL_W("jb", "app nel sandbox (%s): cataloghi/IPTV/ROM di /data/ps_play non "
                        "visibili finche' il jailbreak in background non riesce",
                  psplay::data_root().c_str());
        psplay::plog("boot", "PS Play Native GL v7.8 avviato, root=" + psplay::data_root());''')

# ---------- worker con nome
s, nw = re.subn(r'psplay::spawn_worker\(\s*&PsPlay::(\w+)', r'psplay::spawn_worker("\1", &PsPlay::\1', s)
assert nw >= 15, nw
print('worker nominati:', nw)

# ---------- update(): diagnostica per frame
rep('''        const InputFrame input = merge_pad(input_raw);
        poll_player_cmd();''', '''        const InputFrame input = merge_pad(input_raw);
        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker
        poll_player_cmd();''')

diag = r'''
    // ================= v7.8: diagnostica =================
    static const char *action_label(int bit)
    {
        static const char *const k[] = {"SU", "GIU", "SX", "DX", "CONFERMA", "INDIETRO",
                                        "TRIANGOLO", "QUADRATO", "L1", "R1", "L2", "R2",
                                        "OPTIONS", "TOUCHPAD", "L3", "R3"};
        return bit >= 0 && bit < 16 ? k[bit] : "?";
    }

    std::string safe_tile_name() const
    {
        if (tabs_.empty())
            return "-";
        const Tab &tab = tabs_[static_cast<std::size_t>(tab_) % tabs_.size()];
        if (tab.tiles.empty() || tab.column < 0 ||
            tab.column >= static_cast<int>(tab.tiles.size()))
            return "-";
        return tab.tiles[static_cast<std::size_t>(tab.column)].name;
    }

    void diag_frame(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        psplay::log::heartbeat();
        if (diag_banner_t_ > 0.0f)
            diag_banner_t_ = std::max(0.0f, diag_banner_t_ - dt);

        // root dati: appena il jailbreak in background riesce passa a /data/ps_play
        if (psplay::g_root && psplay::data_root() != "/data/ps_play" && ++root_check_ >= 120)
        {
            root_check_ = 0;
            if (psplay::refresh_data_root())
            {
                psplay::log::set_root(psplay::data_root());
                PPL_W("jb", "root dati -> %s dopo jailbreak in background: ricarico cataloghi, "
                            "payload e servizi", psplay::data_root().c_str());
                load_shop_catalogs();
                load_payload_store();
                load_services();
                diag_banner_ = "Jailbreak OK: dati da /data/ps_play";
                diag_banner_t_ = 4.0f;
            }
            else if (!root_warned_)
            {
                root_warned_ = true;
                PPL_W("jb", "jailbreak riuscito ma /data/ps_play non scrivibile: resto su %s",
                      psplay::data_root().c_str());
            }
        }

        // cambio pagina (rileva anche le assegnazioni dirette a page_)
        if (page_ != logged_page_)
        {
            const std::uint64_t now = psplay::log::now_ms();
            const std::string tile = safe_tile_name();
            PPL_I("ui", "pagina %s -> %s | tile '%s' | %llu ms sulla precedente | ELF: %s",
                  page_name(logged_page_), page_name(page_), tile.c_str(),
                  static_cast<unsigned long long>(page_enter_ms_ ? now - page_enter_ms_ : 0),
                  page_elf(page_));
            psplay::log::set_ctx(psplay::log::Ctx::page, page_name(page_));
            psplay::crumb(std::string("page:") + page_name(page_));
            if (page_ == Page::stub)
                PPL_W("porting", "FUNZIONE NON PORTATA: '%s' (%s) apre una pagina segnaposto",
                      stub_title_.c_str(), stub_tagline_.c_str());
            logged_page_ = page_;
            page_enter_ms_ = now;
        }

        // tasti premuti: chi legge il log sa cosa ha fatto l'utente prima del bug
        if (input.pressed)
        {
            std::string keys;
            for (int b = 0; b < 16; ++b)
                if (input.pressed & (1u << b))
                {
                    if (!keys.empty())
                        keys += '+';
                    keys += action_label(b);
                }
            const std::string act = keys + " @" + page_name(page_);
            psplay::log::set_ctx(psplay::log::Ctx::action, act);
            PPL_D("input", "%s", act.c_str());
        }

        // L3+R3 insieme (ovunque tranne nell'emulatore): MARKER nel log
        if (page_ != Page::emuplay && input.is_held(Action::l3) && input.is_held(Action::r3) &&
            (input.is_pressed(Action::l3) || input.is_pressed(Action::r3)))
        {
            const int n = psplay::log::marker("L3+R3 dall'utente");
            diag_banner_ = "MARKER #" + std::to_string(n) + " salvato nel log";
            diag_banner_t_ = 2.5f;
            feedback.play(audio::Cue::open, 0.8f);
        }

        // viewer del log nella pagina Sviluppatore
        if (page_ == Page::devtools && ++logview_tick_ >= 10)
        {
            logview_tick_ = 0;
            psplay::log::recent(logview_, 17, static_cast<psplay::log::Level>(logview_level_));
        }
    }

    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {
        using psplay::log::Level;
        if (input.is_pressed(Action::west))
        {
            const int n = psplay::log::marker("Quadrato in Sviluppatore");
            diag_banner_ = "MARKER #" + std::to_string(n) + " salvato nel log";
            diag_banner_t_ = 2.5f;
            feedback.play(audio::Cue::open, 0.8f);
        }
        if (input.is_pressed(Action::north))
        {
            logview_level_ = (logview_level_ + 1) % 5; // filtro vista: T D I W E
            logview_tick_ = 99;
            feedback.play(audio::Cue::open, 0.6f);
        }
        if (input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev))
        {
            int lv = static_cast<int>(psplay::log::file_level());
            lv += input.is_pressed(Action::page_next) ? 1 : -1;
            lv = std::clamp(lv, 0, 2); // trace, debug, info (W/E sempre scritti)
            psplay::log::set_file_level(static_cast<Level>(lv));
            logview_tick_ = 99;
            feedback.play(audio::Cue::open, 0.6f);
        }
    }

    void draw_logview(gfx::DrawList &list) const
    {
        using psplay::log::Level;
        const ui::Fonts &fonts = context_.fonts;
        const Rect panel {1150, 290, 722, 700};
        list.rounded_rect(panel, 18, Color::rgb(0x0b0f18, 0.92f));
        const psplay::log::Counters c = psplay::log::counters();
        char head[200];
        std::snprintf(head, sizeof(head),
                      "LOG LIVE  \xC2\xB7 vista \xE2\x89\xA5 %c  \xC2\xB7 file: %s  \xC2\xB7 "
                      "E %llu  W %llu",
                      psplay::log::level_char(static_cast<Level>(logview_level_)),
                      psplay::log::level_name(psplay::log::file_level()),
                      static_cast<unsigned long long>(c.errors),
                      static_cast<unsigned long long>(c.warnings));
        ui::text(list, fonts.semibold, head, panel.x + 22, panel.y + 40, 18,
                 page_accent_);
        float y = panel.y + 80;
        for (const psplay::log::Entry &e : logview_)
        {
            Color col = kWhite.with_alpha(0.62f);
            if (e.level == Level::info)
                col = kWhite.with_alpha(0.9f);
            else if (e.level == Level::warn)
                col = Color::rgb(0xf5b041);
            else if (e.level >= Level::error)
                col = Color::rgb(0xec7063);
            char line[120];
            std::snprintf(line, sizeof(line), "%c %-8.8s %.84s", psplay::log::level_char(e.level),
                          e.tag, e.text);
            ui::text(list, fonts.regular, line, panel.x + 22, y, 15, col);
            y += 35.0f;
        }
        ui::text(list, fonts.regular,
                 "\xE2\x96\xA1 marker   \xE2\x96\xB3 filtro vista   L1/R1 livello file   "
                 "L3+R3 marker ovunque",
                 panel.x + 22, panel.y + panel.h - 22, 15, kWhite.with_alpha(0.5f));
    }

    void draw_diag_banner(gfx::DrawList &list) const
    {
        if (diag_banner_t_ <= 0.0f)
            return;
        const float a = std::min(1.0f, diag_banner_t_ * 2.0f);
        const Rect r {660, 40, 600, 64};
        list.rounded_rect(r, 18, Color::rgb(0x111827, 0.92f * a));
        ui::text(list, context_.fonts.semibold, diag_banner_.c_str(), r.x + r.w / 2, r.y + 42,
                 24, Color::rgb(0xf5b041).with_alpha(a), gfx::Align::center);
    }
'''
rep('''    void update(const InputFrame &input_raw, float dt, app::Feedback &feedback) override
''', diag + '''
    void update(const InputFrame &input_raw, float dt, app::Feedback &feedback) override
''')

# ---------- membri
rep('''    Page page_ = Page::home;
''', '''    Page page_ = Page::home;
    // v7.8: diagnostica
    Page logged_page_ = Page::home;
    std::uint64_t page_enter_ms_ = 0;
    int root_check_ = 0;
    bool root_warned_ = false;
    std::vector<psplay::log::Entry> logview_;
    int logview_level_ = 1; // vista: 0 T, 1 D, 2 I, 3 W, 4 E
    int logview_tick_ = 0;
    std::string diag_banner_;
    float diag_banner_t_ = 0.0f;
''')

# ---------- devtools: update + viewer
rep('''        case Page::about:
        case Page::devtools:
            break;''', '''        case Page::about:
            break;
        case Page::devtools:
            update_devtools(input, feedback);
            break;''')
rep('''        std::snprintf(line, sizeof(line), "%d pagine attive \\xC2\\xB7 uptime %.0f s", 24, age_);
        row("Sessione", line, true);
    }''', '''        const psplay::log::Counters lc = psplay::log::counters();
        std::snprintf(line, sizeof(line), "uptime %.0f s \\xC2\\xB7 worker %d \\xC2\\xB7 stalli %llu",
                      age_, lc.workers_active, static_cast<unsigned long long>(lc.stalls));
        row("Sessione", line, lc.stalls == 0);
        const std::string ld = psplay::log::dir();
        row("Cartella log", ld.empty() ? "non ancora nota" : ld.c_str(), !ld.empty());
        draw_logview(list);
    }''')

# ---------- banner marker sopra tutto
rep('''        if (notif_open_ || notif_slide_ > 0.02f)
            draw_notifications(frame.overlay);''', '''        draw_diag_banner(frame.overlay); // v7.8: marker / cambio root
        if (notif_open_ || notif_slide_ > 0.02f)
            draw_notifications(frame.overlay);''')

# ---------- FIX gallery: indicizzava albums_[...] anche con vettore vuoto (crash
# entrando in Foto senza album) e navigava due volte a livello 0
g0 = s.index('''            if (gallery_level_ == 0)
                update_list_nav(input, feedback, static_cast<int>(albums_.size()),
                                gallery_album_, 4);''')
gend = '''                                grid_sel_, 5);
'''
g1 = s.index(gend, g0) + len(gend)
assert g1 - g0 < 1400, g1 - g0
s = s[:g0] + '''            if (gallery_level_ == 0)
                update_list_nav(input, feedback, static_cast<int>(albums_.size()),
                                gallery_album_, 4);
            else // v7.8: blocco con graffe (prima solo la prima riga era nell'else)
            {
                if (gallery_album_ >= static_cast<int>(albums_.size()))
                    gallery_album_ = 0; // v7.3: album riscansionati -> indice valido
                const auto &photos_nav =
                    albums_[static_cast<std::size_t>(gallery_album_)].second;
                if (!photos_nav.empty() && grid_sel_ >= static_cast<int>(photos_nav.size()))
                    grid_sel_ = 0;
                update_list_nav(input, feedback, static_cast<int>(photos_nav.size()),
                                grid_sel_, 5);
            }
''' + s[g1:]

io.open(p, 'w', encoding='utf-8').write(s)
print('ok psplay.cpp, pagine:', len(pages))
