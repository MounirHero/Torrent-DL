# v8.02 (a): correzione delle due regressioni della v8.01
#  1) DLNA: la lista conteneva il nome amichevole al posto dell'URL, e connessione/cast leggevano
#     l'URL da li' -> non funzionavano. Ora dlna_ resta l'URL e i nomi stanno in dlna_names_.
#  2) Torrent: la sessione veniva salvata col magnet vuoto -> il ripristino non partiva mai.
#     Ora l'app tiene un file /data/ps_play/torrents/session.txt con i magnet veri di tutti i
#     torrent avviati (aggiunti all'avvio, tolti quando li fermi o finiscono) e li riavvia in
#     background poco dopo l'apertura dell'app.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# ---------- DLNA ----------
s = rep(s, '    static inline std::vector<std::string> dlna_pending_;',
        '    static inline std::vector<std::string> dlna_pending_;\n'
        '    static inline std::vector<std::string> dlna_names_pending_; // v8.02: nomi, paralleli agli URL')
s = rep(s, '    std::vector<std::string> dlna_;\n',
        '    std::vector<std::string> dlna_;\n    std::vector<std::string> dlna_names_; // v8.02\n')
s = rep(s, '            dlna_pending_[di] = fn + (ip.empty() ? "" : "  (" + ip + ")");',
        '            if (dlna_names_pending_.size() < dlna_pending_.size())\n'
        '                dlna_names_pending_.resize(dlna_pending_.size());\n'
        '            dlna_names_pending_[di] = fn + (ip.empty() ? "" : "  (" + ip + ")"); // v8.02: URL intatto')
s = rep(s, '        dlna_pending_.clear();\n        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);',
        '        dlna_pending_.clear();\n        dlna_names_pending_.clear();\n        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);')
s = rep(s, '''            dlna_ = dlna_pending_;
            dlna_pending_.clear();
            if (dlna_.empty())
                dlna_.push_back(T("No SSDP reply (Square: retry)",
                                  "No SSDP response (Square: retry)"));''',
        '''            dlna_ = dlna_pending_;
            dlna_names_ = dlna_names_pending_;
            dlna_names_.resize(dlna_.size());
            dlna_pending_.clear();
            dlna_names_pending_.clear();
            if (dlna_.empty())
                dlna_.push_back(T("No SSDP reply (Square: retry)",
                                  "Nessuna risposta SSDP (Quadrato: riprova)"));''')
s = rep(s, '''                         dlna_[static_cast<std::size_t>(i)].c_str(), row.x + 56, row.y + 26,''',
        '''                         (static_cast<std::size_t>(i) < dlna_names_.size() && !dlna_names_[static_cast<std::size_t>(i)].empty()
                              ? dlna_names_[static_cast<std::size_t>(i)]
                              : dlna_[static_cast<std::size_t>(i)]).c_str(), row.x + 56, row.y + 26,''')

# ---------- Torrent: sessione con magnet veri ----------
# helper di stato
s = rep(s, '    int tor_save_timer_ = 0; // v8.01: countdown per l\'autosave sessione torrent',
        '''    int tor_save_timer_ = 0; // v8.01: countdown
    // v8.02: sessione torrent gestita dall'app: magnet veri, slot -> magnet
    std::mutex tor_sess_mx_;
    std::map<int, std::string> tor_slot_mag_;
    bool tor_restored_ = false;
    int tor_restore_wait_ = 0;
    static const char *tor_sess_path() { return psplay::dp("/data/ps_play/torrents/session.txt"); }
    std::vector<std::string> tor_sess_read()
    {
        std::vector<std::string> v;
        if (FILE *f = std::fopen(tor_sess_path(), "rb"))
        {
            char line[4096];
            while (std::fgets(line, sizeof(line), f))
            {
                line[std::strcspn(line, "\\r\\n")] = 0;
                if (std::strncmp(line, "magnet:", 7) == 0)
                    v.push_back(line);
            }
            std::fclose(f);
        }
        return v;
    }
    void tor_sess_write(const std::vector<std::string> &v)
    {
        ::mkdir(psplay::dp("/data/ps_play/torrents"), 0777);
        if (FILE *f = std::fopen(tor_sess_path(), "wb"))
        {
            for (const auto &m : v) std::fprintf(f, "%s\\n", m.c_str());
            std::fclose(f);
        }
    }
    void tor_sess_add(const std::string &m, int slot)
    {
        std::lock_guard<std::mutex> lk(tor_sess_mx_);
        auto v = tor_sess_read();
        if (std::find(v.begin(), v.end(), m) == v.end()) { v.push_back(m); tor_sess_write(v); }
        if (slot >= 0) tor_slot_mag_[slot] = m;
    }
    void tor_sess_forget(int slot)
    {
        std::lock_guard<std::mutex> lk(tor_sess_mx_);
        auto it = tor_slot_mag_.find(slot);
        if (it == tor_slot_mag_.end()) return;
        auto v = tor_sess_read();
        v.erase(std::remove(v.begin(), v.end(), it->second), v.end());
        tor_sess_write(v);
        tor_slot_mag_.erase(it);
    }''')
