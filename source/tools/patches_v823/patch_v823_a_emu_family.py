# v8.23 (a): emulators + family
# Emulators (touchpad menu):
#  - Fix: the menu let you select only 3 of its 4 entries without multi-disc games ("Exit" was
#    unreachable): navigation counted 3, drawing showed 4. Both now use one shared list.
#  - Save slot 1-5 (Left/Right on "Slot"): Save/Load in the menu and L3/R3 use it.
#  - Fast forward (x3) and CRT filter (scanlines and soft vignette) on/off.
# Family (Settings > System):
#  - 70 Parental PIN: when set, Shop, Cheats, IPTV and Settings ask for it once per session
#    (Settings too, otherwise the daily limit could simply be switched off).
#  - 71 Daily video limit (Off/30/60/90/120/180 min): when today's video time reaches it the
#    video pauses; with a PIN set, the PIN gives 30 more minutes.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# ================= emulator menu =================
s = rep(s, '''            int count = 3; // riprendi, salva, carica, esci (+ cambio disco se multi)
            if (emu_disc_next_.size() > 1)
                count = 5;
            if (input.nav == Direction::up)
                emu_menu_sel_ = (emu_menu_sel_ + count - 1) % count;
            else if (input.nav == Direction::down)
                emu_menu_sel_ = (emu_menu_sel_ + 1) % count;
            else if (delta && emu_menu_sel_ == 4 && emu_disc_next_.size() > 1)''', '''            // v8.23: one list for navigation and drawing (ids, see emu_menu_ids)
            const std::vector<int> ids = emu_menu_ids();
            const int count = emu_disc_next_.size() > 1 ? 5 : 3; // kept for the old exit test
            int at = 0;
            for (int k = 0; k < static_cast<int>(ids.size()); ++k)
                if (ids[static_cast<std::size_t>(k)] == emu_menu_sel_) at = k;
            if (input.nav == Direction::up)
                emu_menu_sel_ = ids[static_cast<std::size_t>((at + static_cast<int>(ids.size()) - 1) % static_cast<int>(ids.size()))];
            else if (input.nav == Direction::down)
                emu_menu_sel_ = ids[static_cast<std::size_t>((at + 1) % static_cast<int>(ids.size()))];
            else if (delta && emu_menu_sel_ == 5) // v8.23: save slot
                emu_slot_ = (emu_slot_ + delta + 5) % 5;
            else if (delta && emu_menu_sel_ == 4 && emu_disc_next_.size() > 1)''')
s = rep(s, '''                if (emu_menu_sel_ == 1)
                    emu_save_state_slot(emu_rom_path_.c_str(), 0);
                else if (emu_menu_sel_ == 2)
                    emu_load_state_slot(emu_rom_path_.c_str(), 0);
                else if (emu_menu_sel_ == 3 || (count == 5 && emu_menu_sel_ == 4))''', '''                if (emu_menu_sel_ == 1)
                    emu_save_state_slot(emu_rom_path_.c_str(), emu_slot_); // v8.23: chosen slot
                else if (emu_menu_sel_ == 2)
                    emu_load_state_slot(emu_rom_path_.c_str(), emu_slot_);
                else if (emu_menu_sel_ == 6) // v8.23: fast forward
                    emu_ff_ = !emu_ff_;
                else if (emu_menu_sel_ == 7) // v8.23: CRT filter
                    emu_crt_ = !emu_crt_;
                else if (emu_menu_sel_ == 5)
                    emu_slot_ = (emu_slot_ + 1) % 5;
                else if (emu_menu_sel_ == 3 || (count == 5 && emu_menu_sel_ == 4))''')
s = rep(s, '''            if (emu_save_state_slot(emu_rom_path_.c_str(), 0) == 0)
                store_note_ = T("State saved", "Stato salvato");''', '''            if (emu_save_state_slot(emu_rom_path_.c_str(), emu_slot_) == 0) // v8.23: chosen slot
                store_note_ = std::string(T("State saved in slot ", "Stato salvato nello slot ")) + std::to_string(emu_slot_ + 1);''')
s = rep(s, '''            if (emu_load_state_slot(emu_rom_path_.c_str(), 0) == 0)
                store_note_ = T("State loaded", "Stato caricato");''', '''            if (emu_load_state_slot(emu_rom_path_.c_str(), emu_slot_) == 0)
                store_note_ = std::string(T("State loaded from slot ", "Stato caricato dallo slot ")) + std::to_string(emu_slot_ + 1);''')
