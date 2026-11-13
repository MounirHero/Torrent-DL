# v7.9: IPTV su moduli ELF importati invariati in src/ppcore
#  - scansione liste: pp_iptv_load (tutte le liste, sottocartelle, USB 0-3, URL remoto
#    di config/iptv_m3u.txt) invece del vecchio scanner che si fermava alla PRIMA lista
#  - Xtream Codes: pp_xtream (login verificato, categorie, tutti i canali live con tvg-id)
#  - EPG: pp_epg (thread separato, .xml.gz, programma attuale + successivo + avanzamento)
#    invece del download XMLTV sincrono sul main thread
#  - URL Xtream mascherati a schermo e nei log (contengono utente e password)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')

def patch(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

# ---------------------------------------------------------------- m3u.hpp
patch('src/psplay/m3u.hpp', [
('''    std::string logo;
    std::string url;
};''', '''    std::string logo;
    std::string url;
    std::string tvg_id{}; // v7.9: chiave XMLTV per la guida programmi
};'''),
('''            pending.logo = m3u_attr(s, "tvg-logo");''',
 '''            pending.logo = m3u_attr(s, "tvg-logo");
            pending.tvg_id = m3u_attr(s, "tvg-id");'''),
])

# ---------------------------------------------------------------- psplay.cpp
P = 'src/concepts/psplay.cpp'
p = os.path.join(ROOT, P)
s = io.open(p, encoding='utf-8').read()

def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)

rep('''#include "psplay/m3u.hpp"''', '''#include "psplay/m3u.hpp"
#include "ppcore/ppcore_glue.hpp" // v7.9: moduli C dell'ELF (IPTV, EPG, Xtream)''')

