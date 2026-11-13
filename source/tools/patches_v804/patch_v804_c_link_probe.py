# v8.04 (c): Shop - procedura corretta per avviare un download da un link
# Prima la scelta era fatta solo guardando l'URL (estensione / elenco di host), e quando il
# risolutore del motore rispondeva "serve il browser" (es. vikingfile) il download falliva con
# un messaggio vecchio, senza aprire il browser. Ora:
#   1. link diretto noto (.pkg/.zip/...)                     -> download diretto
#   2. altrimenti PROBE in background (primi 16 KB, segue i redirect):
#      - risposta non HTML (file)                             -> download diretto dall'URL finale
#      - Cloudflare / captcha (cf-chl, Turnstile, reCAPTCHA, hCaptcha, 403/503 di verifica)
#                                                             -> browser di sistema
#      - 401                                                  -> errore chiaro: serve un account
#      - pagina HTML normale                                  -> risolutore del motore
#   3. se il risolutore del motore risponde "serve il browser" -> il browser si apre da solo
# La Shop mostra "Controllo il link..." durante il probe.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

old_start = s[s.find('    // v7.80: unica porta d\'ingresso per avviare un download da un link'):
              s.find('    std::string dlcap_url_; // v7.97')]
new_start = r'''    // v8.04: unica porta d'ingresso per avviare un download da un link
    //   0 = accodato   1 = browser aperto   2 = controllo del link in corso   -1 = non valido
    struct LinkProbe { std::string name, url, dir, final_url; int status = -1; int kind = 0; };
    // kind: 1 file diretto, 2 browser (captcha/Cloudflare), 3 pagina -> risolutore, 4 serve account, 5 errore rete
    std::mutex probe_mx_;
    std::vector<LinkProbe> probe_done_;
    std::map<std::string, std::pair<std::string, std::string>> shop_started_; // url -> (nome, cartella)
    std::set<int> browser_opened_ids_;
    static int probe_classify(int st, const std::string &body)
    {
        if (st < 0) return 5;
        if (st == 401) return 4;
        std::string low = body.substr(0, 16384);
        for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool html = low.find("<html") != std::string::npos || low.find("<!doctype") != std::string::npos ||
                          low.find("<head") != std::string::npos;
        const bool chall = low.find("cf-chl") != std::string::npos || low.find("challenge-platform") != std::string::npos ||
                           low.find("just a moment") != std::string::npos || low.find("cf-turnstile") != std::string::npos ||
                           low.find("g-recaptcha") != std::string::npos || low.find("h-captcha") != std::string::npos ||
                           low.find("hcaptcha.com") != std::string::npos || low.find("turnstile") != std::string::npos;
        if (chall || ((st == 403 || st == 503) && html)) return 2;
        if (st >= 200 && st < 300 && !html && !body.empty()) return 1;
        if (st >= 400) return 5;
        return 3;
    }
    void dl_queue(const std::string &name, const std::string &url, const std::string &dir, int resolve)
    {
        shop_started_[url] = {name, dir};
        if (psplay::BgDl::get().enabled())
            psplay::BgDl::get().add(name, url, dir, resolve);
        else
            pp_dl_add_ex(url.c_str(), dir.c_str(), nullptr, name.c_str(), "CONSOLE", resolve);
        dl_dirty_ = true;
    }
    int start_download(const std::string &name, const std::string &url, const std::string &dir)
    {
        if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
            return -1;
        downloader_.ensure();
        if (psplay::BgDl::is_direct(url)) // 1) link diretto noto
        {
            shop_started_[url] = {name, dir};
            downloader_.add(name, url);
            PPL_I("dl", "diretto: %s", name.c_str());
            return 0;
        }
        if (host_needs_captcha(url)) // host noto per la verifica a muro
        {
            dlcap_start(url, dir, name);
            PPL_I("dl", "captcha (host noto): browser aperto per %s", name.c_str());
            return 1;
        }
        // 2) probe in background
        PPL_I("dl", "controllo del link: %s", name.c_str());
        std::thread([this, name, url, dir] {
            LinkProbe p;
            p.name = name; p.url = url; p.dir = dir;
            std::string body;
            p.status = psplay::http_get(url, body, 16384, &p.final_url);
            p.kind = probe_classify(p.status, body);
            std::lock_guard<std::mutex> lk(probe_mx_);
            probe_done_.push_back(std::move(p));
        }).detach();
        return 2;
    }
    // v8.04: esiti dei probe + browser automatico quando il risolutore lo chiede (ogni frame)
    void probe_tick()
    {
        std::vector<LinkProbe> done;
        {
            std::lock_guard<std::mutex> lk(probe_mx_);
            done.swap(probe_done_);
        }
        for (const LinkProbe &p : done)
        {
            const std::string fin = p.final_url.empty() ? p.url : p.final_url;
            static const char *const kKind[] = {"?", "file", "browser", "risolutore", "account", "errore"};
            PPL_I("dl", "probe %s: HTTP %d -> %s", p.name.c_str(), p.status, kKind[std::clamp(p.kind, 0, 5)]);
            switch (p.kind)
            {
            case 1:
                dl_queue(p.name, fin, p.dir, 0);
                store_note_ = std::string(T("Direct file: download started: ", "File diretto: download avviato: ")) + p.name;
                break;
            case 2:
                dlcap_start(p.url, p.dir, p.name);
                store_note_ = std::string(T("Verification needed: complete it in the browser: ",
                                            "Serve la verifica: completala nel browser: ")) + p.name;
                break;
            case 3:
                dl_queue(p.name, p.url, p.dir, 1);
                store_note_ = std::string(T("Resolving the host link: ", "Risolvo il link dell'host: ")) + p.name;
                break;
            case 4:
                store_note_ = std::string(T("Login required (HTTP 401): this file needs an account on the host",
                                            "Serve l'accesso (HTTP 401): il file richiede un account sull'host"));
                break;
            default:
                store_note_ = std::string(T("Link not reachable: ", "Link non raggiungibile: ")) + p.name;
                break;
            }
        }
        // il risolutore del motore ha risposto "serve il browser": aprilo da solo
        static double last = 0;
        if (clock_ - last < 1.0) return;
        last = clock_;
        static pp_dl_info items[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = items[i];
            if (d.state != PP_DL_ERROR || browser_opened_ids_.count(d.id)) continue;
            std::string e = d.err;
            for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (e.find("captcha") == std::string::npos && e.find("cloudflare") == std::string::npos &&
                e.find("browser") == std::string::npos)
                continue;
            browser_opened_ids_.insert(d.id);
            auto it = shop_started_.find(d.url);
            const std::string dir = it != shop_started_.end() ? it->second.second : psplay::Downloader::kDir();
            if (dlcap_on_) continue; // un captcha alla volta
            pp_dl_remove(d.id);
            dlcap_start(d.url, dir, d.label);
            store_note_ = std::string(T("The host needs a check: complete it in the browser: ",
                                        "L'host chiede una verifica: completala nel browser: ")) + d.label;
            PPL_I("dl", "risolutore: serve il browser per %s -> aperto", d.label);
            dl_dirty_ = true;
        }
    }

'''
s = s.replace(old_start, new_start)
# chiamata a ogni frame accanto a dl_tick
s = rep(s, '        dl_tick(feedback); // v7.13: motore download e torrent dell\'ELF',
        '        dl_tick(feedback); // v7.13: motore download e torrent dell\'ELF\n        probe_tick();      // v8.04: esiti del controllo dei link')
# la Shop gestisce il nuovo esito 2
s = rep(s, '''                    store_note_ = sr == 1
                        ? T("Complete the check in the browser, then it downloads on its own: ",
                            "Completa la verifica nel browser, poi scarica da solo: ") + item.name
                        : T("Added to queue: ", "Aggiunto alla coda: ") + item.name;''',
        '''                    store_note_ = sr == 1
                        ? T("Complete the check in the browser, then it downloads on its own: ",
                            "Completa la verifica nel browser, poi scarica da solo: ") + item.name
                        : sr == 2 ? T("Checking the link...  ", "Controllo il link...  ") + item.name
                        : T("Added to queue: ", "Aggiunto alla coda: ") + item.name;''')
save('src/concepts/psplay.cpp', s)
print('patch_v804_c_link_probe: ok')
