# v8.13 (c): app - download settings, debrid QR, rest mode, Stremio offline
# New settings at the END of the table (Settings > System):
#   58 Debrid accounts      -> QR to the phone page (/svc#debrid) for the API keys
#   59 Download hours       -> Always / 00-07 / 01-08 / 02-06 / 23-07
#   60 Speed limit          -> Off / 1 / 2 / 5 / 10 / 20 MB/s
#   61 Rest when downloads finish -> one-shot: when every download and torrent is done, the
#      console goes to rest mode (the background service does it with the app closed).
# 59 and 60 are written to /data/ps_play/config/dl_schedule.txt, read by the engine.
# Stremio: Triangle on a source downloads it to watch offline (direct links as files, torrents
# via the torrent engine).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# --- controls (end of table), groups, labels ---
s = rep(s, '''            {T("Install after download", "Installa dopo il download"), &auto_install_, 0, 1, kOnOff}, // v8.12''',
        '''            {T("Install after download", "Installa dopo il download"), &auto_install_, 0, 1, kOnOff}, // v8.12
            {T("Debrid accounts", "Account debrid"), &debrid_row_, 0, 0, kJbNames},                // v8.13
            {T("Download hours", "Orari dei download"), &dl_hours_, 0, 4, nullptr},                // v8.13
            {T("Speed limit", "Limite di velocità"), &dl_limit_, 0, 5, nullptr},                    // v8.13
            {T("Rest when downloads finish", "Riposo a fine download"), &standby_after_, 0, 1, kOnOff}, // v8.13''')
s = rep(s, '''            {20, 49, 57, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54, 55; v8.12: + 57)''',
        '''            {20, 49, 57, 58, 59, 60, 61, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.13: + 58-61)''')
s = rep(s, '''        Row rows[58]; // v8.10: logs, news; v8.11: night mode; v8.12: install after download''',
        '''        Row rows[62]; // v8.10: logs, news; v8.11: night; v8.12: install; v8.13: debrid, hours, limit, rest''')
s = rep(s, '''        rows[57] = {T("Install after download", "Installa dopo il download"), ""}; // v8.12''',
        '''        rows[58] = {T("Debrid accounts", "Account debrid"), ""}; // v8.13
        std::snprintf(rows[58].value, 32, "%s", T("Set up", "Configura"));
        rows[59] = {T("Download hours", "Orari dei download"), ""};
        {
            static const char *const kH[] = {"Always", "00-07", "01-08", "02-06", "23-07"};
            static const char *const kHi[] = {"Sempre", "00-07", "01-08", "02-06", "23-07"};
            std::snprintf(rows[59].value, 32, "%s", T(kH[std::clamp(dl_hours_, 0, 4)], kHi[std::clamp(dl_hours_, 0, 4)]));
        }
        rows[60] = {T("Speed limit", "Limite di velocità"), ""};
        {
            static const char *const kL[] = {"Off", "1 MB/s", "2 MB/s", "5 MB/s", "10 MB/s", "20 MB/s"};
            std::snprintf(rows[60].value, 32, "%s", dl_limit_ == 0 ? T("Off", "Nessuno") : kL[std::clamp(dl_limit_, 0, 5)]);
        }
        rows[61] = {T("Rest when downloads finish", "Riposo a fine download"), ""};
        std::snprintf(rows[61].value, 32, "%s", standby_after_ ? T("On", "Attivo") : T("Off", "Spento"));
        rows[57] = {T("Install after download", "Installa dopo il download"), ""}; // v8.12''')

s = rep(s, '        static const int k[kSetGroups][16] = {', '        static const int k[kSetGroups][20] = { // v8.13: system group has 17 rows')
# --- actions / saves ---
s = rep(s, '''            else if (settings_sel_ == 54) // v8.10: logs to the phone
            {
                logqr_open_ = true;''', '''            else if (settings_sel_ == 58) // v8.13: debrid keys from the phone
            {
                logqr_open_ = true;
                qr_kind_ = 1;
                feedback.play(audio::Cue::modal_open, 0.85f);
            }
            else if (settings_sel_ == 54) // v8.10: logs to the phone
            {
                logqr_open_ = true;
                qr_kind_ = 0;''')