# --- load_iptv + iptv_worker: sostituiti per intero
a = s.find('    void load_iptv()\n')
b = s.find('    // ---------------- pkg ----------------')
assert s.count('    void load_iptv()\n') == 1 and s.count('    // ---------------- pkg ----------------') == 1
assert 0 < a < b
s = s[:a] + r'''    void load_iptv()
    {
        // v7.9: liste locali, link remoti e Xtream sono tutti nel worker (pp_iptv
        // dell'ELF): la pagina si apre subito e i canali arrivano appena pronti.
        channels_.clear();
        iptv_sel_ = 0;
        iptv_note_ = T("Loading channels...", "Carico i canali...");
        if (!iptv_loading_.exchange(true))
        {
            if (!psplay::spawn_worker("iptv_worker", &PsPlay::iptv_worker, nullptr))
            {
                iptv_loading_.store(false);
                iptv_note_ = T("Cannot start the loader", "Impossibile avviare il caricamento");
            }
        }
    }

    // v7.9: gli URL Xtream contengono utente e password nel percorso
    // (/live/<utente>/<password>/<id>.m3u8): mai a schermo ne' nei log
    static std::string iptv_safe_url(const std::string &url)
    {
        for (const char *kind : {"/live/", "/movie/", "/series/"})
        {
            const std::size_t k = url.find(kind);
            if (k == std::string::npos)
                continue;
            const std::size_t u = k + std::strlen(kind);
            const std::size_t p1 = url.find('/', u);
            const std::size_t p2 = p1 == std::string::npos ? p1 : url.find('/', p1 + 1);
            if (p2 != std::string::npos)
                return url.substr(0, u) + "***/***" + url.substr(p2);
        }
        return psplay::redact_url(url);
    }

    static psplay::M3uChannel from_pp(const pp_iptv_channel &c)
    {
        psplay::M3uChannel ch;
        ch.name = c.name;
        ch.group = c.group;
        ch.logo = c.logo;
        ch.url = c.url;
        ch.tvg_id = c.tvg_id;
        return ch;
    }

    static void *iptv_worker(void *)
    {
        constexpr int kMaxLocal = 6000;
        constexpr std::size_t kMaxTotal = 9000;
        const std::string root = psplay::data_root();
        std::vector<psplay::M3uChannel> out;
        std::set<std::string> seen; // la stessa lista su USB e /data non raddoppia i canali
        auto add = [&](psplay::M3uChannel &&ch) {
            if (out.size() >= kMaxTotal || ch.url.empty() || !seen.insert(ch.url).second)
                return;
            out.push_back(std::move(ch));
        };
        std::string note;

        // 1) link remoti v5.6 (uno per riga in iptv_links.txt): salvati come
        //    <root>/iptv/web_N.m3u, li legge la scansione del passo 2
        std::vector<std::string> links;
        if (FILE *lf = std::fopen((root + "/iptv_links.txt").c_str(), "rb"))
        {
            char line[1024];
            while (std::fgets(line, sizeof(line), lf))
            {
                std::string u = line;
                while (!u.empty() && (u.back() == '\n' || u.back() == '\r' || u.back() == ' '))
                    u.pop_back();
                if (u.size() >= 8)
                    links.push_back(u);
            }
            std::fclose(lf);
        }
        if (!links.empty())
            ::mkdir((root + "/iptv").c_str(), 0755);
        int idx = 0, links_ok = 0;
        for (const std::string &u : links)
        {
            const std::string dst = root + "/iptv/web_" + std::to_string(idx++) + ".m3u";
            char err[64] = {0};
            if (pp_http_download_file(u.c_str(), dst.c_str(), err, sizeof(err)) == 0)
                ++links_ok;
            else
                PPL_W("iptv", "link %d non scaricato (%s), uso la copia precedente se c'e'",
                      idx - 1, err);
        }

        // 2) liste locali con lo scanner dell'ELF: /data/ps_play e USB 0-3 con
        //    sottocartelle, piu' l'URL di config/iptv_m3u.txt (cache 12 h)
        if (auto *arr = static_cast<pp_iptv_channel *>(
                std::calloc(kMaxLocal, sizeof(pp_iptv_channel))))
        {
            int n = pp_iptv_load(arr, kMaxLocal);
            if (root != "/data/ps_play") // root nel sandbox: anche <root>/iptv
            {
                const std::string dir = root + "/iptv";
                if (DIR *d = ::opendir(dir.c_str()))
                {
                    while (dirent *de = ::readdir(d))
                        if (n < kMaxLocal && has_ext(de->d_name, {"m3u", "m3u8"}))
                            n += pp_iptv_parse_file((dir + "/" + de->d_name).c_str(),
                                                    de->d_name, arr, kMaxLocal, n);
                    ::closedir(d);
                }
            }
            for (int i = 0; i < n; ++i)
                add(from_pp(arr[i]));
            std::free(arr);
            PPL_I("iptv", "liste locali: %d voci, %zu canali unici, link remoti %d/%zu", n,
                  out.size(), links_ok, links.size());
        }

        // 3) account Xtream Codes (svc_accounts.txt: xtream=url|utente|password)
        const std::string acct = cfg_read((root + "/svc_accounts.txt").c_str(), "xtream");
        if (!acct.empty())
        {
            std::vector<std::string> f;
            std::size_t at = 0;
            for (int i = 0; i < 3; ++i)
            {
                const std::size_t sep = acct.find('|', at);
                f.push_back(sep == std::string::npos ? acct.substr(at)
                                                     : acct.substr(at, sep - at));
                if (sep == std::string::npos)
                    break;
                at = sep + 1;
            }
            std::string scheme, host;
            int port = 0;
            if (f.size() < 3 || f[1].empty() || !ppcore::parse_base_url(f[0], scheme, host, port))
            {
                note = "Xtream: account incompleto in svc_accounts.txt";
                PPL_W("iptv", "account xtream non valido (%zu campi)", f.size());
            }
            else
            {
                const pp_xt_config cfg{scheme.c_str(), host.c_str(), port, f[1].c_str(),
                                       f[2].c_str()};
                pp_xt_account acc{};
                const int arc = pp_xt_account_info(ppcore::http(), &cfg, &acc);
                if (arc != PSPORT_OK)
                {
                    note = "Xtream: server non raggiungibile";
                    PPL_W("iptv", "xtream account_info rc=%d host=%s", arc, host.c_str());
                }
                else if (!acc.auth)
                {
                    note = "Xtream: login rifiutato (utente o password)";
                    PPL_W("iptv", "xtream login rifiutato, status=%s", acc.status);
                }
                else
                {
                    std::map<std::string, std::string> cats;
                    pp_xt_category *cv = nullptr;
                    int nc = 0;
                    if (pp_xt_get_live_categories(ppcore::http(), &cfg, &cv, &nc) == PSPORT_OK)
                        for (int i = 0; i < nc; ++i)
                            cats[cv[i].id] = cv[i].name;
                    std::free(cv);
                    const char *ext = (!acc.allowed_output_formats[0] ||
                                       std::strstr(acc.allowed_output_formats, "m3u8"))
                                          ? "m3u8"
                                          : "ts";
                    pp_xt_stream *sv = nullptr;
                    int ns = 0, live = 0;
                    const int src = pp_xt_get_live_streams(ppcore::http(), &cfg, nullptr, &sv, &ns);
                    for (int i = 0; src == PSPORT_OK && i < ns; ++i)
                    {
                        char url[PP_XT_URL_CAP];
                        if (pp_xt_live_url(url, sizeof(url), &cfg, sv[i].stream_id, ext) != 0)
                            continue;
                        psplay::M3uChannel ch;
                        ch.name = sv[i].name;
                        const auto c = cats.find(sv[i].category_id);
                        ch.group = c != cats.end() ? c->second : std::string("Xtream");
                        ch.logo = sv[i].icon;
                        ch.tvg_id = sv[i].epg_channel_id;
                        ch.url = url;
                        const std::size_t before = out.size();
                        add(std::move(ch));
                        live += out.size() > before ? 1 : 0;
                    }
                    std::free(sv);
                    char x[PP_XT_URL_CAP];
                    if (pp_xt_xmltv_url(x, sizeof(x), &cfg) == 0)
                        iptv_xt_epg_ = x;
                    note = "Xtream: " + std::string(acc.status[0] ? acc.status : "attivo") +
                           ", " + std::to_string(live) + " canali live";
                    PPL_I("iptv", "xtream ok status=%s categorie=%d live=%d/%d fmt=%s", acc.status,
                          nc, live, ns, ext);
                }
            }
        }
        if (out.size() >= kMaxTotal)
            PPL_W("iptv", "limite di %zu canali raggiunto: gli altri sono esclusi", kMaxTotal);
        iptv_pending_ = std::move(out);
        iptv_note_pending_ = note;
        iptv_loading_.store(false);
        iptv_ready_.store(true);
        return nullptr;
    }

    // v7.9: guida programmi = pp_epg dell'ELF. URL in /data/ps_play/epg.txt; quello
    // della v7.x (<root>/iptv/epg_url.txt) viene migrato al primo uso.
    static void epg_init()
    {
        static bool loaded = false;
        if (!loaded)
        {
            loaded = true;
            pp_epg_load_config();
        }
        if (pp_epg_get_url()[0])
            return;
        if (FILE *f = std::fopen((psplay::data_root() + "/iptv/epg_url.txt").c_str(), "rb"))
        {
            char url[768] = {0};
            if (std::fgets(url, sizeof(url), f))
            {
                std::string u = url;
                while (!u.empty() && (u.back() == '\n' || u.back() == '\r' || u.back() == ' '))
                    u.pop_back();
                if (u.rfind("http", 0) == 0)
                {
                    pp_epg_set_url(u.c_str());
                    PPL_I("epg", "URL migrato da iptv/epg_url.txt");
                }
            }
            std::fclose(f);
        }
    }

''' + s[b:]