s = rep(s, '''        emu_run_frame();
        // audio del core nel mixer (48kHz stereo float)''', '''        emu_run_frame();
        if (emu_ff_ && !emu_menu_) { emu_run_frame(); emu_run_frame(); } // v8.23: fast forward x3
        // audio del core nel mixer (48kHz stereo float)''')
# drawing
s = rep(s, '''            const Rect p{660, 300, 600, 480};''', '''            const Rect p{660, 170, 600, 700}; // v8.23: more entries''')
s = rep(s, '''            const char *items[5] = {T("Resume", "Riprendi"), T("Save state", "Salva stato"),
                                    T("Load state", "Carica stato"),
                                    T("Exit", "Esci"),
                                    T("Switch disc", "Cambia disco")};
            float y = p.y + 100;
            const int n = multi ? 5 : 4;
            for (int i = 0; i < n; ++i)
            {''', '''            const char *items[8] = {T("Resume", "Riprendi"), T("Save state", "Salva stato"),
                                    T("Load state", "Carica stato"),
                                    T("Exit", "Esci"),
                                    T("Switch disc", "Cambia disco"),
                                    T("Slot", "Slot"), T("Fast forward", "Avanti veloce"),
                                    T("CRT filter", "Filtro CRT")};
            float y = p.y + 100;
            const std::vector<int> ids = emu_menu_ids(); // v8.23: same list as the navigation
            for (int i : ids)
            {''')
s = rep(s, '''                std::string label = items[i];
                if (multi && i == 4)''', '''                std::string label = items[i];
                if (i == 5) label += std::string(": ") + std::to_string(emu_slot_ + 1) + "  \\xE2\\x97\\x80 \\xE2\\x96\\xB6";
                if (i == 6) label += emu_ff_ ? ": ON" : ": OFF";
                if (i == 7) label += emu_crt_ ? ": ON" : ": OFF";
                if (multi && i == 4)''')
# CRT overlay after the emulator image
s = rep(s, '''        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);''', '''        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);
        if (emu_crt_) // v8.23: CRT filter - scanlines and a soft vignette
        {
            for (float yy = dst.y; yy < dst.y + dst.h; yy += 3.0f)
                list.rounded_rect({dst.x, yy, dst.w, 1.0f}, 0, Color::rgb(0x000000, 0.32f));
            list.gradient_rect({dst.x, dst.y, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.35f), Color::rgb(0x000000, 0.0f));
            list.gradient_rect({dst.x, dst.y + dst.h * 0.88f, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.35f));
        }''')
s = rep(s, '''    bool emu_menu_ = false;''', '''    bool emu_menu_ = false;
    int emu_slot_ = 0;      // v8.23: save slot 0-4 (shown as 1-5)
    bool emu_ff_ = false;   // v8.23: fast forward
    bool emu_crt_ = false;  // v8.23: CRT filter
    // menu entries in display order: resume, save, load, slot, fast forward, CRT, [disc], exit
    std::vector<int> emu_menu_ids() const
    {
        std::vector<int> v = {0, 1, 2, 5, 6, 7};
        if (emu_disc_next_.size() > 1) v.push_back(4);
        v.push_back(3);
        return v;
    }''')

# ================= family: PIN + daily limit =================
s = rep(s, '''            {T("Photo screensaver", "Salvaschermo con le foto"), &saver_on_, 0, 1, kOnOff},           // v8.21''',
        '''            {T("Photo screensaver", "Salvaschermo con le foto"), &saver_on_, 0, 1, kOnOff},           // v8.21
            {T("Parental PIN", "PIN genitori"), &tool_row_, 0, 0, kJbNames},                         // v8.23
            {T("Daily video limit", "Limite video giornaliero"), &day_limit_, 0, 5, nullptr},         // v8.23''')
s = rep(s, '''            {20, 49, 62, 68, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.21: + 69)''',
        '''            {20, 49, 62, 68, 70, 71, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.23: + 70, 71)''')
s = rep(s, '''        static const int k[kSetGroups][26] = { // v8.15: system group has 23 rows''',
        '''        static const int k[kSetGroups][30] = { // v8.23: system group has 27 rows''')
