# v8.06 (a): il browser di sistema non si apriva per il captcha
# Dal log: "captcha: browser aperto, scanner cookie attivo per " (URL vuoto) e nessun browser.
# Causa: in probe_tick si chiamava pp_dl_remove(d.id) PRIMA di usare d.url / d.label: la voce
# della coda veniva liberata e dlcap_start riceveva stringhe vuote; pp_sysbrowser_open rifiuta
# l'URL vuoto e torna -1 senza fare nulla.
# Ora: url/label/dir copiati prima della rimozione, esito dell'apertura del browser registrato
# nel log e mostrato a schermo quando fallisce.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            browser_opened_ids_.insert(d.id);
            auto it = shop_started_.find(d.url);
            const std::string dir = it != shop_started_.end() ? it->second.second : psplay::Downloader::kDir();
            if (dlcap_on_) continue; // un captcha alla volta
            pp_dl_remove(d.id);
            dlcap_start(d.url, dir, d.label);
            store_note_ = std::string(T("The host needs a check: complete it in the browser: ",
                                        "L'host chiede una verifica: completala nel browser: ")) + d.label;
            PPL_I("dl", "risolutore: serve il browser per %s -> aperto", d.label);''',
        '''            browser_opened_ids_.insert(d.id);
            // v8.06: copia PRIMA di rimuovere (pp_dl_remove libera la voce: url e label
            // diventavano vuoti e il browser non si apriva)
            const std::string burl = d.url, blabel = d.label;
            auto it = shop_started_.find(burl);
            const std::string dir = it != shop_started_.end() ? it->second.second : psplay::Downloader::kDir();
            if (dlcap_on_) continue; // un captcha alla volta
            pp_dl_remove(d.id);
            dlcap_start(burl, dir, blabel);
            store_note_ = std::string(T("The host needs a check: complete it in the browser: ",
                                        "L'host chiede una verifica: completala nel browser: ")) + blabel;
            PPL_I("dl", "risolutore: serve il browser per %s", blabel.c_str());''')
# dlcap_start: controlla l'esito dell'apertura
s = rep(s, '''        pp_bck_start();
        pp_sysbrowser_open(url.c_str());
        dlcap_on_ = true;''', '''        if (url.empty())
        {
            PPL_W("capture", "captcha: URL vuoto, browser non aperto");
            dl_note_ = store_note_ = T("Cannot open the browser: empty link", "Impossibile aprire il browser: link vuoto");
            return;
        }
        pp_bck_start();
        const int brc = pp_sysbrowser_open(url.c_str());
        if (brc != 0)
        {
            PPL_W("capture", "apertura browser fallita (rc=%d) per %s", brc, url.c_str());
            dl_note_ = store_note_ = T("Could not open the system browser", "Impossibile aprire il browser di sistema");
            pp_bck_stop();
            return;
        }
        dlcap_on_ = true;''')
save('src/concepts/psplay.cpp', s)
print('patch_v806_a_captcha: ok')