# --- merge dei canali dal worker: nota + EPG Xtream automatica
rep('''            iptv_pending_.clear();
            for (std::size_t i = 0; i < channels_.size() && i < 40; ++i)''',
'''            iptv_pending_.clear();
            iptv_note_ = iptv_note_pending_;
            // v7.9: con un account Xtream la guida arriva dal pannello stesso,
            // a meno che l'utente non abbia gia' scelto una sorgente XMLTV
            if (!iptv_xt_epg_.empty())
            {
                epg_init();
                if (!pp_epg_get_url()[0])
                {
                    pp_epg_set_url(iptv_xt_epg_.c_str());
                    pp_epg_refresh();
                    PPL_I("epg", "sorgente impostata dall'account Xtream");
                }
                iptv_xt_epg_.clear();
            }
            for (std::size_t i = 0; i < channels_.size() && i < 40; ++i)''')

# --- ingresso nella pagina: avvia la guida se configurata
rep('''            iptv_preview_ = false;
            load_iptv();''', '''            iptv_preview_ = false;
            load_iptv();
            epg_init();
            if (pp_epg_get_url()[0] && pp_epg_status() == 0)
                pp_epg_refresh();''')

# --- log del play senza credenziali
rep('''                psplay::plog("iptv", "play: " + ch.name + " -> " + ch.url);''',
    '''                psplay::plog("iptv", "play: " + ch.name + " -> " + iptv_safe_url(ch.url));''')
