    // ======================= v1.005 b97: Android Link "C" =======================
    // Included inside class PsPlay after the Social C module (it uses its drawing helpers sc_*). Replaces the pages of
    // Android Link (bp kinds 2 and 4): connecting the phone, the apps, the panel while an app opens on the TV, and the menu
    // while it plays. The streaming itself is unchanged (ppadb payload: MIRROR, video 2141, audio 2142, control 2143).
    //
    // Connecting, no typing in the usual case:
    //  - QR: the TV shows "WIFI:T:ADB;S:<name>;P:<password>;;" (Android Studio's format). On the phone: Wireless
    //    debugging > Pair device with QR code. The phone then advertises <name> as _adb-tls-pairing._tcp: mDNS finds it,
    //    PS Play pairs with the password (ppadb PAIR takes any text as the code), then connects to the
    //    _adb-tls-connect._tcp service of the same address. All automatic.
    //  - the phones found on the network: "Connect" (already paired) or "Pair with the code" (6 digits on a keypad,
    //    sent by itself at the sixth digit; address and port come from mDNS).
    //  - by hand (IP and port) only as the last resort.
    //  - when the connection port changes (the phone restarted, wireless debugging toggled), PS Play finds the new one
    //    on the same address through mDNS and reconnects by itself.
    mutable std::mutex ak_mx_;
    bool ak_pair_on_ = false, ak_pair_overlay_ = false;
    int ak_psel_ = 0;                                  // the "other ways" list
    bool ak_keypad_ = false, ak_manual_ = false;
    int ak_kx_ = 1, ak_ky_ = 0, ak_mzone_ = 0;
    std::string ak_code_, ak_kp_ip_, ak_mip_, ak_mport_;
    int ak_kp_port_ = 0;
    std::string ak_qr_name_, ak_qr_pass_;
    std::vector<std::uint8_t> ak_qr_mod_;
    int ak_qr_size_ = 0;
    std::atomic<int> ak_state_{0};                    // 0 waiting, 1 pairing, 2 paired: connecting, 3 connected, 4 failed
    std::atomic<bool> ak_scanning_{false}, ak_busy_{false}, ak_ready_{false};
    std::atomic<int> ak_result_{0};                   // 2 = connected: show the apps
    std::string ak_status_, ak_paired_ip_, ak_saved_ip_;   // guarded by ak_mx_
    std::vector<psplay::bp::AdbService> ak_found_;     // guarded
    std::vector<std::pair<psplay::bp::AdbService, double>> ak_seen_;   // guarded: each service and when it last answered
    float ak_scan_t_ = -100.0f, ak_paired_t_ = -100.0f, ak_open_t_ = 0.0f;
    bool ak_auto_tried_ = false;
    std::string ak_qr_used_;                           // the QR instance already tried (one attempt per code)

    static std::uint64_t ak_rand()
    {   // splitmix64 over the clock: enough for a pairing name and a one-time password
        static std::uint64_t s = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0x9e3779b97f4a7c15ull;
        std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    static std::string ak_rand_text(int n, const char *set)
    {
        const std::size_t m = std::strlen(set);
        std::string t;
        for (int i = 0; i < n; ++i) t.push_back(set[ak_rand() % m]);
        return t;
    }
    void ak_new_qr()
    {   // a fresh name and password for every attempt
        ak_qr_name_ = "studio-" + ak_rand_text(10, "abcdefghijklmnopqrstuvwxyz0123456789");
        ak_qr_pass_ = ak_rand_text(12, "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789");
        const std::string text = "WIFI:T:ADB;S:" + ak_qr_name_ + ";P:" + ak_qr_pass_ + ";;";
        ak_qr_size_ = psplay::qr_encode(text.c_str(), ak_qr_mod_);
        ak_qr_used_.clear();
    }
    void ak_set_status(const std::string &s, int state)
    {
        { std::lock_guard<std::mutex> lk(ak_mx_); ak_status_ = s; }
        if (state >= 0) ak_state_ = state;
    }
    void ak_pair_open(bool overlay, app::Feedback *feedback)
    {
        ak_pair_on_ = true;
        ak_pair_overlay_ = overlay;
        ak_psel_ = 0;
        ak_keypad_ = ak_manual_ = false;
        ak_code_.clear();
        ak_auto_tried_ = false;
        ak_open_t_ = clock_;
        ak_scan_t_ = -100.0f;
        ak_new_qr();
        ak_state_ = 0;
        ak_ready_ = false;
        {
            std::lock_guard<std::mutex> lk(ak_mx_);
            ak_status_.clear(); ak_paired_ip_.clear(); ak_found_.clear(); ak_seen_.clear(); ak_saved_ip_.clear();
            if (FILE *f = std::fopen(psplay::ms::alink::kSaved, "rb"))
            {
                char ip[64] = {0};
                int port = 0;
                if (std::fscanf(f, "%63s %d", ip, &port) >= 1) ak_saved_ip_ = ip;
                std::fclose(f);
            }
        }
        std::thread([this] {   // the helper must be up before the phone answers the QR
            psplay::log::thread_enter("alink_c");
            std::string err;
            if (psplay::ms::alink::ensure(err)) ak_ready_ = true;
            else ak_set_status(std::string(T("The Android Link helper did not start: ", "L'aiutante di Android Link non e' partito: ")) + err, 4);
        }).detach();
        if (feedback) feedback->play(audio::Cue::modal_open, 0.8f);
    }
    void ak_save_link(const std::string &ip, int port)
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *sf = std::fopen(psplay::ms::alink::kSaved, "wb")) { std::fprintf(sf, "%s %d\n", ip.c_str(), port); std::fclose(sf); }
    }
    // connect (already paired): on success the apps open
    void ak_connect(const std::string &ip, int port)
    {
        if (ak_busy_.exchange(true)) return;
        ak_set_status(std::string(T("Connecting to ", "Collegamento a ")) + ip + "...", 2);
        std::thread([this, ip, port] {
            psplay::log::thread_enter("alink_c");
            namespace A = psplay::ms::alink;
            std::string o, err;
            bool ok = A::ensure(err);
            if (ok) { ok = A::cmd("CONNECT " + ip + " " + std::to_string(port), o, 25) && o.rfind("OK", 0) == 0; if (!ok) err = A::answer_err(o); }
            PPL_I("alink", "connect %s:%d -> %s", ip.c_str(), port, ok ? "ok" : err.c_str());
            if (ok) { ak_save_link(ip, port); ak_set_status(T("Connected", "Collegato"), 3); ak_result_ = 2; }
            else ak_set_status(err, 4);
            ak_busy_ = false;
        }).detach();
    }
    // pair (QR password or the 6 digits), then connect to the same phone as soon as mDNS shows its connection port
    void ak_pair(const std::string &ip, int port, const std::string &code, bool qr)
    {
        if (ak_busy_.exchange(true)) return;
        ak_set_status(qr ? std::string(T("Phone found: pairing...", "Telefono trovato: abbinamento...")) : std::string(T("Pairing...", "Abbinamento...")), 1);
        std::thread([this, ip, port, code, qr] {
            psplay::log::thread_enter("alink_c");
            namespace A = psplay::ms::alink;
            std::string o, err;
            bool ok = A::ensure(err);
            if (ok) { ok = A::cmd("PAIR " + ip + " " + std::to_string(port) + " " + code, o, 40) && o.rfind("OK", 0) == 0; if (!ok) err = A::answer_err(o); }
            PPL_I("alink", "pair %s %s:%d -> %s", qr ? "(QR)" : "(code)", ip.c_str(), port, ok ? "ok" : err.c_str());
            if (ok)
            {
                { std::lock_guard<std::mutex> lk(ak_mx_); ak_paired_ip_ = ip; }
                ak_paired_t_ = -1.0f;   // the update stamps the time
                ak_set_status(T("Paired: connecting...", "Abbinato: collegamento..."), 2);
            }
            else ak_set_status(err.find("refused the code") != std::string::npos ? std::string(T("The phone refused the code: try again", "Il telefono ha rifiutato il codice: riprova")) : err, 4);
            ak_busy_ = false;
        }).detach();
    }
    void ak_pair_tick()
    {
        if (!ak_scanning_ && clock_ - ak_scan_t_ > 1.5f)
        {   // the phone's services on the network, every 1.5 s while the page is open
            ak_scan_t_ = clock_;
            ak_scanning_ = true;
            std::thread([this] {
                psplay::log::thread_enter("alink_mdns");
                std::vector<psplay::bp::AdbService> f;
                psplay::bp::mdns_find_adb(f, 1200);
                const double now = sc_now();
                std::lock_guard<std::mutex> lk(ak_mx_);
                for (const auto &s : f)
                {   // remembered for 6 s: one missed answer (Wi-Fi) does not make the phone vanish from the list
                    bool have = false;
                    for (auto &e : ak_seen_) if (e.first.ip == s.ip && e.first.port == s.port && e.first.pairing == s.pairing) { e.first = s; e.second = now; have = true; }
                    if (!have) ak_seen_.push_back({s, now});
                }
                ak_seen_.erase(std::remove_if(ak_seen_.begin(), ak_seen_.end(), [now](const std::pair<psplay::bp::AdbService, double> &e) { return now - e.second > 6.0; }), ak_seen_.end());
                ak_found_.clear();
                for (const auto &e : ak_seen_) ak_found_.push_back(e.first);
                ak_scanning_ = false;
            }).detach();
        }
        if (ak_busy_.load() || !ak_ready_.load()) return;
        std::vector<psplay::bp::AdbService> f;
        std::string paired, saved;
        { std::lock_guard<std::mutex> lk(ak_mx_); f = ak_found_; paired = ak_paired_ip_; saved = ak_saved_ip_; }
        const int st = ak_state_.load();
        // 1) the phone scanned the QR: it advertises our name
        if (st == 0 || st == 4)
            for (const auto &s : f)
                if (s.pairing && s.instance == ak_qr_name_ && ak_qr_used_ != ak_qr_name_)
                {
                    ak_qr_used_ = ak_qr_name_;
                    ak_pair(s.ip, s.port, ak_qr_pass_, true);
                    return;
                }
        // 2) paired: the connection service of the same phone
        if (st == 2 && !paired.empty())
        {
            if (ak_paired_t_ < 0.0f) ak_paired_t_ = clock_;
            for (const auto &s : f)
                if (!s.pairing && s.ip == paired) { ak_connect(s.ip, s.port); return; }
            if (clock_ - ak_paired_t_ > 20.0f)
            {
                ak_set_status(T("Paired. Now choose your phone under \"Other ways\" (Connect)", "Abbinato. Ora scegli il tuo telefono in \"Altri modi\" (Collega)"), 0);
                { std::lock_guard<std::mutex> lk(ak_mx_); ak_paired_ip_.clear(); }
            }
            return;
        }
        // 3) the phone used last time is there (its port may have changed): connect once, by itself
        if (st == 0 && !ak_auto_tried_ && !ak_pair_overlay_ && !saved.empty())
            for (const auto &s : f)
                if (!s.pairing && s.ip == saved)
                {
                    ak_auto_tried_ = true;
                    ak_connect(s.ip, s.port);
                    return;
                }
        if (st == 4 && ak_qr_used_ == ak_qr_name_) ak_new_qr();   // a failed QR attempt: a new code for the next try
    }
    // the "other ways" rows: kind 1 connect, 2 pair with the code, 3 by hand, 4 help
    struct AkRow { int kind = 0; std::string ip, title, sub; int port = 0; };
    std::vector<AkRow> ak_rows() const
    {
        std::vector<psplay::bp::AdbService> f;
        std::string saved;
        { std::lock_guard<std::mutex> lk(ak_mx_); f = ak_found_; saved = ak_saved_ip_; }
        std::vector<AkRow> v;
        for (const auto &s : f)
            if (!s.pairing)
                v.push_back({1, s.ip, std::string(T("Connect to ", "Collega a ")) + s.ip,
                             std::string(s.ip == saved ? T("The phone used last time", "Il telefono dell'ultima volta") : T("Already paired", "Gia' abbinato")) + "  \xC2\xB7  " + T("port ", "porta ") + std::to_string(s.port), s.port});
        for (const auto &s : f)
            if (s.pairing && s.instance != ak_qr_name_)
                v.push_back({2, s.ip, T("Pair with the code", "Abbina con il codice"), s.ip + ":" + std::to_string(s.port) + T("  \xC2\xB7  the phone shows 6 digits", "  \xC2\xB7  il telefono mostra 6 cifre"), s.port});
        v.push_back({3, "", T("Type the IP and port by hand", "Inserisci IP e porta a mano"), T("If the phone does not show up here", "Se il telefono non compare qui"), 0});
        v.push_back({4, "", T("How to turn on wireless debugging", "Come attivare il debug wireless"), T("Developer options, step by step", "Opzioni sviluppatore, passo per passo"), 0});
        return v;
    }

    // ---- drawing: the connect page
    void ak_backdrop(gfx::DrawList &list) const
    {
        list.rounded_rect({0, 0, 1920, 1080}, 0, sc_col(0x05121a));
        list.glow({560, -420, 760, 420}, 210, 430, sc_col(0x3ddc84, 0.16f));
        list.glow({1500, 820, 460, 360}, 180, 420, sc_col(0x12c2a3, 0.20f));
    }
    void ak_logo(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        const float w = ui::text(list, f.semibold, "Android", 96, 90, 30, kWhite);
        ui::text(list, f.regular, "Link", 96 + w + 9, 90, 30, kWhite.with_alpha(0.7f));
    }
    void ak_draw_pair(gfx::DrawList &list, bool overlay) const
    {
        const ui::Fonts &f = context_.fonts;
        if (overlay) list.rounded_rect({0, 0, 1920, 1080}, 0, sc_col(0x05121a, 0.97f));
        else ak_backdrop(list);
        if (overlay) ak_backdrop(list);
        ak_logo(list);
        std::string status;
        { std::lock_guard<std::mutex> lk(ak_mx_); status = ak_status_; }
        const int st = ak_state_.load();
        sc_bigtitle(list, overlay ? T("PAIR ANOTHER PHONE", "ABBINA UN ALTRO TELEFONO") : T("CONNECT YOUR PHONE", "COLLEGA IL TELEFONO"), 232);
        ui::text(list, f.regular, T("Only once. Nothing to install on the phone (Android 11 or newer).", "Una volta sola. Sul telefono non si installa niente (Android 11 o successivo)."), 100, 282, 25, kWhite.with_alpha(0.7f));
        // the QR on white
        const Rect q{96, 318, 560, 560};
        list.shadow(q, 30, 40, Color::rgb(0x000000, 0.45f));
        list.rounded_rect(q, 30, kWhite);
        if (ak_qr_size_ > 0)
        {
            const float cell = std::floor(480.0f / (ak_qr_size_ + 2));
            const float side = cell * ak_qr_size_, ox = q.x + (q.w - side) / 2, oy = q.y + (q.h - side) / 2;
            for (int y = 0; y < ak_qr_size_; ++y)
                for (int x = 0; x < ak_qr_size_; ++x)
                    if (ak_qr_mod_[static_cast<std::size_t>(y * ak_qr_size_ + x)]) list.rounded_rect({ox + x * cell, oy + y * cell, cell + 0.5f, cell + 0.5f}, 0, sc_col(0x0b1418));
        }
        // the status under the QR
        {
            const bool bad = st == 4, good = st == 3, work = st == 1 || st == 2;
            const std::string t = !status.empty() ? status : !ak_ready_.load() ? std::string(T("Starting the helper...", "Avvio dell'aiutante...")) : std::string(T("Waiting for the phone to scan the code...", "In attesa che il telefono inquadri il codice..."));
            const Color c = bad ? sc_col(0xff8a8a) : good ? sc_col(0x7ee8a1) : work ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.7f);
            const float pulse = 0.5f + 0.5f * std::sin(clock_ * 5.0f);
            list.circle(110, 922, 7, bad ? sc_col(0xff8a8a) : good ? sc_col(0x3ddc84) : sc_col(0x3ddc84, work ? 0.4f + 0.6f * pulse : 0.35f));
            ui::paragraph(list, f.semibold, t, 130, 930, 21, 1100, 28, c, 2);
        }
        // how to, next to the QR
        ui::text(list, f.semibold, T("On the phone", "Sul telefono"), 720, 352, 26, kWhite);
        const char *steps[3][2] = {
            {T("Developer options", "Opzioni sviluppatore"), T("Settings > About phone > tap Build number 7 times", "Impostazioni > Info sul telefono > 7 tocchi su Numero build")},
            {T("Wireless debugging", "Debug wireless"), T("Developer options > Wireless debugging > on", "Opzioni sviluppatore > Debug wireless > attivo")},
            {T("Pair device with QR code", "Abbina dispositivo con codice QR"), T("and point the camera at this code: the rest is automatic", "e inquadra questo codice: il resto e' automatico")}};
        for (int i = 0; i < 3; ++i)
        {
            const float y = 408 + i * 84.0f;
            const char num[2] = {static_cast<char>('1' + i), 0};
            list.circle(744, y - 10, 22, sc_col(0x3ddc84, 0.18f));
            ui::text(list, f.semibold, num, 744, y - 1, 22, sc_col(0x7ee8a1), gfx::Align::center);
            ui::text(list, f.semibold, steps[i][0], 786, y - 8, 23, kWhite);
            ui::text(list, f.regular, steps[i][1], 786, y + 22, 18, kWhite.with_alpha(0.6f));
        }
        // other ways
        ui::text(list, f.semibold, T("Other ways", "Altri modi"), 720, 676, 25, kWhite);
        if (ak_scanning_.load()) ui::text(list, f.regular, T("looking on the network...", "ricerca sulla rete..."), 1824, 676, 18, kWhite.with_alpha(0.45f), gfx::Align::right);
        const std::vector<AkRow> rows = ak_rows();
        const int n = static_cast<int>(rows.size());
        const int off = std::max(0, std::min(ak_psel_ - 2, n - 3));
        for (int i = off; i < n && i < off + 3; ++i)
        {
            const AkRow &r = rows[static_cast<std::size_t>(i)];
            const Rect rr{720, 696 + (i - off) * 88.0f, 1104, 78};
            const bool foc = !ak_keypad_ && !ak_manual_ && i == ak_psel_;
            list.rounded_rect(rr, 20, r.kind == 1 ? sc_col(0x3ddc84, foc ? 0.20f : 0.12f) : kWhite.with_alpha(foc ? 0.08f : 0.04f));
            ui::text(list, f.semibold, r.title, rr.x + 26, rr.y + 36, 22, kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, r.sub, 17, 860), rr.x + 26, rr.y + 62, 17, kWhite.with_alpha(0.6f));
            if (foc)
            {
                sc_btn(list, ui::Button::cross, rr.x + rr.w - 60, rr.cy(), 32);
                sc_focus(list, rr, 20);
            }
        }
        if (ak_keypad_) ak_draw_keypad(list);
        if (ak_manual_) ak_draw_manual(list);
    }
    void ak_draw_keypad(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020a0e, 0.72f));
        const Rect p{560, 110, 800, 860};
        list.shadow(p, 36, 60, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(p, 36, sc_col(0x0b1f27));
        list.bordered_rect(p, 36, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
        ui::text(list, sc_tf(), T("PAIRING CODE", "CODICE DI ABBINAMENTO"), p.cx(), p.y + 92, 60, kWhite, gfx::Align::center, 1.0f);
        ui::text(list, f.regular, std::string(T("The 6 digits on the phone  \xC2\xB7  ", "Le 6 cifre sul telefono  \xC2\xB7  ")) + ak_kp_ip_ + ":" + std::to_string(ak_kp_port_), p.cx(), p.y + 132, 20, kWhite.with_alpha(0.6f), gfx::Align::center);
        // the six digits: same width as the keypad below, aligned on the panel's centre
        const float sw = 96, sg = 14, sx = p.cx() - (6 * sw + 5 * sg) / 2;
        for (int i = 0; i < 6; ++i)
        {
            const Rect b{sx + i * (sw + sg), p.y + 166, sw, 118};
            const bool cur = static_cast<int>(ak_code_.size()) == i;
            list.rounded_rect(b, 20, kWhite.with_alpha(cur ? 0.12f : 0.06f));
            list.bordered_rect(b, 20, Color::rgb(0x000000, 0.0f), cur ? 3.0f : 1.5f, cur ? sc_col(0x3ddc84) : kWhite.with_alpha(0.15f));
            if (i < static_cast<int>(ak_code_.size()))
            {
                const char d[2] = {ak_code_[static_cast<std::size_t>(i)], 0};
                ui::text(list, sc_tf(), d, b.cx(), b.y + 86, 72, kWhite, gfx::Align::center);
            }
        }
        // the keypad: 1 2 3 / 4 5 6 / 7 8 9 / delete 0 OK
        static const char *keys[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "\xE2\x8C\xAB", "0", "OK"};
        const float kw = 200, kh = 104, kg = 16, kx = p.cx() - (3 * kw + 2 * kg) / 2, ky = p.y + 318;
        for (int i = 0; i < 12; ++i)
        {
            const int cx = i % 3, cy = i / 3;
            const Rect b{kx + cx * (kw + kg), ky + cy * (kh + kg), kw, kh};
            const bool foc = cx == ak_kx_ && cy == ak_ky_;
            const bool ok = i == 11, full = ak_code_.size() == 6;
            list.rounded_rect(b, 22, ok ? (full ? sc_col(0x3ddc84) : kWhite.with_alpha(0.06f)) : foc ? kWhite : kWhite.with_alpha(0.07f));
            const Color tc = ok ? (full ? sc_col(0x062b16) : kWhite.with_alpha(0.35f)) : foc ? sc_col(0x05121a) : kWhite;
            if (i == 9) ui::text(list, f.semibold, T("Delete", "Cancella"), b.cx(), b.cy() + 9, 24, tc, gfx::Align::center);
            else ui::text(list, i == 11 ? f.semibold : sc_tf(), keys[i], b.cx(), b.cy() + (i == 11 ? 10.0f : 22.0f), i == 11 ? 28.0f : 60.0f, tc, gfx::Align::center);
            if (foc && ok) sc_focus(list, b, 22);
        }
        ui::text(list, f.regular, T("The code goes by itself at the sixth digit", "Il codice parte da solo alla sesta cifra"), p.cx(), p.y + p.h - 34, 19, kWhite.with_alpha(0.5f), gfx::Align::center);
    }
    void ak_draw_manual(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020a0e, 0.72f));
        const Rect p{460, 220, 1000, 600};
        list.shadow(p, 36, 60, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(p, 36, sc_col(0x0b1f27));
        list.bordered_rect(p, 36, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
        ui::text(list, sc_tf(), T("BY HAND", "A MANO"), p.x + 52, p.y + 96, 60, kWhite, gfx::Align::left, 1.0f);
        ui::text(list, f.regular, T("IP and port as the phone shows them in Wireless debugging", "IP e porta come li mostra il telefono in Debug wireless"), p.x + 52, p.y + 136, 20, kWhite.with_alpha(0.6f));
        const char *lab[2] = {T("IP address", "Indirizzo IP"), T("Port", "Porta")};
        const std::string val[2] = {ak_mip_.empty() ? std::string("192.168.1.") : ak_mip_, ak_mport_.empty() ? std::string("-----") : ak_mport_};
        for (int i = 0; i < 2; ++i)
        {
            const Rect r{p.x + 52, p.y + 168 + i * 112.0f, p.w - 104, 96};
            const bool foc = ak_mzone_ == i;
            list.rounded_rect(r, 22, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            ui::text(list, f.regular, lab[i], r.x + 26, r.y + 34, 18, kWhite.with_alpha(0.6f));
            ui::text(list, f.semibold, val[i], r.x + 26, r.y + 74, 30, (i == 0 ? ak_mip_.empty() : ak_mport_.empty()) ? kWhite.with_alpha(0.35f) : kWhite);
            if (foc) sc_focus(list, r, 22);
        }
        const char *bt[2] = {T("Pair with the code", "Abbina con il codice"), T("Connect only", "Collega soltanto")};
        float bx = p.x + 52;
        for (int i = 0; i < 2; ++i)
        {
            const float w = sc_w(f.semibold, bt[i], 22) + 60;
            const Rect b{bx, p.y + 420, w, 66};
            const bool foc = ak_mzone_ == 2 + i;
            list.rounded_rect(b, 33, i == 0 ? sc_col(0x3ddc84) : kWhite.with_alpha(0.1f));
            ui::text(list, f.semibold, bt[i], b.cx(), b.y + 42, 22, i == 0 ? sc_col(0x062b16) : kWhite, gfx::Align::center);
            if (foc) sc_focus(list, b, 33);
            bx += w + 18;
        }
        ui::text(list, f.regular, T("Pairing port: under \"Pair device with pairing code\". Connection port: at the top of Wireless debugging.",
                                    "Porta di abbinamento: sotto \"Abbina dispositivo con codice\". Porta di collegamento: in cima a Debug wireless."),
                 p.x + 52, p.y + 540, 17, kWhite.with_alpha(0.5f));
    }

    // ---- input: the connect page
    void ak_keypad_press(int i, app::Feedback &feedback)
    {   // 0..8 = 1..9, 9 delete, 10 = 0, 11 OK
        if (i == 9) { if (!ak_code_.empty()) ak_code_.pop_back(); feedback.play(audio::Cue::back, 0.7f); return; }
        if (i == 11) { if (ak_code_.size() == 6) { ak_keypad_ = false; ak_pair(ak_kp_ip_, ak_kp_port_, ak_code_, false); } else feedback.play(audio::Cue::error, 0.7f); return; }
        if (ak_code_.size() >= 6) return;
        ak_code_.push_back(i == 10 ? '0' : static_cast<char>('1' + i));
        feedback.play(audio::Cue::focus, 0.9f);
        if (ak_code_.size() == 6)
        {   // the sixth digit sends it
            ak_keypad_ = false;
            ak_pair(ak_kp_ip_, ak_kp_port_, ak_code_, false);
        }
    }
    void ak_pair_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (ak_result_.exchange(0) == 2)
        {   // connected: the apps
            ak_pair_on_ = false;
            ak_keypad_ = ak_manual_ = false;
            if (ak_pair_overlay_) { ab_loaded_ = false; ab_load(); }
            else bp_reload_root();
            return;
        }
        ak_pair_tick();
        if (ak_keypad_)
        {
            if (input.is_pressed(Action::back)) { ak_keypad_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
            if (input.is_pressed(Action::west)) { ak_keypad_press(9, feedback); return; }
            if (input.is_pressed(Action::north)) { kbd_title_ = T("Pairing code (6 digits)", "Codice di abbinamento (6 cifre)"); kbd_secret_ = false; kbd_open(276, feedback, ak_code_); return; }
            if (input.nav == Direction::left && ak_kx_ > 0) { --ak_kx_; feedback.play(audio::Cue::focus, 0.6f); }
            if (input.nav == Direction::right && ak_kx_ < 2) { ++ak_kx_; feedback.play(audio::Cue::focus, 0.6f); }
            if (input.nav == Direction::up && ak_ky_ > 0) { --ak_ky_; feedback.play(audio::Cue::focus, 0.6f); }
            if (input.nav == Direction::down && ak_ky_ < 3) { ++ak_ky_; feedback.play(audio::Cue::focus, 0.6f); }
            if (input.is_pressed(Action::confirm)) ak_keypad_press(ak_ky_ * 3 + ak_kx_, feedback);
            return;
        }
        if (ak_manual_)
        {
            if (input.is_pressed(Action::back)) { ak_manual_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
            if (input.nav == Direction::up && ak_mzone_ > 0) { ak_mzone_ = ak_mzone_ >= 2 ? 1 : ak_mzone_ - 1; feedback.play(audio::Cue::focus, 0.7f); }
            if (input.nav == Direction::down && ak_mzone_ < 2) { ++ak_mzone_; feedback.play(audio::Cue::focus, 0.7f); }
            if (input.nav == Direction::right && ak_mzone_ == 2) { ak_mzone_ = 3; feedback.play(audio::Cue::focus, 0.7f); }
            if (input.nav == Direction::left && ak_mzone_ == 3) { ak_mzone_ = 2; feedback.play(audio::Cue::focus, 0.7f); }
            if (input.is_pressed(Action::confirm))
            {
                if (ak_mzone_ == 0) { kbd_title_ = T("The phone's IP address", "Indirizzo IP del telefono"); kbd_secret_ = false; kbd_open(277, feedback, ak_mip_); return; }
                if (ak_mzone_ == 1) { kbd_title_ = T("Port", "Porta"); kbd_secret_ = false; kbd_open(278, feedback, ak_mport_); return; }
                const int port = std::atoi(ak_mport_.c_str());
                if (ak_mip_.empty() || port <= 0) { ak_set_status(T("Write the IP address and the port", "Scrivi l'indirizzo IP e la porta"), 4); feedback.play(audio::Cue::error, 0.8f); return; }
                ak_manual_ = false;
                if (ak_mzone_ == 2) { ak_kp_ip_ = ak_mip_; ak_kp_port_ = port; ak_code_.clear(); ak_kx_ = 1; ak_ky_ = 0; ak_keypad_ = true; }
                else ak_connect(ak_mip_, port);
                feedback.play(audio::Cue::select, 0.8f);
            }
            return;
        }
        if (input.is_pressed(Action::back))
        {
            if (ak_pair_overlay_) { ak_pair_on_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); }
            return;   // on its own page: Circle closes Android Link
        }
        if (input.is_pressed(Action::north)) { ak_new_qr(); ak_set_status(T("New code: scan it again", "Nuovo codice: inquadralo di nuovo"), 0); feedback.play(audio::Cue::select, 0.8f); return; }
        if (input.is_pressed(Action::west)) { bp_exec({T("Wireless debugging", "Debug wireless"), "", "ms:and:help"}, feedback); return; }
        const std::vector<AkRow> rows = ak_rows();
        const int n = static_cast<int>(rows.size());
        if (input.nav == Direction::up && ak_psel_ > 0) { --ak_psel_; feedback.play(audio::Cue::focus, 0.7f); }
        if (input.nav == Direction::down && ak_psel_ + 1 < n) { ++ak_psel_; feedback.play(audio::Cue::focus, 0.7f); }
        ak_psel_ = std::clamp(ak_psel_, 0, std::max(0, n - 1));
        if (input.is_pressed(Action::confirm) && n > 0)
        {
            const AkRow r = rows[static_cast<std::size_t>(ak_psel_)];
            feedback.play(audio::Cue::select, 0.8f);
            if (r.kind == 1) ak_connect(r.ip, r.port);
            else if (r.kind == 2) { ak_kp_ip_ = r.ip; ak_kp_port_ = r.port; ak_code_.clear(); ak_kx_ = 1; ak_ky_ = 0; ak_keypad_ = true; }
            else if (r.kind == 3) { ak_manual_ = true; ak_mzone_ = 0; std::lock_guard<std::mutex> lk(ak_mx_); if (ak_mip_.empty()) ak_mip_ = ak_saved_ip_; }
            else bp_exec({T("Wireless debugging", "Debug wireless"), "", "ms:and:help"}, feedback);
        }
    }
    void ak_kbd_commit(int target, const std::string &t_in, app::Feedback &feedback)
    {
        std::string t;
        for (char c : t_in) if (c != ' ' && c != '\n') t.push_back(c);
        if (target == 276)
        {   // the code from the system keyboard: digits only
            std::string d;
            for (char c : t) if (c >= '0' && c <= '9' && d.size() < 6) d.push_back(c);
            ak_code_ = d;
            if (ak_code_.size() == 6) { ak_keypad_ = false; ak_pair(ak_kp_ip_, ak_kp_port_, ak_code_, false); }
            return;
        }
        if (target == 277) { ak_mip_ = t; ak_mzone_ = 1; return; }
        if (target == 278)
        {
            std::string d;
            for (char c : t) if (c >= '0' && c <= '9' && d.size() < 5) d.push_back(c);
            ak_mport_ = d;
            ak_mzone_ = 2;
            (void)feedback;
        }
    }
