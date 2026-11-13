# v8.14 (b): the app side of the phone companion
#  - Remote: the WebUI saved the pressed buttons in g_webui_pad_bits but nothing in the app read
#    them, so the existing WebUI remote never worked. Now each new press becomes a button press.
#  - Keyboard: text sent from the phone goes into the open keyboard and confirms it; with no
#    keyboard open it is kept and pre-filled the next time one opens.
#  - Now playing: title, path/URL, position and length go to /api/now once a second.
#  - Alerts: download finished, install started, torrent complete -> /api/events.
#  - Settings > System > "Phone app" (setting 62): QR to open /phone on the phone.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, 'extern "C" { extern volatile int g_fm_progress; }',
        'extern "C" { extern volatile int g_fm_progress; }\n'
        'extern "C" { extern volatile std::uint32_t g_webui_pad_bits; } // v8.14: WebUI remote')

# remote + keyboard + now playing, every frame
s = rep(s, '''            poll_pad_cmd();''', '''            poll_pad_cmd();''')
s = rep(s, '''        standby_tick();    // v8.13: rest mode when every download is done''',
        '''        standby_tick();    // v8.13: rest mode when every download is done
        phone_tick();      // v8.14: remote, keyboard and now playing from the phone''')
s = rep(s, '''    InputFrame merge_pad(const InputFrame &in) const
    {''', '''    // ---- v8.14: phone companion ----
    std::uint32_t webui_pad_last_ = 0;
    std::string phone_clip_;
    double phone_now_t_ = 0;
    std::set<int> done_notified_;
    bool done_seeded_ = false;
    void phone_tick()
    {
        // remote: a newly pressed button (rising edge) becomes one press
        const std::uint32_t bits = g_webui_pad_bits;
        const std::uint32_t edge = bits & ~webui_pad_last_;
        webui_pad_last_ = bits;
        if (edge)
        {
            static const struct { std::uint32_t m; Action a; } kMap[] = {
                {0x0010, Action::up}, {0x0040, Action::down}, {0x0080, Action::left}, {0x0020, Action::right},
                {0x4000, Action::confirm}, {0x2000, Action::back}, {0x8000, Action::west}, {0x1000, Action::north},
                {0x0008, Action::menu}, {0x0400, Action::page_prev}, {0x0800, Action::page_next},
                {0x0100, Action::jump_prev}, {0x0200, Action::jump_next}};
            for (const auto &k : kMap)
                if (edge & k.m) pad_inject_ |= action_bit(k.a);
        }
        // keyboard text from the phone
        char txt[1024];
        if (pp_webui_take_text(txt, sizeof(txt)))
        {
            if (kbd_open_)
            {
                kbd_text_ = txt;
                app::Feedback &fb = feedback_ref();
                kbd_commit(fb);
            }
            else
            {
                phone_clip_ = txt;
                store_note_ = std::string(T("Text from the phone saved: it fills the next keyboard",
                                            "Testo dal telefono salvato: riempie la prossima tastiera"));
            }
        }
        // now playing, once a second
        if (clock_ - phone_now_t_ >= 1.0)
        {
            phone_now_t_ = clock_;
            const bool vid = page_ == Page::video && playing_;
            pp_webui_set_now(vid ? media_name_.c_str() : "", vid ? media_path_.c_str() : "",
                             vid ? static_cast<int>(video_.position()) : 0,
                             vid ? static_cast<int>(video_.duration()) : 0, vid ? 1 : 0);
        }
    }
    InputFrame merge_pad(const InputFrame &in) const
    {''')
# feedback reference for kbd_commit from phone_tick: keep the last one seen in update()
s = rep(s, '''    void kbd_commit(app::Feedback &feedback)
    {''', '''    app::Feedback *feedback_last_ = nullptr; // v8.14: for actions started from the phone
    app::Feedback &feedback_ref() { return *feedback_last_; }
    void kbd_commit(app::Feedback &feedback)
    {''')
s = rep(s, '''        dl_tick(feedback); // v7.13: motore download e torrent dell'ELF''',
        '''        feedback_last_ = &feedback; // v8.14
        dl_tick(feedback); // v7.13: motore download e torrent dell'ELF''')
# a keyboard opened with no initial text gets the phone text
s = rep(s, '''    void kbd_open(int target, app::Feedback &feedback, const std::string &initial = std::string())
    {''', '''    void kbd_open(int target, app::Feedback &feedback, const std::string &initial_in = std::string())
    {
        std::string initial = initial_in; // v8.14: text sent from the phone fills the next keyboard
        if (initial.empty() && !phone_clip_.empty())
        {
            initial = phone_clip_;
            phone_clip_.clear();
        }''')
# alerts
s = rep(s, '''                PPL_I("dl", "auto-install %s -> rc=%d", dest.c_str(), rc);''',
        '''                PPL_I("dl", "auto-install %s -> rc=%d", dest.c_str(), rc);
                if (rc == 0) pp_webui_push_event((std::string("Installing: ") + d.label).c_str()); // v8.14''')
