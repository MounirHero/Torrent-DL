# v7.42: Browser - navigazione completa tramite il browser della PS5
# Il motore web completo (JavaScript, CSS, cookie, accessi, video HTML5) e' il browser WebKit di
# sistema: l'app ora lo usa come motore, con barra degli indirizzi, ricerca, preferiti e
# cronologia; la vista testuale nell'app (testo, link, video estraibili) resta.
#  - Triangolo: apre la pagina corrente (o DuckDuckGo) nel browser della PS5
#  - barra degli indirizzi (Quadrato): "sito.it" -> https://sito.it; parole -> ricerca DuckDuckGo
#  - pagina iniziale: preferiti (8 predefiniti + i tuoi), frecce + Croce = apri nel browser PS5;
#    R2 su una pagina aggiunge il preferito (/data/ps_play/bookmarks.txt)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''extern "C" void pp_dl_set_max_active(int n);           // v7.40''', '''extern "C" void pp_dl_set_max_active(int n);           // v7.40
extern "C" int pp_sysbrowser_open(const char *url);      // v7.42''')
# indirizzo o ricerca
s = rep(s, '''    void web_navigate(app::Feedback &feedback, const std::string &in)
    {
        std::string u = in;''', '''    void web_navigate(app::Feedback &feedback, const std::string &in)
    {
        std::string u = in;
        {   // v7.42: indirizzo senza schema -> https://; parole -> ricerca
            while (!u.empty() && u.front() == ' ')
                u.erase(u.begin());
            while (!u.empty() && u.back() == ' ')
                u.pop_back();
            if (!u.empty() && u.find("://") == std::string::npos)
            {
                if (u.find(' ') != std::string::npos || u.find('.') == std::string::npos)
                    u = "https://html.duckduckgo.com/html/?q=" + psplay::ms::urlenc(u);
                else
                    u = "https://" + u;
            }
        }''')
# input: Triangolo, R2, preferiti sulla pagina iniziale
s = rep(s, '''            if (input.is_pressed(Action::west))
                kbd_open(3, feedback);
            if (input.is_pressed(Action::menu))
            {''', '''            if (input.is_pressed(Action::west))
                kbd_open(3, feedback);
            if (input.is_pressed(Action::north)) // v7.42: browser completo della PS5
            {
                const std::string u = web_lines_.empty() && web_url_.empty()
                                          ? std::string("https://duckduckgo.com/") : web_url_;
                web_open_system(u, feedback);
                break;
            }
            if (input.is_pressed(Action::jump_next) && !web_url_.empty()) // v7.42: preferito
            {
                web_bm_add(web_url_);
                web_status_ = T("Added to bookmarks", "Aggiunto ai preferiti");
                feedback.play(audio::Cue::select, 0.8f);
            }
            if (web_lines_.empty()) // v7.42: pagina iniziale con i preferiti
            {
                const auto bm = web_bookmarks();
                const int n = static_cast<int>(bm.size());
                const int d = input.nav == Direction::right ? 1 : input.nav == Direction::left ? -1
                              : input.nav == Direction::down ? 4 : input.nav == Direction::up ? -4 : 0;
                if (d && n > 0)
                {
                    web_bm_sel_ = std::clamp(web_bm_sel_ + d, 0, n - 1);
                    feedback.play(audio::Cue::focus, 0.8f);
                }
                if (input.is_pressed(Action::confirm) && n > 0)
                {
                    web_open_system(bm[static_cast<std::size_t>(std::clamp(web_bm_sel_, 0, n - 1))].second, feedback);
                    break;
                }
            }
            if (input.is_pressed(Action::menu))
            {''')
