# v7.80 (b): la cattura funziona anche partendo da start_download
# Prima il polling accodava l'URL catturato solo se esisteva già un download in errore
# (dlres_id_). Con start_download che apre il browser senza accodare nulla, l'URL si
# perdeva. Ora: se la cattura è stata avviata da start_download (dlcap_pending_), l'URL
# catturato viene accodato direttamente con l'etichetta e la cartella salvate.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# stato: cattura avviata da start_download (non da un download in errore)
s = rep(s, '''    float dlcap_poll_ = 0.0f;''', '''    float dlcap_poll_ = 0.0f;
    bool dlcap_pending_ = false;   // v7.80: cattura da start_download (nessun download in coda)
    std::string dlcap_dir_, dlcap_label_;''')
# in dlcap_start registra che è una cattura "pending" con dir ed etichetta
s = rep(s, '''        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;
        dlcap_host_ = host;
        dlcap_poll_ = 0.0f;''', '''        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;
        dlcap_host_ = host;
        dlcap_dir_ = dir;      // v7.80
        dlcap_label_ = label;  // v7.80
        dlcap_poll_ = 0.0f;''')
# start_download segnala che la prossima cattura è pending
s = rep(s, '''        // 3) pagina che richiede captcha: apri il browser, lo scanner cattura i cookie
        dlcap_start(url, dir, name);''', '''        // 3) pagina che richiede captcha: apri il browser, lo scanner cattura i cookie
        dlcap_pending_ = true; // v7.80: l'URL catturato va accodato direttamente
        dlcap_start(url, dir, name);''')
# nel polling, se pending accoda direttamente
s = rep(s, '''                if (const char *cap = pp_capture_poll())
                {
                    pp_dl_info info[PP_DL_MAX_ITEMS];
                    const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
                    for (int i = 0; i < n; ++i)
                    {
                        if (info[i].id != dlres_id_ || !dl_blocked(info[i]))
                            continue;''', '''                if (const char *cap = pp_capture_poll())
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
                    }
                    pp_dl_info info[PP_DL_MAX_ITEMS];
                    const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
                    for (int i = 0; i < n; ++i)
                    {
                        if (info[i].id != dlres_id_ || !dl_blocked(info[i]))
                            continue;''')
save('src/concepts/psplay.cpp', s)
print('patch_v780_b_capture_target: ok')