s = rep(s, '''            if (settings_sel_ == 57) // v8.12: install after download''', '''            if (settings_sel_ == 59 || settings_sel_ == 60) // v8.13: download hours / speed limit
                dl_schedule_save();
            if (settings_sel_ == 61) // v8.13: rest when downloads finish (one shot)
            {
                if (standby_after_)
                {
                    if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/standby_after.txt"), "wb"))
                    { std::fputs("1\\n", sf); std::fclose(sf); }
                    standby_seen_work_ = false;
                    store_note_ = T("The console will rest when every download is finished",
                                    "La console andrà in riposo quando tutti i download saranno finiti");
                }
                else
                    ::remove(psplay::dp("/data/ps_play/config/standby_after.txt"));
            }
            if (settings_sel_ == 57) // v8.12: install after download''')

# --- state + helpers ---
s = rep(s, '''    int auto_install_ = 1; // v8.12: install .pkg downloads on their own''', '''    int auto_install_ = 1; // v8.12: install .pkg downloads on their own
    // v8.13
    int debrid_row_ = 0, dl_hours_ = 0, dl_limit_ = 0, standby_after_ = 0, qr_kind_ = 0;
    bool standby_seen_work_ = false;
    double standby_t_ = 0, standby_idle_since_ = -1;
    void dl_schedule_save()
    {
        static const int kHs[] = {0, 0, 1, 2, 23}, kHe[] = {0, 7, 8, 6, 7};
        static const int kKb[] = {0, 1024, 2048, 5120, 10240, 20480};
        const int h = std::clamp(dl_hours_, 0, 4), l = std::clamp(dl_limit_, 0, 5);
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/dl_schedule.txt"), "wb"))
        {
            std::fprintf(f, "%d %d %d\\n", kHs[h], kHe[h], kKb[l]);
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/dl_schedule_ui.txt"), "wb"))
        {
            std::fprintf(f, "%d %d\\n", h, l);
            std::fclose(f);
        }
        pp_dl_set_speed_cap(kKb[l]);
    }
    // rest mode when everything finished (only when the background service is off: otherwise
    // the service does it, also with the app closed)
    void standby_tick()
    {
        if (!standby_after_ || clock_ - standby_t_ < 5.0) return;
        standby_t_ = clock_;
        if (psplay::BgDl::get().enabled() && psplay::BgDl::get().service_v3()) return;
        bool busy = false;
        static pp_dl_info items[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
            if (items[i].state == PP_DL_QUEUED || items[i].state == PP_DL_ACTIVE ||
                (items[i].state == PP_DL_PAUSED && std::strstr(items[i].err, "download hours")))
                busy = true;
        for (int sl = 0; sl < 3 && !busy; ++sl)
        {
            pp_bt_dl_status st{};
            if (psplay::bt_slot_status(sl, &st) == 0 && st.status >= 1 && st.status <= 3 && st.progress < 100)
                busy = true;
        }
        if (busy) { standby_seen_work_ = true; standby_idle_since_ = -1; return; }
        if (!standby_seen_work_) return;                    // nothing was downloading
        if (standby_idle_since_ < 0) { standby_idle_since_ = clock_; return; }
        if (clock_ - standby_idle_since_ < 30.0) return;   // 30 s of quiet first
        standby_after_ = 0;
        ::remove(psplay::dp("/data/ps_play/config/standby_after.txt"));
        using psplay::pkg_detail::sceKernelDlsym;
        using psplay::pkg_detail::sceKernelLoadStartModule;
        int (*standby)() = nullptr;
        const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (h >= 0) sceKernelDlsym(h, "sceSystemStateMgrEnterStandby", reinterpret_cast<void **>(&standby));
        PPL_I("dl", "downloads finished: rest mode (%s)", standby ? "ok" : "function not found");
        if (standby) standby();
    }''')