s = rep(s, '''        Row rows[70]; // v8.10..v8.16 + v8.21: photo screensaver''', '''        Row rows[72]; // v8.10..v8.21 + v8.23: PIN, daily limit''')
s = rep(s, '''        rows[69] = {T("Photo screensaver", "Salvaschermo con le foto"), ""}; // v8.21''', '''        rows[70] = {T("Parental PIN", "PIN genitori"), ""}; // v8.23
        std::snprintf(rows[70].value, 32, "%s", pin_.empty() ? T("Not set", "Non impostato") : T("Set", "Impostato"));
        rows[71] = {T("Daily video limit", "Limite video giornaliero"), ""};
        {
            static const char *const kDl[] = {"Off", "30 min", "60 min", "90 min", "120 min", "180 min"};
            std::snprintf(rows[71].value, 32, "%s", day_limit_ == 0 ? T("Off", "Nessuno") : kDl[std::clamp(day_limit_, 0, 5)]);
        }
        rows[69] = {T("Photo screensaver", "Salvaschermo con le foto"), ""}; // v8.21''')
s = rep(s, '''            else if (settings_sel_ == 68) stats_open(feedback);       // v8.16: your stats''',
        '''            else if (settings_sel_ == 68) stats_open(feedback);       // v8.16: your stats
            else if (settings_sel_ == 70)                              // v8.23: parental PIN
            {
                if (!pin_.empty() && !pin_ok_) { pin_ask(PinWhy::change, Page::settings, feedback); }
                else kbd_open(61, feedback);
            }''')
s = rep(s, '''            if (settings_sel_ == 69) // v8.21: photo screensaver''', '''            if (settings_sel_ == 71) // v8.23: daily video limit
                if (FILE *lf = std::fopen(psplay::dp("/data/ps_play/config/day_limit.txt"), "wb"))
                { std::fprintf(lf, "%d\\n", day_limit_); std::fclose(lf); }
            if (settings_sel_ == 69) // v8.21: photo screensaver''')
s = rep(s, '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "rb")) // v8.21''',
        '''            if (FILE *pf2 = std::fopen(psplay::dp("/data/ps_play/config/pin.txt"), "rb")) // v8.23
            { char pb[32] = {0}; if (std::fgets(pb, sizeof(pb), pf2)) { pb[std::strcspn(pb, "\\r\\n")] = 0; pin_ = pb; } std::fclose(pf2); }
            if (FILE *lf = std::fopen(psplay::dp("/data/ps_play/config/day_limit.txt"), "rb"))
            { int dv = 0; if (std::fscanf(lf, "%d", &dv) == 1) day_limit_ = std::clamp(dv, 0, 5); std::fclose(lf); }
            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "rb")) // v8.21''')
# keyboard targets 61 (new PIN) and 62 (enter PIN)
s = rep(s, '''        if (kbd_target_ == 60) // v8.18: global search''', '''        if (kbd_target_ == 61) // v8.23: set or remove the parental PIN
        {
            std::string p;
            for (char ch : q) if (ch >= '0' && ch <= '9') p += ch;
            if (!q.empty() && p.size() < 4)
            {
                store_note_ = T("The PIN needs at least 4 digits", "Il PIN deve avere almeno 4 cifre");
                return;
            }
            pin_ = p;
            if (pin_.empty()) ::remove(psplay::dp("/data/ps_play/config/pin.txt"));
            else if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/pin.txt"), "wb")) { std::fprintf(f, "%s\\n", pin_.c_str()); std::fclose(f); }
            pin_ok_ = !pin_.empty();
            store_note_ = pin_.empty() ? T("Parental PIN removed", "PIN genitori rimosso")
                                       : T("Parental PIN set: Shop, Cheats, IPTV and Settings ask for it", "PIN impostato: Shop, Cheats, IPTV e Impostazioni lo chiedono");
            return;
        }
        if (kbd_target_ == 62) // v8.23: PIN entered
        {
            if (q == pin_)
            {
                pin_ok_ = true;
                if (pin_why_ == PinWhy::more_time) { day_extra_ += 30 * 60; store_note_ = T("30 more minutes", "30 minuti in piu'"); }
                else if (pin_why_ == PinWhy::change) kbd_open(61, feedback);
                else open_page(pin_page_, feedback);
            }
            else
            {
                store_note_ = T("Wrong PIN", "PIN sbagliato");
                feedback.play(audio::Cue::error, 0.8f);
            }
            return;
        }
        if (kbd_target_ == 60) // v8.18: global search''')
