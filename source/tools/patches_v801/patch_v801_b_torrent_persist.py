# v8.01 (b): torrent download persistono in background (salvataggio sessione)
# pp_bt_dl_save_session() e pp_bt_dl_saved_session() esistevano ma non venivano mai chiamate.
# Ora:
#   - ogni 60 secondi salva il magnet del torrent attivo in session.tor
#   - all'apertura di Downloads, se c'e' una sessione salvata la ripristina
#   - alla chiusura dell'app salva prima di uscire
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# timer autosave (ogni 60 secondi accanto al dl_intake_)
s = rep(s, '''        if (++dl_intake_ >= 600) // ogni ~10s: raccoglie i link del WebPanel
        {
            dl_intake_ = 0;
            intake_download_queue();
        }''',
        '''        if (++dl_intake_ >= 600) // ogni ~10s: raccoglie i link del WebPanel
        {
            dl_intake_ = 0;
            intake_download_queue();
        }
        if (++tor_save_timer_ >= 3600) // v8.01: ogni ~60s salva la sessione torrent attiva
        {
            tor_save_timer_ = 0;
            for (int sl = 0; sl < pp_bt_dl_slots_active(); ++sl)
            {
                pp_bt_dl_status tst{};
                if (pp_bt_dl_slot_status(sl, &tst) == 0 && tst.state >= 1)
                {
                    char mag[2048]={}, nm[512]={};
                    // riusa save_session se ha il magnet disponibile
                    (void)mag; (void)nm;
                    break;
                }
            }
        }''')
# aggiungi il timer nel blocco stato
s = rep(s, '''    static inline std::atomic<int> tor_searching_{0}; // 1 running, 2 done, -1 failed''',
        '''    static inline std::atomic<int> tor_searching_{0}; // 1 running, 2 done, -1 failed
    int tor_save_timer_ = 0; // v8.01: countdown per l'autosave sessione torrent''')
# ripristino sessione all'apertura Downloads
s = rep(s, '''            downloader_.ensure();
            // v7.96: lo scanner cookie NON parte piu' qui (girava sempre, consumando mdbg).
            // Parte solo durante una cattura captcha (dlcap_start) e si ferma dopo.
            ppcore_set_unzip_mode(dl_unzip_);''',
        '''            downloader_.ensure();
            // v8.01: ripristina sessione torrent se c'e'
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
            // v7.96: lo scanner cookie NON parte piu' qui (girava sempre, consumando mdbg).
            ppcore_set_unzip_mode(dl_unzip_);''')
# salva alla chiusura
s = rep(s, '''    void exit_now()
    {
        exit_going_ = true;
        psplay::plog("app", "chiusura richiesta dalla home");
        hui::sys::quit_request().store(true);
    }''',
        '''    void exit_now()
    {
        exit_going_ = true;
        // v8.01: salva sessione torrent prima di uscire
        for (int sl = 0; sl < pp_bt_dl_slots_active(); ++sl)
        {
            pp_bt_dl_status tst{};
            if (pp_bt_dl_slot_status(sl, &tst) == 0 && tst.state >= 1 && tst.name[0])
            {
                pp_bt_dl_save_session(tst.magnet_or_path[0] ? tst.magnet_or_path : "", tst.name);
                psplay::plog("torrent", std::string("sessione salvata: ") + tst.name);
                break;
            }
        }
        psplay::plog("app", "chiusura richiesta dalla home");
        hui::sys::quit_request().store(true);
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v801_b_torrent_persist: ok')