rep('''                psplay::crumb(std::string("iptv:open:") + ch.url);''',
    '''                psplay::crumb(std::string("iptv:open:") + iptv_safe_url(ch.url));''')

# --- Triangolo: ricarica la guida (thread pp_epg, niente blocco del main thread)
a = s.find('    void load_epg(app::Feedback &feedback)\n')
b = s.find('    std::string epg_for(const std::string &channel) const\n')
assert s.count('    void load_epg(app::Feedback &feedback)\n') == 1 and a < b
s = s[:a] + '''    void load_epg(app::Feedback &feedback)
    {
        epg_init();
        epg_note_.clear();
        if (!pp_epg_get_url()[0])
        {
            epg_note_ = "Metti l'URL XMLTV in iptv/epg_url.txt";
            feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return;
        }
        if (pp_epg_refresh() == 0)
            feedback.play(audio::Cue::open, 0.9f);
        else
            feedback.play(audio::Cue::error, 0.6f, 0.0f, 0.7f); // gia' in corso
    }

''' + s[b:]

# --- disegno: stato canali, stato guida, in onda + avanzamento + dopo
rep('''        std::snprintf(sub, sizeof(sub), "%d canali \\xC2\\xB7 liste da USB o /data/ps_play/iptv",
                      static_cast<int>(channels_.size()));
        ui::text(list, fonts.regular, sub, kMargin, 258, 22, kWhite.with_alpha(0.55f));
        if (!epg_note_.empty())
            ui::text(list, fonts.regular, epg_note_.c_str(), 1824 - kMargin, 258, 20,
                     Color::rgb(0x2ecc71), gfx::Align::right);
''', '''        std::snprintf(sub, sizeof(sub), "%d canali \\xC2\\xB7 %s",
                      static_cast<int>(channels_.size()),
                      !iptv_note_.empty() ? iptv_note_.c_str() : "liste da USB o /data/ps_play");
        ui::text(list, fonts.regular, sub, kMargin, 258, 22, kWhite.with_alpha(0.55f));
        {
            // v7.9: stato della guida dal thread pp_epg
            std::string epg_line = epg_note_;
            Color epg_col = Color::rgb(0x2ecc71);
            const int es = pp_epg_status();
            if (es != 0)
            {
                char m[128] = {0};
                pp_epg_message(m, sizeof(m));
                if (es == 2)
                    epg_line = "Guida TV: " + std::to_string(pp_epg_programme_count()) + " programmi";
                else if (es == 1)
                    epg_line = std::string("Guida TV: ") + m;
                else
                {
                    epg_line = std::string("Guida TV: ") + m;
                    epg_col = Color::rgb(0xe74c3c);
                }
            }
            if (!epg_line.empty())
                ui::text(list, fonts.regular, epg_line.c_str(), 1824 - kMargin, 258, 20, epg_col,
                         gfx::Align::right);
        }
''')