# disegno della pagina iniziale
s = rep(s, '''            ui::paragraph(list, fonts.regular,
                          "Browser nativo C/OpenGL: recupera la pagina via HTTP(S), ne "
                          "estrae testo e link e li renderizza qui. Quadrato: inserisci "
                          "l'URL; i link della pagina appaiono nella colonna a destra.",
                          kMargin, 400, 26, 1240, 40, kWhite.with_alpha(0.6f), 4);''', '''            // v7.42: preferiti (Croce = browser completo della PS5)
            ui::text(list, fonts.semibold, T("BOOKMARKS", "PREFERITI"), kMargin, 318, 20, page_accent_, gfx::Align::left, 3.0f);
            const auto bm = web_bookmarks();
            for (int i = 0; i < static_cast<int>(bm.size()) && i < 12; ++i)
            {
                const Rect r{kMargin + (i % 4) * 312.0f, 336 + (i / 4) * 74.0f, 300, 62};
                const bool sel = i == web_bm_sel_;
                list.rounded_rect(r, 14, sel ? page_accent_.with_alpha(0.25f) : kWhite.with_alpha(0.06f));
                if (sel)
                    list.bordered_rect(r, 14, Color::rgb(0x000000, 0.0f), 2, page_accent_);
                const std::string &nm = bm[static_cast<std::size_t>(i)].first;
                ui::text(list, fonts.semibold, fonts.semibold.font ? fonts.semibold.font->fit(nm, 21, r.w - 32).c_str() : nm.c_str(),
                         r.x + 16, r.cy() + 8, 21, kWhite);
            }
            ui::text(list, fonts.regular,
                     T("Cross: open in the PS5 browser (JavaScript, CSS, cookies, logins) \\xC2\\xB7 Square: address or search \\xC2\\xB7 Triangle: full browser",
                       "Croce: apri nel browser della PS5 (JavaScript, CSS, cookie, accessi) \\xC2\\xB7 Quadrato: indirizzo o ricerca \\xC2\\xB7 Triangolo: browser completo"),
                     kMargin, 536, 18, kWhite.with_alpha(0.55f));''')
# funzioni
s = rep(s, '''    // ---------------- v7.42: avvisi in-app ----------------''', '''    // ---------------- v7.42: browser ----------------
    void web_open_system(const std::string &url, app::Feedback &feedback)
    {
        const int rc = pp_sysbrowser_open(url.c_str());
        PPL_I("web", "browser della PS5: %s -> %d", url.c_str(), rc);
        web_status_ = rc == 0 ? T("Opened in the PS5 browser (PS button to come back)", "Aperto nel browser della PS5 (tasto PS per tornare)")
                              : T("Could not open the PS5 browser", "Impossibile aprire il browser della PS5");
        if (rc == 0 && std::find(browser_urls_.begin(), browser_urls_.end(), url) == browser_urls_.end())
            browser_urls_.insert(browser_urls_.begin(), url);
        feedback.play(rc == 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
    }
    std::vector<std::pair<std::string, std::string>> web_bookmarks() const
    {
        std::vector<std::pair<std::string, std::string>> v{
            {"DuckDuckGo", "https://duckduckgo.com/"},       {"Wikipedia", "https://www.wikipedia.org/"},
            {"YouTube", "https://www.youtube.com/"},         {"GitHub", "https://github.com/"},
            {"Reddit", "https://www.reddit.com/"},           {"Internet Archive", "https://archive.org/"},
            {"Wololo", "https://wololo.net/"},               {"PSX-Place", "https://www.psx-place.com/"}};
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/bookmarks.txt"), "rb"))
        {
            char line[1024];
            while (std::fgets(line, sizeof(line), f))
            {
                std::string l(line);
                while (!l.empty() && (l.back() == '\\n' || l.back() == '\\r'))
                    l.pop_back();
                const std::size_t bar = l.find('|');
                if (bar != std::string::npos)
                    v.push_back({l.substr(0, bar), l.substr(bar + 1)});
            }
            std::fclose(f);
        }
        return v;
    }
    void web_bm_add(const std::string &url)
    {
        std::string host = url;
        const std::size_t p = host.find("://");
        if (p != std::string::npos)
            host = host.substr(p + 3);
        host = host.substr(0, host.find('/'));
        if (host.rfind("www.", 0) == 0)
            host = host.substr(4);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/bookmarks.txt"), "ab"))
        {
            std::fprintf(f, "%s|%s\\n", host.c_str(), url.c_str());
            std::fclose(f);
        }
    }

    // ---------------- v7.42: avvisi in-app ----------------''')
s = rep(s, '''    // v7.42: avvisi in-app
    std::vector<AppMsg> msgs_;''', '''    int web_bm_sel_ = 0; // v7.42
    // v7.42: avvisi in-app
    std::vector<AppMsg> msgs_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v742_c_browser: ok')