# load the saved choices at start
s = rep(s, '''            if (FILE *af = std::fopen(psplay::dp("/data/ps_play/config/auto_install.txt"), "rb")) // v8.12''',
        '''            if (FILE *uf = std::fopen(psplay::dp("/data/ps_play/config/dl_schedule_ui.txt"), "rb")) // v8.13
            {
                if (std::fscanf(uf, "%d %d", &dl_hours_, &dl_limit_) != 2) { dl_hours_ = dl_limit_ = 0; }
                std::fclose(uf);
            }
            standby_after_ = ::access(psplay::dp("/data/ps_play/config/standby_after.txt"), F_OK) == 0 ? 1 : 0;
            if (FILE *af = std::fopen(psplay::dp("/data/ps_play/config/auto_install.txt"), "rb")) // v8.12''')
s = rep(s, '''        tor_stream_tick(); // v8.05: posizione del player al motore torrent''',
        '''        tor_stream_tick(); // v8.05: posizione del player al motore torrent
        standby_tick();    // v8.13: rest mode when every download is done''')

# --- the QR panel serves logs (0) and debrid keys (1) ---
s = rep(s, '''            ui::text(ol, fonts.display, T("Send logs to phone", "Invia i log al telefono"), card.cx(),
                     card.y + 76, 38, kWhite, gfx::Align::center);
            const std::string url = webpanel_.url() + "/logs.tar";''',
        '''            ui::text(ol, fonts.display, qr_kind_ == 1 ? T("Debrid accounts", "Account debrid")
                                                       : T("Send logs to phone", "Invia i log al telefono"),
                     card.cx(), card.y + 76, 38, kWhite, gfx::Align::center);
            const std::string url = webpanel_.url() + (qr_kind_ == 1 ? "/svc#debrid" : "/logs.tar");''')
s = rep(s, '''                          T("Scan it: the phone downloads every log in one file (psplay-logs.tar). "
                            "Send that file when you report a problem.",
                            "Scansionalo: il telefono scarica tutti i log in un file (psplay-logs.tar). "
                            "Manda quel file quando segnali un problema."),''',
        '''                          qr_kind_ == 1
                              ? T("Scan it and paste your Real-Debrid, AllDebrid or Premiumize API key: "
                                  "PS Play uses it to unlock host links.",
                                  "Scansionalo e incolla la chiave API di Real-Debrid, AllDebrid o Premiumize: "
                                  "PS Play la usa per sbloccare i link degli host.")
                              : T("Scan it: the phone downloads every log in one file (psplay-logs.tar). "
                                  "Send that file when you report a problem.",
                                  "Scansionalo: il telefono scarica tutti i log in un file (psplay-logs.tar). "
                                  "Manda quel file quando segnali un problema."),''')

# --- Stremio: Triangle downloads the focused source ---
s = rep(s, '''            if (dt_list_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = dt_list_.focus();''', '''            if (dt_mode_ != 1 && input.is_pressed(Action::north)) // v8.13: download to watch offline
            {
                const int f = dt_list_.focus();
                const auto &its = dt_list_.items();
                if (f >= 0 && f < static_cast<int>(its.size()))
                {
                    const int tag = its[static_cast<std::size_t>(f)].tag;
                    if (tag >= 0 && tag < static_cast<int>(dt_streams_.size()))
                    {
                        const SxStream &st = dt_streams_[static_cast<std::size_t>(tag)];
                        if (!st.info_hash.empty())
                        {
                            const std::string mag = "magnet:?xt=urn:btih:" + st.info_hash + "&dn=" + dt_item_.name;
                            const int sl = psplay::bt_start_magnet(mag.c_str(), psplay::dp("/data/ps_play/torrents"));
                            if (sl >= 0) tor_sess_add(mag, sl);
                            dt_note_ = sl >= 0 ? T("Downloading for offline (torrent)", "Download per offline (torrent)")
                                               : T("Could not start the torrent", "Torrent non avviato");
                        }
                        else if (st.url.rfind("http", 0) == 0)
                        {
                            start_download(dt_item_.name, st.url, psplay::Downloader::kDir());
                            dt_note_ = T("Downloading for offline", "Download per offline");
                        }
                        feedback.play(audio::Cue::open, 0.9f);
                    }
                }
                return;
            }
            if (dt_list_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = dt_list_.focus();''')
save('src/concepts/psplay.cpp', s)
print('patch_v813_c_app: ok')
