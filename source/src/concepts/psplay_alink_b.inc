    // ======================= v1.005 b97: Android Link "B - Specchio" (+ A's command pill while playing) =======================
    // Included inside class PsPlay (psplay.cpp). The three phases with the phone drawn on the screen:
    //   1 Connect: the phone shows its Wireless debugging screen with the row to tap (pairing ap_*, same zones: IP, port,
    //     code, buttons), a TV linked on the same Wi-Fi, the 6-digit boxes;
    //   2 Choose: the phone shows its home screen with the apps (library ab_*: grid instead of the row), the chosen app's
    //     details on the right, the last sessions on the TV (alink_history.txt);
    //   3 Play: the game full screen; A's command pill shows the control modes, the help of the mode, how to leave, and a
    //     small phone with its battery (draw_alink calls al_session_hud).
    // State and logic stay the pairing / library / session ones: this file only draws and moves the focus.
    struct AbHist { std::string pkg; long long when = 0, secs = 0; int mode = 0; };
    std::vector<AbHist> ab_hist_;   // guarded by bp_mx_: the last sessions on the TV, newest first, one per app
    mutable long long al_fps_pv_ = -1;
    mutable float al_fps_t_ = 0.0f, al_fps_ = 0.0f;

    static Color al_vi(float a = 1.0f) { return Color::rgb(0xb388ff, a); }      // the violet of B
    static Color al_ink() { return Color::rgb(0x1a0f33); }                     // text on violet
    void al_backdrop(gfx::DrawList &list) const
    {
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x0d0b14));
        list.glow({300, 300, 560, 560}, 280, 420, Color::rgb(0x7c4dff, 0.20f));
        list.glow({1540, 40, 300, 240}, 140, 380, Color::rgb(0x3ddc84, 0.13f));
    }
    // "Android Link", the three phases as dots, a line on the right
    void al_topbar(gfx::DrawList &list, int phase, const std::string &right) const
    {
        const ui::Fonts &f = context_.fonts;
        ui::text(list, f.display, "Android Link", 96, 88, 30, kWhite);
        float x = 96 + f.display.measure("Android Link", ui::scaled_size(30)) + 44;
        const char *names[3] = {T("Connect", "Collega"), T("Choose", "Scegli"), T("Play", "Gioca")};
        for (int i = 0; i < 3; ++i)
        {
            const bool on = i == phase, done = i < phase;
            if (on) list.glow({x - 2, 72, 18, 18}, 9, 12, al_vi(0.5f));
            list.circle(x + 7, 81, 7, on ? al_vi() : done ? Color::rgb(0x3ddc84) : kWhite.with_alpha(0.2f));
            x += 24;
            x += ui::text(list, on ? f.semibold : f.regular, names[i], x, 88, 20, on ? kWhite : kWhite.with_alpha(0.45f)) + 26;
        }
        if (!right.empty()) ui::text(list, f.regular, bp_fit(f.regular, right, 21, 700), 1824, 88, 21, kWhite.with_alpha(0.75f), gfx::Align::right);
    }
    // the phone's body; returns its screen
    Rect al_phone(gfx::DrawList &list, const Rect &r) const
    {
        list.shadow(r, 64, 50, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(r, 64, Color::rgb(0x15121f));
        list.bordered_rect(r.inset(6), 58, Color::rgb(0x000000, 0.0f), 6.0f, Color::rgb(0x2a2538));
        list.bordered_rect(r.inset(1), 63, Color::rgb(0x000000, 0.0f), 2.0f, Color::rgb(0x3a3450));
        return r.inset(22);
    }
    float al_pill(gfx::DrawList &list, float x, float y, const std::string &t, bool primary, bool focus, bool play = false) const
    {   // B's buttons: violet when primary, the white ring when focused
        const ui::Fonts &f = context_.fonts;
        const float h = 76, tw = f.semibold.measure(t, ui::scaled_size(23));
        const float w = tw + 68 + (play ? 30.0f : 0.0f);
        const Rect r{x, y, w, h};
        if (focus) list.bordered_rect(r.inset(-8), h / 2 + 8, Color::rgb(0x000000, 0.0f), 4.0f, kWhite);
        list.rounded_rect(r, h / 2, primary ? al_vi() : kWhite.with_alpha(0.08f));
        const Color tc = primary ? al_ink() : kWhite;
        float tx = x + 34;
        if (play)
        {
            const float cy = r.cy(), t3[6] = {tx, cy - 10, tx, cy + 10, tx + 17, cy};
            list.polygon(t3, 3, tc);
            tx += 30;
        }
        ui::text(list, f.semibold, t, tx, y + 47, 23, tc);
        return w;
    }
    void al_app_icon(gfx::DrawList &list, const Rect &r, const std::string &pkg, float radius) const
    {   // the Play Store icon (cache), else a colour and the initials
        const std::string iu = ab_icon(pkg);
        const std::uint32_t it = iu.empty() ? 0 : psplay::CoverCache::get().texture(iu);
        if (it) list.image(it, r, gfx::kFullUv, kWhite, radius);
        else
        {
            const Color hc = bp_hue(pkg);
            list.gradient_rect(r, radius, gfx::mix(hc, kWhite, 0.22f), gfx::mix(hc, Color::rgb(0x000000), 0.25f));
            ui::text(list, context_.fonts.semibold, bp_initials(ab_name(pkg), 2), r.cx(), r.cy() + r.h * 0.13f, r.h * 0.36f, kWhite, gfx::Align::center);
        }
    }

    // ---------------------------------------------------------------- phase 1: connect
    void ap_draw_b(gfx::DrawList &list, bool overlay) const
    {
        const ui::Fonts &f = context_.fonts;
        if (!overlay) { al_backdrop(list); al_topbar(list, 0, std::string()); }
        else
        {   // over the Phone tab: the library dims and the pairing takes the screen
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x0d0b14, 0.94f));
            al_topbar(list, 0, std::string());
        }
        std::string st, fip;
        bool good = false;
        int fport = 0;
        {
            std::lock_guard<std::mutex> lk(bp_mx_);
            st = ap_status_;
            good = ap_good_;
            for (const auto &s : ap_found_)
                if (ap_step_ == 0 ? s.pairing : !s.pairing) { fip = s.ip; fport = s.port; }
            if (fip.empty() && !ap_found_.empty()) fip = ap_found_.front().ip;
        }
        const bool pair = ap_step_ == 0;
        // left: what to do
        ui::paragraph(list, f.display, pair ? T("The phone shows you a code", "Il telefono ti mostra un codice") : T("Now connect the phone", "Ora collega il telefono"),
                      96, 200, 58, 560, 64, kWhite, 3);
        ui::paragraph(list, f.regular, pair ? T("On the phone, in Wireless debugging, tap the highlighted row: a 6-digit code appears. Type it here on the right.",
                                                "Sul telefono, in Debug wireless, tocca la riga evidenziata: compare un codice di 6 cifre. Scrivilo qui a destra.")
                                            : T("Paired. IP address and port are at the top of Wireless debugging: PS Play looks for them, else type them here.",
                                                "Abbinato. Indirizzo IP e porta sono in cima a Debug wireless: PS Play li cerca da solo, altrimenti scrivili qui."),
                      96, 360, 23, 560, 34, kWhite.with_alpha(0.66f), 4);
        const char *steps[3] = {T("Developer options: tap Build number 7 times", "Opzioni sviluppatore: 7 tocchi su Numero build"),
                                T("Turn on Wireless debugging", "Accendi Debug wireless"),
                                pair ? T("Pair with a code and type the 6 digits", "Abbina con codice e scrivi le 6 cifre") : T("Connect with IP address and port", "Collega con indirizzo IP e porta")};
        for (int i = 0; i < 3; ++i)
        {
            const float y = 540 + i * 66.0f;
            const bool cur = i == 2;
            list.circle(114, y - 8, 18, cur ? al_vi() : al_vi(0.22f));
            const char n[2] = {static_cast<char>('1' + i), 0};
            ui::text(list, f.semibold, n, 114, y - 1, 18, cur ? al_ink() : Color::rgb(0xd1c4ff), gfx::Align::center);
            ui::paragraph(list, f.regular, steps[i], 148, y, 21, 500, 28, kWhite.with_alpha(0.85f), 2);
        }
        ui::text(list, f.regular, T("Nothing to install on the phone  \xC2\xB7  Android 11 or newer", "Sul telefono non si installa niente  \xC2\xB7  Android 11 o successivo"),
                 96, 800, 19, kWhite.with_alpha(0.5f));
        // the phone with its Wireless debugging screen
        const Rect s = al_phone(list, {700, 120, 420, 800});
        list.rounded_rect(s, 46, Color::rgb(0xf3f1f8));
        list.circle(s.cx(), s.y + 20, 8, Color::rgb(0x000000));
        const Color dark = Color::rgb(0x1b1630), mute = Color::rgb(0x6b6585), line = Color::rgb(0xe3e0ea);
        ui::text(list, f.semibold, T("Wireless debugging", "Debug wireless"), s.x + 26, s.y + 86, 26, dark);
        const std::string addr = (fip.empty() ? (ap_ip_.empty() ? std::string("192.168.x.x") : ap_ip_) : fip) + ":" + (ap_cport_ > 0 ? std::to_string(ap_cport_) : std::string("....."));
        const std::string model = ab_model_.empty() ? std::string(T("your phone", "il tuo telefono")) : ab_model_;
        struct Row { const char *t, *s; float h; };
        const Row rows[4] = {{T("Use wireless debugging", "Usa debug wireless"), T("On", "Attivo"), 70},
                             {T("Device name", "Nome dispositivo"), nullptr, 70},
                             {T("IP address and port", "Indirizzo IP e porta"), nullptr, 70},
                             {T("Pair device with pairing code", "Abbina dispositivo con codice di abbinamento"), T("Tap here", "Tocca qui"), 96}};
        float ry = s.y + 112;
        for (int i = 0; i < 4; ++i)
        {
            const Rect rr{s.x, ry, s.w, rows[i].h};
            const bool hl = (pair && i == 3) || (!pair && i == 2);
            if (hl) { list.rounded_rect(rr, 0, Color::rgb(0xe6dbff)); list.rounded_rect({rr.x, rr.y, 6, rr.h}, 0, Color::rgb(0x7c4dff)); }
            ui::paragraph(list, hl ? f.semibold : f.regular, rows[i].t, s.x + 26, ry + 30, 19, s.w - 110, 24, dark, 2);
            const std::string sub = rows[i].s ? std::string(rows[i].s) : i == 1 ? model : addr;
            ui::text(list, f.regular, bp_fit(f.regular, sub, 15, s.w - 60), s.x + 26, ry + rows[i].h - 14, 15, mute);
            if (i == 0)
            {   // the switch, on
                list.rounded_rect({s.x + s.w - 72, ry + 22, 46, 26}, 13, Color::rgb(0x7c4dff));
                list.circle(s.x + s.w - 39, ry + 35, 10, kWhite);
            }
            list.rounded_rect({s.x, ry + rows[i].h - 1, s.w, 1}, 0, line);
            ry += rows[i].h;
        }
        if (pair)
        {   // the dialog the phone opens: where the code is
            const Rect d{s.x + 4, ry + 14, s.w - 8, 214};
            list.shadow(d, 26, 26, Color::rgb(0x1e143c, 0.35f));
            list.rounded_rect(d, 26, kWhite);
            ui::text(list, f.semibold, T("Pair with device", "Abbina con il dispositivo"), d.x + 24, d.y + 40, 19, dark);
            ui::text(list, f.regular, T("Wi-Fi pairing code", "Codice di abbinamento Wi-Fi"), d.x + 24, d.y + 66, 15, mute);
            ui::text(list, f.semibold, "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2   \xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2", d.x + 24, d.y + 122, 44, Color::rgb(0x4527a0));
            ui::text(list, f.regular, T("IP address and port", "Indirizzo IP e porta"), d.x + 24, d.y + 160, 15, mute);
            ui::text(list, f.semibold, (fip.empty() ? std::string("192.168.x.x") : fip) + ":" + (pair && fport > 0 ? std::to_string(fport) : std::string(".....")), d.x + 24, d.y + 186, 17, dark);
        }
        // the TV, linked on the same Wi-Fi
        const Rect tv{1360, 150, 400, 236};
        list.shadow(tv, 22, 30, Color::rgb(0x000000, 0.5f));
        list.rounded_rect(tv, 22, Color::rgb(0x15121f));
        list.bordered_rect(tv.inset(4), 18, Color::rgb(0x000000, 0.0f), 7.0f, Color::rgb(0x2a2538));
        list.rounded_rect({tv.cx() - 60, tv.y + tv.h + 6, 120, 24}, 10, Color::rgb(0x2a2538));
        ui::text(list, f.semibold, "PS5  \xC2\xB7  PS Play", tv.cx(), tv.cy() + 9, 24, kWhite.with_alpha(0.75f), gfx::Align::center);
        for (int k = 0; k < 8; ++k) list.rounded_rect({1132 + k * 28.0f, 265, 18, 6}, 3, al_vi());
        {
            const std::string lt = T("same Wi-Fi network", "stessa rete Wi-Fi");
            const float lw = f.regular.measure(lt, ui::scaled_size(19)) + 32;
            list.rounded_rect({1150, 290, lw, 40}, 20, Color::rgb(0x7c4dff, 0.18f));
            ui::text(list, f.regular, lt, 1166, 317, 19, Color::rgb(0xd1c4ff));
        }
        // right: the status, IP / port, the code, the buttons
        if (st.empty())
        {
            if (!fip.empty()) { st = std::string(T("Phone found on the network  \xC2\xB7  ", "Telefono trovato sulla rete  \xC2\xB7  ")) + fip; good = true; }
            else if (ap_scanning_) st = T("Looking for the phone on the network...", "Ricerca del telefono sulla rete...");
        }
        if (!st.empty())
        {
            const Color sc = good ? Color::rgb(0x7ee8a1) : ap_busy_ || ap_scanning_ ? kWhite.with_alpha(0.65f) : Color::rgb(0xff7b8a);
            float sx = 1180;
            if (good) { bp_check(list, sx, 452, sc); sx += 28; }
            ui::text(list, f.regular, bp_fit(f.regular, st, 21, 640), sx, 452, 21, sc);
        }
        auto field = [&](float x, float w, const char *lab, const std::string &v, bool foc) {
            const Rect r{x, 474, w, 78};
            list.rounded_rect(r, 18, kWhite.with_alpha(foc ? 0.12f : 0.06f));
            if (foc) list.bordered_rect(r.inset(-4), 22, Color::rgb(0x000000, 0.0f), 4.0f, kWhite);
            ui::text(list, f.regular, lab, r.x + 20, r.y + 28, 17, kWhite.with_alpha(0.6f));
            ui::text(list, f.semibold, bp_fit(f.semibold, v, 25, w - 40), r.x + 20, r.y + 62, 25, kWhite);
        };
        field(1180, 400, T("IP address", "Indirizzo IP"), ap_ip_.empty() ? std::string("192.168.1.") : ap_ip_, ap_zone_ == 0);
        field(1600, 224, pair ? T("Port", "Porta") : T("Connection port", "Porta di collegamento"), ap_port_.empty() ? std::string("-----") : ap_port_, ap_zone_ == 1);
        float by = 600;
        if (pair)
        {
            ui::text(list, f.regular, T("The 6 digits you see on the phone", "Le 6 cifre che vedi sul telefono"), 1180, 604, 21, kWhite.with_alpha(0.75f));
            for (int i = 0; i < 6; ++i)
            {
                const Rect b{1180 + i * 104.0f, 622, 92, 108};
                const bool foc = ap_zone_ == 2 && i == ap_box_;
                list.rounded_rect(b, 22, kWhite.with_alpha(foc ? 0.12f : 0.07f));
                if (foc) list.bordered_rect(b, 22, Color::rgb(0x000000, 0.0f), 4.0f, kWhite);
                const char d[2] = {ap_code_.size() > static_cast<std::size_t>(i) ? ap_code_[static_cast<std::size_t>(i)] : '0', 0};
                ui::text(list, f.display, d, b.cx(), b.y + 74, 52, kWhite, gfx::Align::center);
            }
            by = 760;
        }
        const float w0 = al_pill(list, 1180, by, pair ? T("Pair and connect", "Abbina e collega") : T("Connect", "Collega"), true, ap_zone_ == 3 && ap_btn_ == 0);
        al_pill(list, 1180 + w0 + 18, by, pair ? T("Skip", "Salta") : T("Pair again", "Abbina di nuovo"), false, ap_zone_ == 3 && ap_btn_ == 1);
        sc_btn(list, ui::Button::square, 1180, by + 112, 30);
        ui::text(list, f.regular, T("How to turn on wireless debugging", "Come attivare il debug wireless"), 1222, by + 120, 20, kWhite.with_alpha(0.7f));
        if (pair) ui::text(list, f.regular, T("Skip: already paired, connect only", "Salta: gia' abbinato, collega soltanto"), 1180, by + 160, 18, kWhite.with_alpha(0.45f));
    }

    // ---------------------------------------------------------------- phase 2: choose
    void ab_draw_b(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::string model, batt, freeb;
        std::set<std::string> mapped, touch;
        std::map<std::string, std::pair<long long, long long>> sizes;
        std::vector<AbHist> hist;
        std::vector<std::pair<std::string, long long>> apks;
        {
            std::lock_guard<std::mutex> lk(bp_mx_);
            model = ab_model_; batt = ab_batt_; freeb = ab_free_;
            mapped = ab_mapped_; touch = ab_touch_; sizes = ab_size_; hist = ab_hist_; apks = ab_apks_;
        }
        al_backdrop(list);
        std::string right = model;
        if (!batt.empty()) right += "  \xC2\xB7  " + batt;
        if (!freeb.empty()) right += "  \xC2\xB7  " + freeb + T(" free", " liberi");
        al_topbar(list, 1, right.empty() ? std::string(T("Connecting...", "Collegamento...")) : right);
        const int vt = ab_vtab();
        {   // the tabs (L1/R1), over the details
            const char *tabs[3] = {T("Games", "Giochi"), T("Apps", "App"), T("Phone", "Telefono")};
            const int cur = ab_tab_ == 3 ? 2 : ab_tab_ == 2 ? -1 : std::min(ab_tab_, 1);
            float x = 640;
            for (int i = 0; i < 3; ++i)
            {
                const bool on = i == cur;
                const float w = f.semibold.measure(tabs[i], ui::scaled_size(21)) + 44;
                list.rounded_rect({x, 120, w, 46}, 23, on ? kWhite : kWhite.with_alpha(0.06f));
                ui::text(list, on ? f.semibold : f.regular, tabs[i], x + w / 2, 151, 21, on ? Color::rgb(0x0d0b14) : kWhite.with_alpha(0.7f), gfx::Align::center);
                x += w + 10;
            }
            if (!ab_filter_.empty()) ui::text(list, f.regular, std::string(T("Filter: ", "Filtro: ")) + ab_filter_, 1824, 151, 20, Color::rgb(0xffd166), gfx::Align::right);
        }
        if (vt == 2)
        {   // installing from the PS5: the .apk files and the OBB copy, as a list
            ui::text(list, f.display, T("Install from the PS5", "Installa dalla PS5"), 96, 280, 64, kWhite);
            ui::text(list, f.regular, T(".apk files in /data/ps_play/apk and on USB drives", "File .apk in /data/ps_play/apk e sulle chiavette USB"), 96, 330, 23, kWhite.with_alpha(0.65f));
            const int nr = static_cast<int>(apks.size()) + 1;
            const int asel = std::clamp(ab_asel_, 0, nr - 1);
            const int top = std::max(0, asel - 5);
            for (int i = top; i < nr && i < top + 6; ++i)
            {
                const Rect r{96, 380 + (i - top) * 96.0f, 1300, 84};
                const bool foc = i == asel;
                list.rounded_rect(r, 22, kWhite.with_alpha(foc ? 0.09f : 0.04f));
                if (foc) list.bordered_rect(r.inset(-4), 26, Color::rgb(0x000000, 0.0f), 4.0f, kWhite);
                const bool apk = i < static_cast<int>(apks.size());
                const std::string t = apk ? apks[static_cast<std::size_t>(i)].first.substr(apks[static_cast<std::size_t>(i)].first.rfind('/') + 1) : std::string(T("Copy a game's OBB folder", "Copia la cartella OBB di un gioco"));
                const std::string sub = apk ? psplay::ms::alink::human_size(apks[static_cast<std::size_t>(i)].second) + "  \xC2\xB7  " + apks[static_cast<std::size_t>(i)].first.substr(0, apks[static_cast<std::size_t>(i)].first.rfind('/'))
                                            : std::string(T("Android/obb folders on the PS5 and on USB drives", "Cartelle Android/obb sulla PS5 e sulle chiavette USB"));
                ui::text(list, f.semibold, bp_fit(f.semibold, t, 25, 1000), r.x + 28, r.y + 38, 25, kWhite);
                ui::text(list, f.regular, bp_fit(f.regular, sub, 18, 1000), r.x + 28, r.y + 66, 18, kWhite.with_alpha(0.55f));
                if (foc) al_pill(list, r.x + r.w - 200, r.y + 4, apk ? T("Install", "Installa") : T("Open", "Apri"), true, false);
            }
            bp_note(list);
            bp_menu_draw(list);
            return;
        }
        const std::vector<std::string> apps = ab_apps();
        const int n = static_cast<int>(apps.size());
        const int sel = std::clamp(ab_sel_, 0, std::max(0, n - 1));
        const std::string pkg = sel < n ? apps[static_cast<std::size_t>(sel)] : std::string();
        // the phone: its home screen with the apps
        const Rect s = al_phone(list, {120, 128, 420, 800});
        list.gradient_rect(s, 46, Color::rgb(0x3b2f72), Color::rgb(0x120f22));
        list.circle(s.cx(), s.y + 20, 8, Color::rgb(0x000000));
        {
            const std::time_t now = std::time(nullptr);
            std::tm lt{};
            localtime_r(&now, &lt);
            char hm[8];
            std::snprintf(hm, sizeof hm, "%02d:%02d", lt.tm_hour, lt.tm_min);
            ui::text(list, f.display, hm, s.cx(), s.y + 116, 60, kWhite, gfx::Align::center);
            static const char *wd_it[7] = {"domenica", "luned\xC3\xAC", "marted\xC3\xAC", "mercoled\xC3\xAC", "gioved\xC3\xAC", "venerd\xC3\xAC", "sabato"};
            static const char *wd_en[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
            static const char *mo_it[12] = {"gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto", "settembre", "ottobre", "novembre", "dicembre"};
            static const char *mo_en[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
            const std::string date = std::string(T(wd_en[lt.tm_wday], wd_it[lt.tm_wday])) + " " + std::to_string(lt.tm_mday) + " " + T(mo_en[lt.tm_mon], mo_it[lt.tm_mon]);
            ui::text(list, f.regular, date, s.cx(), s.y + 150, 17, kWhite.with_alpha(0.7f), gfx::Align::center);
        }
        if (n == 0)
        {
            const char *t = !ab_loaded_ ? T("Reading the phone...", "Lettura del telefono...")
                          : !ab_filter_.empty() ? T("Nothing matches the filter", "Niente corrisponde al filtro") : vt == 0 ? T("No games on the phone", "Nessun gioco sul telefono") : T("No apps on the phone", "Nessuna app sul telefono");
            ui::paragraph(list, f.regular, t, s.cx(), s.y + 300, 20, s.w - 60, 28, kWhite.with_alpha(0.7f), 3, gfx::Align::center);
        }
        const float cw = (s.w - 32) / 4, icon = 74, step = 108, top = s.y + 196;
        const int rows_vis = static_cast<int>((s.y + s.h - 24 - top) / step);
        const int first_row = std::max(0, sel / 4 - (rows_vis - 1));
        list.push_clip(s);
        for (int i = first_row * 4; i < n && i < (first_row + rows_vis) * 4; ++i)
        {
            const float cx = s.x + 16 + (i % 4) * cw + cw / 2, y = top + (i / 4 - first_row) * step;
            const Rect r{cx - icon / 2, y, icon, icon};
            const bool foc = i == sel && ab_zone_ == 0;
            const std::string &p = apps[static_cast<std::size_t>(i)];
            if (foc) list.push_transform(1.08f, r.cx(), r.cy(), 0, 0);
            al_app_icon(list, r, p, 20);
            if (foc) { list.bordered_rect(r.inset(-6), 26, Color::rgb(0x000000, 0.0f), 4.0f, kWhite); list.pop_transform(); }
            ui::text(list, f.regular, bp_fit(f.regular, ab_name(p), 14, cw - 6), cx, y + icon + 22, 14, kWhite.with_alpha(0.85f), gfx::Align::center);
        }
        list.pop_clip();
        if (pkg.empty()) { bp_note(list); bp_menu_draw(list); return; }
        // the details of the chosen app
        const bool tc = vt == 0 && touch.count(pkg);
        std::string lab = tc ? T("Game  \xC2\xB7  touch only: use the mapped keys", "Gioco  \xC2\xB7  solo touch: usa i tasti mappati")
                        : vt == 0 ? T("Game  \xC2\xB7  on your phone", "Gioco  \xC2\xB7  sul tuo telefono") : T("App  \xC2\xB7  on your phone", "App  \xC2\xB7  sul tuo telefono");
        ui::text(list, f.semibold, lab, 640, 232, 21, tc ? Color::rgb(0xffd166) : Color::rgb(0xd1c4ff));
        ui::text(list, f.display, bp_fit(f.display, ab_name(pkg), 92, 1180), 634, 330, 92, kWhite);
        std::string desc = tc ? T("Put the DualSense buttons on points of the screen (Mapped keys), then press Cross: it opens on the TV.",
                                  "Assegna i tasti del DualSense ai punti dello schermo (Tasti mappati), poi premi Croce: si apre sulla TV.")
                         : vt == 0 ? T("It runs on your phone, on a screen of its own at TV size: the DualSense becomes its controller. Press Cross and it opens on the TV.",
                                       "Gira sul tuo telefono, su uno schermo tutto suo a misura di TV: il DualSense diventa il suo controller. Premi Croce e si apre sulla TV.")
                                   : T("It runs on your phone, on a screen of its own at TV size. The left stick moves the pointer, Cross touches.",
                                       "Gira sul tuo telefono, su uno schermo tutto suo a misura di TV. La levetta sinistra muove il puntatore, Croce tocca.");
        for (const auto &h : hist)
            if (h.pkg == pkg)
            {
                const char *md = h.mode == 1 ? T("Controller", "Controller") : h.mode == 2 ? T("Mapped keys", "Tasti mappati") : T("Pointer", "Puntatore");
                std::string w = ab_when(h.when);   // in the middle of a sentence: "ieri", not "Ieri"
                if (!w.empty() && w[0] >= 'A' && w[0] <= 'Z') w[0] = static_cast<char>(w[0] + 32);
                desc = std::string(T("Last played ", "Ultima partita ")) + w + "  \xC2\xB7  " + ab_dur(h.secs) + T(", mode ", ", modalita' ") + md + ". " + desc;
                break;
            }
        ui::paragraph(list, f.regular, desc, 640, 380, 23, 1150, 34, kWhite.with_alpha(0.66f), 2);
        float bx = 640;
        bx += al_pill(list, bx, 450, T("Play on the TV", "Gioca sulla TV"), true, ab_zone_ == 1 && ab_btn_ == 0, true) + 18;
        bx += al_pill(list, bx, 450, T("Mapped keys", "Tasti mappati"), false, ab_zone_ == 1 && ab_btn_ == 1) + 18;
        al_pill(list, bx, 450, T("More", "Altro"), false, ab_zone_ == 1 && ab_btn_ == 2);
        // three numbers
        std::string v1 = "...", s1 = T("on the phone", "sul telefono");
        const auto sz = sizes.find(pkg);
        if (sz != sizes.end())
        {
            v1 = psplay::ms::alink::human_size(sz->second.first + sz->second.second);
            if (sz->second.second > 0) s1 = "app " + psplay::ms::alink::human_size(sz->second.first) + "  \xC2\xB7  OBB " + psplay::ms::alink::human_size(sz->second.second);
        }
        const std::string cards[3][2] = {{v1, s1},
                                         {mapped.count(pkg) ? std::string(T("Ready", "Pronta")) : std::string(T("None", "Nessuna")), T("key mapping", "mappatura dei tasti")},
                                         {batt.empty() ? std::string("\xE2\x80\x94") : batt, freeb.empty() ? std::string(T("battery", "batteria")) : std::string(T("battery  \xC2\xB7  ", "batteria  \xC2\xB7  ")) + freeb + T(" free", " liberi")}};
        const float cwid = (1184.0f - 36) / 3;
        for (int i = 0; i < 3; ++i)
        {
            const Rect r{640 + i * (cwid + 18), 566, cwid, 108};
            list.rounded_rect(r, 26, kWhite.with_alpha(0.05f));
            ui::text(list, f.display, bp_fit(f.display, cards[i][0], 38, r.w - 52), r.x + 26, r.y + 54, 38, kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, cards[i][1], 18, r.w - 52), r.x + 26, r.y + 86, 18, kWhite.with_alpha(0.55f));
        }
        // the last sessions on the TV
        const Rect hp{640, 696, 1184, 232};
        list.rounded_rect(hp, 26, kWhite.with_alpha(0.04f));
        ui::text(list, f.regular, T("Last sessions on the TV", "Ultime partite sulla TV"), hp.x + 26, hp.y + 36, 19, kWhite.with_alpha(0.55f));
        if (hist.empty())
            ui::text(list, f.regular, T("None yet: press Cross on a game and it opens on the TV", "Ancora nessuna: premi Croce su un gioco e si apre sulla TV"), hp.x + 26, hp.y + 90, 21, kWhite.with_alpha(0.7f));
        for (int i = 0; i < static_cast<int>(hist.size()) && i < 3; ++i)
        {
            const auto &h = hist[static_cast<std::size_t>(i)];
            const Rect r{hp.x + 12, hp.y + 52 + i * 58.0f, hp.w - 24, 54};
            const bool foc = ab_zone_ == 2 && ab_card_ == i;
            if (foc) { list.rounded_rect(r, 16, kWhite.with_alpha(0.08f)); list.bordered_rect(r.inset(-3), 19, Color::rgb(0x000000, 0.0f), 3.0f, kWhite); }
            al_app_icon(list, {r.x + 14, r.y + 5, 44, 44}, h.pkg, 12);
            ui::text(list, f.semibold, bp_fit(f.semibold, ab_name(h.pkg), 21, 600), r.x + 74, r.y + 35, 21, kWhite);
            ui::text(list, f.regular, ab_when(h.when) + "  \xC2\xB7  " + ab_dur(h.secs), r.x + r.w - 18, r.y + 35, 19, kWhite.with_alpha(0.55f), gfx::Align::right);
        }
        bp_note(list);
        bp_menu_draw(list);
    }
    // the library's focus: the phone's grid (4 columns), the buttons, the last sessions
    void ab_update_b(const InputFrame &input, app::Feedback &feedback)
    {
        if (ab_tab_ == 3) ab_tab_ = 0;   // the Phone sheet was closed some other way
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)) { bp_tab_step(2, input.is_pressed(Action::page_next) ? 1 : -1, feedback); return; }
        if (ab_tab_ == 2)
        {   // installing from the PS5: unchanged
            int na = 0;
            std::string path;
            {
                std::lock_guard<std::mutex> lk(bp_mx_);
                na = static_cast<int>(ab_apks_.size());
                if (ab_asel_ >= 0 && ab_asel_ < na) path = ab_apks_[static_cast<std::size_t>(ab_asel_)].first;
            }
            if (input.nav == Direction::up && ab_asel_ > 0) { --ab_asel_; feedback.play(audio::Cue::focus, 0.8f); }
            if (input.nav == Direction::down && ab_asel_ < na) { ++ab_asel_; feedback.play(audio::Cue::focus, 0.8f); }
            if (input.is_pressed(Action::confirm))
            {
                if (!path.empty()) bp_exec({path.substr(path.rfind('/') + 1), "", "ms:and:inst:" + path}, feedback);
                else bp_exec({T("Copy an OBB folder", "Copia una cartella OBB"), "", "ms:and:obbs"}, feedback);
                return;
            }
            if (input.is_pressed(Action::back)) { ab_tab_ = 0; page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); }
            return;
        }
        const std::vector<std::string> apps = ab_apps();
        const int n = static_cast<int>(apps.size());
        ab_sel_ = std::clamp(ab_sel_, 0, std::max(0, n - 1));
        const std::string pkg = ab_sel_ < n ? apps[static_cast<std::size_t>(ab_sel_)] : std::string();
        if (!pkg.empty() && !ab_sizing_ && ab_busy_.load() == 0 && clock_ - ab_sel_t_ > 0.5f && pkg != ab_size_req_)
        {
            bool have = false;
            { std::lock_guard<std::mutex> lk(bp_mx_); have = ab_size_.count(pkg) > 0; }
            ab_size_req_ = pkg;
            if (!have) ab_load_size(pkg);
        }
        int nh = 0;
        { std::lock_guard<std::mutex> lk(bp_mx_); nh = std::min<int>(3, static_cast<int>(ab_hist_.size())); }
        const int before = ab_sel_;
        auto mv = [&] { feedback.play(audio::Cue::focus, 0.8f); };
        if (input.is_pressed(Action::west)) { kbd_title_ = T("Search apps and games", "Cerca app e giochi"); kbd_secret_ = false; kbd_open(252, feedback, ab_filter_); return; }
        if (input.is_pressed(Action::menu)) { ab_options(pkg, feedback); return; }
        if (input.is_pressed(Action::jump_prev) || input.is_pressed(Action::jump_next))
        {   // two rows of the phone's screen
            ab_sel_ = std::clamp(ab_sel_ + (input.is_pressed(Action::jump_next) ? 8 : -8), 0, std::max(0, n - 1));
            ab_zone_ = 0;
            ab_sel_t_ = clock_;
            mv();
            return;
        }
        if (ab_zone_ == 0)
        {
            const int col = ab_sel_ % 4;
            if (input.nav == Direction::left && col > 0) { --ab_sel_; mv(); }
            if (input.nav == Direction::right)
            {
                if (col < 3 && ab_sel_ + 1 < n) { ++ab_sel_; mv(); }
                else if (!pkg.empty()) { ab_zone_ = 1; ab_btn_ = 0; mv(); }   // past the right edge: the buttons
            }
            if (input.nav == Direction::up && ab_sel_ >= 4) { ab_sel_ -= 4; mv(); }
            if (input.nav == Direction::down && ab_sel_ + 4 < n) { ab_sel_ += 4; mv(); }
            if (ab_sel_ != before) ab_sel_t_ = clock_;
            if (input.is_pressed(Action::confirm)) { if (!pkg.empty()) alink_open(pkg, feedback); return; }
            if (input.is_pressed(Action::back) && !ab_filter_.empty()) { ab_filter_.clear(); ab_sel_ = 0; page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); }
            return;   // Circle: the page closes
        }
        if (ab_zone_ == 1)
        {
            ab_btn_ = std::clamp(ab_btn_, 0, 2);
            if (input.nav == Direction::left) { if (ab_btn_ > 0) --ab_btn_; else ab_zone_ = 0; mv(); }
            if (input.nav == Direction::right && ab_btn_ < 2) { ++ab_btn_; mv(); }
            if (input.nav == Direction::down && nh > 0) { ab_zone_ = 2; ab_card_ = 0; mv(); }
            if (input.is_pressed(Action::confirm))
            {
                if (pkg.empty()) return;
                if (ab_btn_ == 0) alink_open(pkg, feedback);
                else bp_exec({"", "", ab_btn_ == 1 ? "keys" : "aopts"}, feedback);
                return;
            }
            if (input.is_pressed(Action::back)) { ab_zone_ = 0; page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); }
            return;
        }
        // the last sessions
        ab_card_ = std::clamp(ab_card_, 0, std::max(0, nh - 1));
        if (input.nav == Direction::up) { if (ab_card_ > 0) --ab_card_; else ab_zone_ = 1; mv(); }
        if (input.nav == Direction::down && ab_card_ + 1 < nh) { ++ab_card_; mv(); }
        if (input.nav == Direction::left) { ab_zone_ = 0; mv(); }
        if (input.is_pressed(Action::confirm) && nh > 0)
        {
            std::string p;
            { std::lock_guard<std::mutex> lk(bp_mx_); if (ab_card_ < static_cast<int>(ab_hist_.size())) p = ab_hist_[static_cast<std::size_t>(ab_card_)].pkg; }
            if (!p.empty()) alink_open(p, feedback);
            return;
        }
        if (input.is_pressed(Action::back)) { ab_zone_ = 1; page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); }
    }
    // the sessions on the TV: the newest first, one line per app (alink_end appends, ab_load reads)
    static void ab_hist_add(const std::string &pkg, long long when, long long secs, int mode)
    {
        const std::string path = psplay::dp("/data/ps_play/config/alink_history.txt");
        std::vector<std::string> lines;
        if (FILE *f = std::fopen(path.c_str(), "rb"))
        {
            char b[512];
            while (std::fgets(b, sizeof b, f)) { std::string l = b; while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back(); if (!l.empty()) lines.push_back(l); }
            std::fclose(f);
        }
        char nl[400];
        std::snprintf(nl, sizeof nl, "%s %lld %lld %d", pkg.c_str(), when, secs, mode);
        lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const std::string &l) { return l.compare(0, pkg.size() + 1, pkg + " ") == 0; }), lines.end());
        lines.insert(lines.begin(), nl);
        if (lines.size() > 10) lines.resize(10);
        if (FILE *f = std::fopen((path + ".part").c_str(), "wb"))
        {
            for (const auto &l : lines) std::fprintf(f, "%s\n", l.c_str());
            std::fclose(f);
            std::rename((path + ".part").c_str(), path.c_str());
        }
    }
    static std::vector<AbHist> ab_hist_read()
    {
        std::vector<AbHist> v;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/alink_history.txt"), "rb"))
        {
            char p[256];
            long long w = 0, s = 0;
            int m = 0;
            while (std::fscanf(f, "%255s %lld %lld %d", p, &w, &s, &m) == 4) v.push_back({p, w, s, m});
            std::fclose(f);
        }
        return v;
    }

    // ---------------------------------------------------------------- phase 3: play (A's pill, in B's colours)
    void al_session_hud(gfx::DrawList &list, float a, const char *help) const
    {
        const ui::Fonts &f = context_.fonts;
        // the frame rate, from the probe's video frame counter (MSTATE every 2 s)
        const long long pv = alink_pv_.load();
        if (pv >= 0 && pv != al_fps_pv_)
        {
            if (al_fps_pv_ >= 0 && clock_ > al_fps_t_ + 0.5f) al_fps_ = static_cast<float>(pv - al_fps_pv_) / (clock_ - al_fps_t_);
            al_fps_pv_ = pv;
            al_fps_t_ = clock_;
        }
        const char *modes[4] = {T("Pointer", "Puntatore"), T("Controller", "Controller"), T("Mapped keys", "Tasti mappati"), T("Edit mapping", "Modifica")};
        float segw[4], segs = 0;
        for (int i = 0; i < 4; ++i) { segw[i] = f.semibold.measure(modes[i], ui::scaled_size(21)) + 44; segs += segw[i] + (i ? 6.0f : 0.0f); }
        const std::string lab = T("Control", "Controllo");
        char fps[32] = "";
        if (al_fps_ > 1.0f) std::snprintf(fps, sizeof fps, "%.0f fps", static_cast<double>(al_fps_));
        const std::string leave = T("hold: leave", "tieni premuto: esci");
        const float tpw = ui::button_width(ui::Button::touchpad, 30);
        const float lw = f.semibold.measure(lab, ui::scaled_size(21)), fw = fps[0] ? f.regular.measure(fps, ui::scaled_size(19)) : 0.0f;
        const float ew = f.regular.measure(leave, ui::scaled_size(19));
        const float w = 26 + lw + 22 + segs + 12 + 26 + (fps[0] ? fw + 26 : 0.0f) + tpw + 10 + ew + 26;
        const Rect r{960 - w / 2, 890, w, 80};
        list.shadow(r, 40, 40, Color::rgb(0x000000, 0.4f * a));
        list.rounded_rect(r, 40, Color::rgb(0x0d0b14, 0.86f * a));
        float x = r.x + 26;
        x += ui::text(list, f.semibold, lab, x, r.y + 48, 21, kWhite.with_alpha(a)) + 22;
        list.rounded_rect({x - 6, r.y + 10, segs + 12, 60}, 30, kWhite.with_alpha(0.06f * a));
        for (int i = 0; i < 4; ++i)
        {
            const bool on = i == alink_mode_;
            if (on) list.rounded_rect({x, r.y + 14, segw[i], 52}, 26, al_vi(a));
            ui::text(list, on ? f.semibold : f.regular, modes[i], x + segw[i] / 2, r.y + 48, 21, on ? al_ink().with_alpha(a) : kWhite.with_alpha(0.72f * a), gfx::Align::center);
            x += segw[i] + 6;
        }
        x += 6 + 26;
        if (fps[0]) x += ui::text(list, f.regular, fps, x, r.y + 47, 19, kWhite.with_alpha(0.6f * a)) + 26;
        ui::draw_button(list, context_.fonts, ui::GlyphStyle::dark(), ui::Button::touchpad, x, r.cy(), 30);
        ui::text(list, f.regular, leave, x + tpw + 10, r.y + 47, 19, kWhite.with_alpha(0.6f * a));
        // what the mode does, over the pill
        const float hw = f.regular.measure(help, ui::scaled_size(20)) + 48;
        list.rounded_rect({960 - hw / 2, 830, hw, 46}, 23, Color::rgb(0x0d0b14, 0.7f * a));
        ui::text(list, f.regular, help, 960, 861, 20, kWhite.with_alpha(0.88f * a), gfx::Align::center);
        // B's small phone: which one, its battery
        std::string model, batt;
        { std::lock_guard<std::mutex> lk(bp_mx_); model = ab_model_; batt = ab_batt_; }
        const Rect ph{1700, 56, 150, 250};
        list.rounded_rect(ph, 30, Color::rgb(0x15121f, 0.92f * a));
        list.bordered_rect(ph.inset(3), 27, Color::rgb(0x000000, 0.0f), 5.0f, Color::rgb(0x2a2538, a));
        ui::text(list, f.regular, bp_fit(f.regular, model.empty() ? std::string("Android") : model, 15, 124), ph.cx(), ph.y + 40, 15, kWhite.with_alpha(0.6f * a), gfx::Align::center);
        const int pct = std::atoi(batt.c_str());
        ui::text(list, f.display, batt.empty() ? std::string("\xE2\x80\x94") : batt, ph.cx(), ph.y + 112, 34, kWhite.with_alpha(a), gfx::Align::center);
        ui::text(list, f.regular, T("battery", "batteria"), ph.cx(), ph.y + 140, 15, kWhite.with_alpha(0.6f * a), gfx::Align::center);
        const Rect bt{ph.cx() - 30, ph.y + 162, 60, 26};
        list.bordered_rect(bt, 7, Color::rgb(0x000000, 0.0f), 3.0f, kWhite.with_alpha(0.7f * a));
        if (pct > 0) list.rounded_rect({bt.x + 4, bt.y + 4, std::max(4.0f, (bt.w - 8) * std::min(pct, 100) / 100.0f), bt.h - 8}, 3, (pct <= 15 ? Color::rgb(0xff7b8a) : Color::rgb(0x3ddc84)).with_alpha(a));
        ui::text(list, f.regular, T("on the TV", "sulla TV"), ph.cx(), ph.y + 222, 15, kWhite.with_alpha(0.6f * a), gfx::Align::center);
    }

    // ---------------------------------------------------------------- b97: "Project from the phone" (Miracast over the network)
    // Over the library: the receiver is on while this sheet is open (mc_sheet_); when a phone starts projecting, mc_tick opens
    // the player. Per brand, where the projection is on the phone and how to get its desktop.
    void al_mc_draw(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x0d0b14, 0.9f));
        const Rect pn{210, 180, 1500, 700};
        list.shadow(pn, 40, 50, Color::rgb(0x000000, 0.5f));
        list.rounded_rect(pn, 40, Color::rgb(0x15121f));
        list.bordered_rect(pn, 40, Color::rgb(0x000000, 0.0f), 1.5f, al_vi(0.35f));
        const int st = mc_state_.load();
        std::string peer, seen, err;
        { std::lock_guard<std::mutex> lk(mc_mx_); peer = mc_peer_; seen = mc_seen_; err = mc_err_; }
        ui::text(list, f.semibold, "MIRACAST", pn.x + 64, pn.y + 84, 20, al_vi(), gfx::Align::left, 3.0f);
        ui::text(list, f.display, T("Project from the phone", "Proietta dal telefono"), pn.x + 60, pn.y + 160, 56, kWhite);
        // the state: a dot and a line
        const Color sc = st >= 2 ? Color::rgb(0x3ddc84) : st == 1 ? al_vi() : !err.empty() ? Color::rgb(0xff7b8a) : kWhite.with_alpha(0.5f);
        const std::string sl = st == 3 ? std::string(T("Projecting from ", "Proiezione da ")) + peer
                             : st == 2 ? std::string(T("Connecting ", "Collegamento di ")) + peer + "..."
                             : st == 1 ? std::string(T("Ready: the PS5 shows as \"PS5 (PS Play)\" on this network", "Pronto: la PS5 compare come \"PS5 (PS Play)\" su questa rete"))
                             : !err.empty() ? err : std::string(T("Starting the receiver...", "Avvio del ricevitore..."));
        list.circle(pn.x + 72, pn.y + 222, 9, sc);
        ui::text(list, f.regular, bp_fit(f.regular, sl, 24, pn.w - 160), pn.x + 96, pn.y + 231, 24, kWhite.with_alpha(0.9f));
        if (st == 1 && !seen.empty() && clock_ - mc_seen_t_ < 120.0f)
            ui::text(list, f.regular, std::string(T("A device looked for a receiver on the network: ", "Un dispositivo ha cercato un ricevitore sulla rete: ")) + seen,
                     pn.x + 96, pn.y + 266, 20, Color::rgb(0x7ee8a1));
        // per brand: where to project, how to get the desktop
        const char *brand[3] = {"Samsung", "Honor", "Xiaomi"};
        const char *how[3] = {T("Quick panel > Smart View > PS5 (PS Play). For the desktop: the DeX tile in the quick panel, then the PS5.",
                                "Pannello rapido > Smart View > PS5 (PS Play). Per il desktop: il riquadro DeX nel pannello rapido, poi la PS5."),
                              T("Settings > More connections > Wireless projection > PS5 (PS Play), then choose Desktop mode.",
                                "Impostazioni > Altre connessioni > Proiezione wireless > PS5 (PS Play), poi scegli Modalit\xC3\xA0 desktop."),
                              T("Settings > Connection & sharing > Cast > PS5 (PS Play).",
                                "Impostazioni > Connessione e condivisione > Trasmetti > PS5 (PS Play).")};
        const float cw = (pn.w - 128 - 2 * 24) / 3;
        for (int i = 0; i < 3; ++i)
        {
            const Rect c{pn.x + 64 + i * (cw + 24), pn.y + 310, cw, 190};
            list.rounded_rect(c, 26, kWhite.with_alpha(0.05f));
            ui::text(list, f.semibold, brand[i], c.x + 28, c.y + 50, 26, kWhite);
            ui::paragraph(list, f.regular, how[i], c.x + 28, c.y + 94, 20, c.w - 56, 29, kWhite.with_alpha(0.75f), 5);
        }
        ui::paragraph(list, f.regular, T("Over the Wi-Fi network, without Wi-Fi Direct: it works with the phones that also look for receivers on the network. "
                                         "If \"PS5 (PS Play)\" does not show, that phone looks only over Wi-Fi Direct. The phone and the PS5 must be on the same network.",
                                         "Sulla rete Wi-Fi, senza Wi-Fi Direct: funziona con i telefoni che cercano i ricevitori anche sulla rete. "
                                         "Se \"PS5 (PS Play)\" non compare, quel telefono cerca solo via Wi-Fi Direct. Telefono e PS5 devono essere sulla stessa rete."),
                      pn.x + 64, pn.y + 548, 20, pn.w - 128, 30, kWhite.with_alpha(0.55f), 3);
        sc_btn(list, ui::Button::circle, pn.x + 64, pn.y + 640, 30);
        ui::text(list, f.regular, T("Close (the receiver turns off if nothing is projecting)", "Chiudi (il ricevitore si spegne se non c'e' una proiezione)"), pn.x + 106, pn.y + 648, 20, kWhite.with_alpha(0.7f));
    }
    void al_mc_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::back)) { mc_sheet_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); }
    }
