# v7.80 (a): analizzatore del link e smistamento al download
# Una sola porta d'ingresso, start_download(name, url, dir), che decide:
#   - LINK DIRETTO (il percorso finisce con un'estensione di file nota): parte e basta,
#     via downloader_.add() -> servizio in background se abilitato
#   - PAGINA DI HOSTING SENZA CAPTCHA (host che il resolver sa gestire con API/account):
#     accodato con resolve_page=1, il motore risolve da solo
#   - PAGINA CHE RICHIEDE CAPTCHA/CLOUDFLARE: apre il browser WebKit di sistema e avvia
#     lo scanner dei cookie; quando superi la verifica, il cookie-replay (v7.79) trova il
#     link diretto e il download riparte da solo
# La pagina del titolo dello Shop e l'inserimento manuale del link usano questa funzione.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# ---- host che il resolver sa gestire senza browser (API/account) --------
# (stessi provider del dispatch in dl_resolve_direct di pp_dl_engine.c)
s = rep(s, '''    void dlcap_start(const std::string &url, const std::string &dir, const std::string &label)
    {''', '''    // v7.80: host risolvibili dal motore senza browser (API/account noti)
    static bool host_resolvable(const std::string &url)
    {
        std::string h = cap_host_of(url);
        for (char &c : h) c = static_cast<char>(std::tolower((unsigned char)c));
        static const char *const k[] = {"akirabox", "buzzheavier", "datanodes", "mediafire",
                                        "vikingfile", "vik1ngfile", "filek", "vault", "1fichier",
                                        "rapidgator", "real-debrid", nullptr};
        for (int i = 0; k[i]; ++i)
            if (h.find(k[i]) != std::string::npos)
                return true;
        return false;
    }
    // v7.80: l'host è noto per usare Cloudflare / captcha a muro?
    static bool host_needs_captcha(const std::string &url)
    {
        std::string h = cap_host_of(url);
        for (char &c : h) c = static_cast<char>(std::tolower((unsigned char)c));
        static const char *const k[] = {"gofile", "pixeldrain", "krakenfiles", "send.cm",
                                        "qiwi", "hexload", "fichier", nullptr};
        for (int i = 0; k[i]; ++i)
            if (h.find(k[i]) != std::string::npos)
                return true;
        return false;
    }

    // v7.80: unica porta d'ingresso per avviare un download da un link
    //   0 = accodato (diretto o risolvibile dal motore)
    //   1 = aperto il browser per il captcha (lo scanner cookie farà il resto)
    //  -1 = link non valido
    int start_download(const std::string &name, const std::string &url, const std::string &dir)
    {
        if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
            return -1;
        downloader_.ensure();
        pp_bck_start(); // scanner cookie attivo per il cookie-replay
        // 1) link diretto: parte e basta
        if (psplay::BgDl::is_direct(url))
        {
            downloader_.add(name, url);
            PPL_I("dl", "diretto: %s", name.c_str());
            return 0;
        }
        // 2) host che il motore risolve da solo (API/account): accoda con resolve_page
        if (host_resolvable(url) && !host_needs_captcha(url))
        {
            pp_dl_add_ex(url.c_str(), dir.c_str(), nullptr, name.c_str(), "CONSOLE", 1);
            dl_dirty_ = true;
            PPL_I("dl", "risolvibile dal motore: %s", name.c_str());
            return 0;
        }
        // 3) pagina che richiede captcha: apri il browser, lo scanner cattura i cookie
        dlcap_start(url, dir, name);
        PPL_I("dl", "captcha: browser aperto per %s", name.c_str());
        return 1;
    }

    void dlcap_start(const std::string &url, const std::string &dir, const std::string &label)
    {''')

# ---- pagina del titolo dello Shop usa start_download --------------------
s = rep(s, '''                    const std::string &url = nm > 0
                                                 ? item.mirrors[static_cast<std::size_t>(
                                                             shop_mirror_)]
                                                       .second
                                                 : item.url;
                    downloader_.add(item.name, url);
                    pl_session_.push_back(item.name + "  (download)");
                    store_note_ = T("Added to queue: ", "Aggiunto alla coda: ") + item.name;
                    feedback.play(audio::Cue::open, 0.9f);''', '''                    const std::string &url = nm > 0
                                                 ? item.mirrors[static_cast<std::size_t>(
                                                             shop_mirror_)]
                                                       .second
                                                 : item.url;
                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80
                    pl_session_.push_back(item.name + "  (download)");
                    store_note_ = sr == 1
                        ? T("Complete the check in the browser, then it downloads on its own: ",
                            "Completa la verifica nel browser, poi scarica da solo: ") + item.name
                        : T("Added to queue: ", "Aggiunto alla coda: ") + item.name;
                    feedback.play(audio::Cue::open, 0.9f);''')

# ---- inserimento manuale del link usa start_download --------------------
s = rep(s, '''            downloader_.ensure();
            pp_bck_start(); // v7.79: scanner cookie WebKit per il cookie-replay
            const int id = pp_dl_add_ex(q.c_str(), psplay::Downloader::kDir(), nullptr, q.substr(q.rfind('/') + 1).c_str(),
                                        "CONSOLE", 1);
            dl_note_ = id >= 0 ? T("Queued: the link is resolved if it is a hosting page", "In coda: il link viene risolto se è una pagina di hosting") : "Coda piena (12 download)";
            dl_dirty_ = true;
            feedback.play(id >= 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
            return;''', '''            const std::string nm = q.substr(q.rfind('/') + 1); // v7.80
            const int sr = start_download(nm, q, psplay::Downloader::kDir());
            dl_note_ = sr == 1
                ? T("Browser opened: complete the check, it downloads on its own",
                    "Browser aperto: completa la verifica, scarica da solo")
                : T("Queued", "In coda");
            dl_dirty_ = true;
            feedback.play(audio::Cue::open, 0.9f);
            return;''')
save('src/concepts/psplay.cpp', s)
print('patch_v780_a_link_analyzer: ok')
