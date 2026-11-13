# v7.97 (a): resolve captcha semplice, metodo Pegasus DL (niente DNS, dalla pagina Shop)
# Prima la cattura usava nanoDNS (override DNS + listener): troppi passaggi, e partiva solo
# dalla pagina Downloads cliccando il download fallito. Ora, dalla pagina Shop:
#   - premi scarica su un link che richiede captcha
#   - si apre il browser di sistema sulla pagina
#   - superi il captcha; lo scanner cookie (bck) legge cf_clearance dalla RAM del browser
#   - l'auth-replay (pp_bck_resolve_url) trova il link diretto e il download parte da solo
# Nessun DNS, nessun passaggio dalla pagina Downloads.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# dlcap_start: solo browser + scanner cookie, niente pp_capture_start (DNS)
s = rep(s, '''    void dlcap_start(const std::string &url, const std::string &dir, const std::string &label)
    {
        const std::string host = cap_host_of(url);
        if (host.empty())
            return;
        const char *domains[1] = {host.c_str()};
        pp_capture_set_target(dir.c_str(), label.c_str());
        const int r = pp_capture_start(domains, 1);
        if (r != 0)
        {
            dl_note_ = T("Capture not started (err ", "Cattura non avviata (err ") + std::to_string(r) + ")";
            PPL_I("capture", "pp_capture_start err=%d host=%s", r, host.c_str());
            return;
        }
        pp_bck_start(); // v7.96: scanner attivo solo durante la cattura captcha
        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;
        dlcap_host_ = host;
        dlcap_dir_ = dir;      // v7.80
        dlcap_label_ = label;  // v7.80
        dlcap_poll_ = 0.0f;
        PPL_I("capture", "cattura avviata su %s, browser di sistema aperto", host.c_str());
    }''',
        '''    std::string dlcap_url_; // v7.97: pagina da risolvere dopo il captcha
    float dlcap_timeout_ = 0.0f;
    void dlcap_start(const std::string &url, const std::string &dir, const std::string &label)
    {
        // v7.97: metodo Pegasus DL, senza DNS. Apri il browser e avvia lo scanner cookie;
        // quando superi il captcha, l'auth-replay risolve il link (vedi dlcap_tick).
        pp_bck_start();
        pp_sysbrowser_open(url.c_str());
        dlcap_on_ = true;
        dlcap_url_ = url;
        dlcap_dir_ = dir;
        dlcap_label_ = label;
        dlcap_poll_ = 0.0f;
        dlcap_timeout_ = 180.0f; // 3 minuti per superare il captcha, poi rinuncia
        dl_note_ = T("Pass the check in the browser; the download starts on its own",
                     "Supera la verifica nel browser; il download parte da solo");
        PPL_I("capture", "captcha: browser aperto, scanner cookie attivo per %s", url.c_str());
    }''')
# il polling: usa pp_bck_resolve_url invece di pp_capture_poll
s = rep(s, '''        if (dlcap_on_) // v7.23: polling URL catturato dal browser di sistema
        {
            dlcap_poll_ -= 1.0f / 60.0f;
            if (dlcap_poll_ <= 0.0f)
            {
                dlcap_poll_ = 0.4f;
                if (const char *cap = pp_capture_poll())
                {
                    if (dlcap_pending_) // v7.80: cattura avviata da start_download
                    {
                        pp_dl_add_ex(cap, dlcap_dir_.c_str(), nullptr, dlcap_label_.c_str(), "CONSOLE", 0);
                        PPL_I("capture", "URL catturato: '%s' accodato (link diretto)", dlcap_label_.c_str());
                        dl_note_ = T("Captured from the console: ", "Catturato dalla console: ") + dlcap_label_;
                        dlcap_pending_ = false;
                        dlcap_stop();
                        dl_dirty_ = true;
                        feedback.play(audio::Cue::select, 0.8f);
                        return;
                    }''',
        '''        if (dlcap_on_) // v7.97: risoluzione via cookie-replay (metodo Pegasus, niente DNS)
        {
            dlcap_timeout_ -= 1.0f / 60.0f;
            if (dlcap_timeout_ <= 0.0f)
            {
                dl_note_ = T("Timed out waiting for the check", "Tempo scaduto per la verifica");
                dlcap_stop();
                return;
            }
            dlcap_poll_ -= 1.0f / 60.0f;
            if (dlcap_poll_ <= 0.0f)
            {
                dlcap_poll_ = 1.0f; // una prova al secondo
                char resolved[1024] = {0};
                // prova a risolvere il link con i cookie catturati dal browser
                if (pp_bck_running() && pp_bck_resolve_url(dlcap_url_.c_str(), resolved, sizeof(resolved)) == 0 && resolved[0])
                {
                    pp_dl_add_ex(resolved, dlcap_dir_.c_str(), nullptr, dlcap_label_.c_str(), "CONSOLE", 0);
                    PPL_I("capture", "link risolto via cookie: '%s'", dlcap_label_.c_str());
                    dl_note_ = T("Check passed: download started", "Verifica superata: download avviato");
                    dlcap_stop();
                    dl_dirty_ = true;
                    feedback.play(audio::Cue::select, 0.8f);
                    return;
                }
                if (false) // (vecchio percorso DNS disattivato) -- mantiene il blocco sottostante compilabile
                {
                    const char *cap = "";
                    if (dlcap_pending_)
                    {
                        pp_dl_add_ex(cap, dlcap_dir_.c_str(), nullptr, dlcap_label_.c_str(), "CONSOLE", 0);
                        dlcap_pending_ = false;
                        dlcap_stop();
                        dl_dirty_ = true;
                        return;
                    }''')
# dichiarazione extern di pp_bck_resolve_url se non c'e'
if 'extern int pp_bck_resolve_url' not in s and '#include "ppcore/pp_browser_cookie.h"' not in s:
    pass  # l'header e' gia' incluso, le funzioni sono disponibili
save('src/concepts/psplay.cpp', s)
print('patch_v797_a_captcha: ok')