s = rep(s, '''            const pp_dl_info &d = items[i];
            // v8.12: install a finished .pkg on its own''', '''            const pp_dl_info &d = items[i];
            if (d.state == PP_DL_DONE && !done_notified_.count(d.id)) // v8.14: phone alert
            {
                done_notified_.insert(d.id);
                if (done_seeded_) pp_webui_push_event((std::string("Download finished: ") + d.label).c_str());
            }
            // v8.12: install a finished .pkg on its own''')
s = rep(s, '''        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = items[i];
            if (d.state == PP_DL_DONE && !done_notified_.count(d.id)) // v8.14: phone alert''',
        '''        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = items[i];
            if (d.state == PP_DL_DONE && !done_notified_.count(d.id)) // v8.14: phone alert''')
s = rep(s, '''            for (int sl : done) tor_sess_forget(sl);''', '''            for (int sl : done)
            {
                pp_bt_dl_status tst{};
                if (psplay::bt_slot_status(sl, &tst) == 0) // v8.14: phone alert
                    pp_webui_push_event((std::string("Torrent complete: ") + tst.name).c_str());
                tor_sess_forget(sl);
            }''')

# setting 62 + QR kind 2
s = rep(s, '''            {T("Rest when downloads finish", "Riposo a fine download"), &standby_after_, 0, 1, kOnOff}, // v8.13''',
        '''            {T("Rest when downloads finish", "Riposo a fine download"), &standby_after_, 0, 1, kOnOff}, // v8.13
            {T("Phone app", "App per il telefono"), &phone_row_, 0, 0, kJbNames},                  // v8.14''')
s = rep(s, '''            {20, 49, 57, 58, 59, 60, 61, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.13: + 58-61)''',
        '''            {20, 49, 62, 57, 58, 59, 60, 61, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.14: + 62)''')
s = rep(s, '''        Row rows[62]; // v8.10: logs, news; v8.11: night; v8.12: install; v8.13: debrid, hours, limit, rest''',
        '''        Row rows[63]; // v8.10..v8.13 + v8.14: phone app''')
s = rep(s, '''        rows[58] = {T("Debrid accounts", "Account debrid"), ""}; // v8.13''',
        '''        rows[62] = {T("Phone app", "App per il telefono"), ""}; // v8.14
        std::snprintf(rows[62].value, 32, "%s", T("Open", "Apri"));
        rows[58] = {T("Debrid accounts", "Account debrid"), ""}; // v8.13''')
s = rep(s, '''            else if (settings_sel_ == 58) // v8.13: debrid keys from the phone''',
        '''            else if (settings_sel_ == 62) // v8.14: phone app
            {
                logqr_open_ = true;
                qr_kind_ = 2;
                feedback.play(audio::Cue::modal_open, 0.85f);
            }
            else if (settings_sel_ == 58) // v8.13: debrid keys from the phone''')
s = rep(s, '''    int debrid_row_ = 0, dl_hours_ = 0, dl_limit_ = 0, standby_after_ = 0, qr_kind_ = 0;''',
        '''    int debrid_row_ = 0, dl_hours_ = 0, dl_limit_ = 0, standby_after_ = 0, qr_kind_ = 0;
    int phone_row_ = 0; // v8.14''')
s = rep(s, '''            ui::text(ol, fonts.display, qr_kind_ == 1 ? T("Debrid accounts", "Account debrid")
                                                       : T("Send logs to phone", "Invia i log al telefono"),
                     card.cx(), card.y + 76, 38, kWhite, gfx::Align::center);
            const std::string url = webpanel_.url() + (qr_kind_ == 1 ? "/svc#debrid" : "/logs.tar");''',
        '''            ui::text(ol, fonts.display, qr_kind_ == 2 ? T("Phone app", "App per il telefono")
                                       : qr_kind_ == 1 ? T("Debrid accounts", "Account debrid")
                                                       : T("Send logs to phone", "Invia i log al telefono"),
                     card.cx(), card.y + 76, 38, kWhite, gfx::Align::center);
            const std::string url = webpanel_.url() + (qr_kind_ == 2 ? "/phone" : qr_kind_ == 1 ? "/svc#debrid" : "/logs.tar");''')
s = rep(s, '''                          qr_kind_ == 1
                              ? T("Scan it and paste your Real-Debrid, AllDebrid or Premiumize API key: "''',
        '''                          qr_kind_ == 2
                              ? T("Scan it to open PS Play on your phone: remote, keyboard, now playing and alerts. "
                                  "Add it to the home screen to keep it like an app.",
                                  "Scansionalo per aprire PS Play sul telefono: telecomando, tastiera, in riproduzione e "
                                  "avvisi. Aggiungilo alla schermata home per tenerlo come un'app.")
                          : qr_kind_ == 1
                              ? T("Scan it and paste your Real-Debrid, AllDebrid or Premiumize API key: "''')
s = rep(s, '''            PPL_I("dl", "risolutore: serve il browser per %s", blabel.c_str());
            dl_dirty_ = true;
        }
    }''', '''            PPL_I("dl", "risolutore: serve il browser per %s", blabel.c_str());
            dl_dirty_ = true;
        }
        done_seeded_ = true; // v8.14: from now on finished downloads send a phone alert
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v814_b_phone_app: ok')