# lock in open_page
s = rep(s, '''    void open_page(Page page, app::Feedback &feedback)
    {
        page_ = page;''', '''    void open_page(Page page, app::Feedback &feedback)
    {
        if (!pin_.empty() && !pin_ok_ && (page == Page::shop || page == Page::cheats || page == Page::iptv ||
                                          page == Page::settings)) // v8.23: settings too, or the limit could be switched off
        {
            pin_ask(PinWhy::open, page, feedback);
            return;
        }
        page_ = page;''')
# global search respects the lock
s = rep(s, '''        const GResult r = gsearch_res_[static_cast<std::size_t>(gsearch_sel_)];
        gsearch_open_ = false;''', '''        const GResult r = gsearch_res_[static_cast<std::size_t>(gsearch_sel_)];
        gsearch_open_ = false;
        if (!pin_.empty() && !pin_ok_ && (r.kind == 2 || r.kind == 3)) // v8.23: locked sections
        {
            pin_ask(PinWhy::open, r.kind == 2 ? Page::shop : Page::iptv, feedback);
            return;
        }''')
fam = r'''    // ================= v8.23: family =================
    enum class PinWhy { open, change, more_time };
    std::string pin_;
    bool pin_ok_ = false;
    PinWhy pin_why_ = PinWhy::open;
    Page pin_page_ = Page::home;
    int day_limit_ = 0;      // 0 off, 1..5 = 30/60/90/120/180 min
    long day_extra_ = 0;     // seconds added with the PIN today
    double day_acc_ = 0;     // unsaved seconds
    long day_secs_ = -1;     // seconds watched today (loaded lazily)
    char day_key_[16] = {0};
    void pin_ask(PinWhy why, Page page, app::Feedback &feedback)
    {
        pin_why_ = why;
        pin_page_ = page;
        store_note_ = T("Enter the parental PIN", "Inserisci il PIN genitori");
        kbd_open(62, feedback);
    }
    void day_limit_tick(double dt)
    {
        if (!(page_ == Page::video && playing_)) return;
        char key[16];
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::strftime(key, sizeof(key), "%Y-%m-%d", &lt);
        if (day_secs_ < 0 || std::strcmp(key, day_key_) != 0)
        {
            std::snprintf(day_key_, sizeof(day_key_), "%s", key);
            day_secs_ = 0;
            day_extra_ = 0;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/today.txt"), "rb"))
            {
                char k[16]; long v;
                if (std::fscanf(f, "%15s %ld", k, &v) == 2 && std::strcmp(k, key) == 0) day_secs_ = v;
                std::fclose(f);
            }
        }
        day_acc_ += dt;
        if (day_acc_ >= 30.0)
        {
            day_secs_ += static_cast<long>(day_acc_);
            day_acc_ = 0;
            ::mkdir(psplay::dp("/data/ps_play/stats"), 0777);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/today.txt"), "wb")) { std::fprintf(f, "%s %ld\n", day_key_, day_secs_); std::fclose(f); }
        }
        static const int kMin[] = {0, 30, 60, 90, 120, 180};
        if (day_limit_ > 0 && day_secs_ >= kMin[std::clamp(day_limit_, 0, 5)] * 60L + day_extra_)
        {
            playing_ = false;
            video_.set_paused(true);
            store_note_ = pin_.empty() ? T("Daily video limit reached", "Limite video giornaliero raggiunto")
                                       : T("Daily video limit reached: enter the PIN for 30 more minutes",
                                           "Limite giornaliero raggiunto: il PIN da' 30 minuti in piu'");
            if (!pin_.empty() && !kbd_open_)
            {
                pin_why_ = PinWhy::more_time;
                kbd_open(62, feedback_ref());
            }
        }
    }
'''
s = rep(s, '    // ================= v8.21: photo screensaver =================', fam + '    // ================= v8.21: photo screensaver =================')
s = rep(s, '''        saver_tick(dt);      // v8.21: photo screensaver''', '''        saver_tick(dt);      // v8.21: photo screensaver
        day_limit_tick(dt);  // v8.23: daily video limit''')
save('src/concepts/psplay.cpp', s)
print('patch_v823_a_emu_family: ok')