# all'avvio di un magnet: registra
s = rep(s, '''            const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::dp("/data/ps_play/torrents")); // v7.67
            tr_start_rc_ = sl;''',
        '''            const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::dp("/data/ps_play/torrents")); // v7.67
            if (sl >= 0)
                tor_sess_add(m, sl); // v8.02: ricorda il magnet per il ripristino
            tr_start_rc_ = sl;''')
# stop dal pannello notifiche e dalla pagina torrent: dimentica
s = rep(s, '''        else if (e.kind == 3 && e.tslot >= 0)
            pp_bt_dl_slot_stop(e.tslot);''',
        '''        else if (e.kind == 3 && e.tslot >= 0)
        {
            pp_bt_dl_slot_stop(e.tslot);
            tor_sess_forget(e.tslot); // v8.02
        }''')
s = rep(s, '''            pp_bt_dl_slot_stop(sl);
            tr_note_ = dl_note_ = std::string("Torrent fermato: ") + st.name;''',
        '''            pp_bt_dl_slot_stop(sl);
            tor_sess_forget(sl); // v8.02
            tr_note_ = dl_note_ = std::string(T("Torrent stopped: ", "Torrent fermato: ")) + st.name;''')
# togli il vecchio ripristino v8.01 (sincrono, magnet vuoto)
s = rep(s, '''            // v8.01: ripristina sessione torrent se c'e'
            {
                char mag[2048]={}, nm[512]={};
                if (pp_bt_dl_saved_session(mag, sizeof(mag), nm, sizeof(nm)) == 0 && mag[0])
                {
                    const int ok = pp_bt_dl_start_magnet(mag, psplay::Downloader::kDir());
                    if (ok >= 0)
                    {
                        psplay::plog("torrent", std::string("sessione ripristinata: ") + nm);
                        pp_bt_dl_clear_saved_session();
                    }
                }
            }
''', '')
# autosave v8.01 -> ripristino ritardato in background + pulizia dei finiti
s = rep(s, '''        if (++tor_save_timer_ >= 3600) // v8.01: ogni ~60s salva la sessione torrent attiva
        {
            tor_save_timer_ = 0;
            for (int sl = 0; sl < pp_bt_dl_slots_active(); ++sl)
            {
                pp_bt_dl_status tst{};
                if (pp_bt_dl_slot_status(sl, &tst) == 0 && tst.status >= 1 && tst.name[0])
                {
                    pp_bt_dl_save_session("", tst.name);
                    break;
                }
            }
        }''',
        '''        // v8.02: ripristino dei torrent della sessione ~5 s dopo l'avvio, in background
        if (!tor_restored_ && ++tor_restore_wait_ >= 300)
        {
            tor_restored_ = true;
            std::vector<std::string> mags;
            {
                std::lock_guard<std::mutex> lk(tor_sess_mx_);
                mags = tor_sess_read();
            }
            if (!mags.empty())
            {
                psplay::plog("torrent", "ripristino sessione: " + std::to_string(mags.size()) + " torrent");
                std::thread([this, mags] {
                    for (const auto &m : mags)
                    {
                        const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::dp("/data/ps_play/torrents"));
                        if (sl >= 0) { std::lock_guard<std::mutex> lk(tor_sess_mx_); tor_slot_mag_[sl] = m; }
                    }
                    tr_dirty_ = dl_dirty_ = true;
                }).detach();
            }
        }
        if (++tor_save_timer_ >= 600) // ogni ~10 s: i torrent finiti escono dalla sessione
        {
            tor_save_timer_ = 0;
            std::vector<int> done;
            {
                std::lock_guard<std::mutex> lk(tor_sess_mx_);
                for (const auto &kv : tor_slot_mag_)
                {
                    pp_bt_dl_status tst{};
                    if (pp_bt_dl_slot_status(kv.first, &tst) == 0 && tst.status == 4)
                        done.push_back(kv.first);
                }
            }
            for (int sl : done) tor_sess_forget(sl);
        }''')
# exit_now: niente salvataggio a vuoto (la sessione e' gia' su disco)
s = rep(s, '''        // v8.01: salva sessione torrent prima di uscire
        for (int sl = 0; sl < pp_bt_dl_slots_active(); ++sl)
        {
            pp_bt_dl_status tst{};
            if (pp_bt_dl_slot_status(sl, &tst) == 0 && tst.status >= 1 && tst.name[0])
            {
                pp_bt_dl_save_session("", tst.name);
                psplay::plog("torrent", std::string("sessione salvata: ") + tst.name);
                break;
            }
        }
''', '        // v8.02: la sessione torrent e\' gia\' su disco (session.txt), niente da fare qui\n')
save('src/concepts/psplay.cpp', s)
print('patch_v802_a_regressions: ok')