rep('''        if (channels_.empty())
        {
            ui::paragraph(list, fonts.regular,
                          "Nessuna lista trovata.''', '''        if (channels_.empty() && iptv_loading_.load())
        {
            ui::text(list, fonts.regular, "Carico liste, link remoti e account Xtream...", kMargin,
                     360, 28, kWhite.with_alpha(0.6f));
            return;
        }
        if (channels_.empty())
        {
            ui::paragraph(list, fonts.regular,
                          "Nessuna lista trovata.''')

rep('''            const std::string now = epg_for(ch.name);
            if (!now.empty())
                ui::paragraph(list, fonts.regular, ("In onda: " + now).c_str(), pane.x + 36,
                              ty + 70, 21, pane.w - 72, 28, Color::rgb(0x2ecc71), 2);
            if (!iptv_preview_)
                ui::paragraph(list, fonts.regular, ch.url.c_str(), pane.x + 36,
                              ty + (now.empty() ? 90 : 134), 21,
                              pane.w - 72, 28, kWhite.with_alpha(0.55f), 2);''',
'''            // v7.9: pp_epg (tvg-id o nome) con fallback sull'epg.xml locale della v7.1
            char now_t[192] = {0}, next_t[192] = {0};
            int pct = -1, left = -1;
            std::string now, next;
            if (pp_epg_now_next(ch.tvg_id.c_str(), ch.name.c_str(), now_t, sizeof(now_t), next_t,
                                sizeof(next_t), &pct, &left))
                now = now_t;
            if (next_t[0])
                next = next_t;
            if (now.empty())
                now = epg_for(ch.name);
            float ey = ty + 70;
            if (!now.empty())
            {
                std::string line = "In onda: " + now;
                if (left >= 0)
                    line += "  \\xC2\\xB7  ancora " + std::to_string(left) + " min";
                ui::paragraph(list, fonts.regular, line.c_str(), pane.x + 36, ey, 21, pane.w - 72,
                              28, Color::rgb(0x2ecc71), iptv_preview_ ? 1 : 2);
                ey += iptv_preview_ ? 20 : 40;
                if (!iptv_preview_ && pct >= 0)
                {
                    const float bw = pane.w - 72;
                    list.rounded_rect({pane.x + 36, ey, bw, 6}, 3, kWhite.with_alpha(0.12f));
                    list.rounded_rect({pane.x + 36, ey, bw * static_cast<float>(pct) / 100.0f, 6},
                                      3, Color::rgb(0x2ecc71));
                    ey += 22;
                }
            }
            if (!iptv_preview_ && !next.empty())
            {
                ui::paragraph(list, fonts.regular, ("Dopo: " + next).c_str(), pane.x + 36, ey + 8,
                              20, pane.w - 72, 26, kWhite.with_alpha(0.7f), 1);
                ey += 36;
            }
            if (!iptv_preview_)
                ui::paragraph(list, fonts.regular, iptv_safe_url(ch.url).c_str(), pane.x + 36,
                              ey + (now.empty() ? 20 : 12), 21, pane.w - 72, 28,
                              kWhite.with_alpha(0.55f), 2);''')

# --- membri nuovi
rep('''    static inline std::vector<psplay::M3uChannel> iptv_pending_;''',
'''    static inline std::vector<psplay::M3uChannel> iptv_pending_;
    static inline std::string iptv_note_pending_; // scritti dal worker prima di iptv_ready_
    static inline std::string iptv_xt_epg_;
    std::string iptv_note_;''')

io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v79_a_iptv: ok')
