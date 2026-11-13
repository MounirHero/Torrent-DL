# v8.96 (a): navigation history off by default; search + avatar next to the clock on the home.
#  - The user found the v8.82 history annoying (Circle walked back through every page). New switch Settings > General >
#    "Circle goes back to the previous page" (row 96, OFF by default, config/nav_history.txt): OFF = Circle goes to the
#    home as before v8.82; ON = the v8.82 history.
#  - Home, top right, from the right: clock (when "Clock at the top" is on), the user's avatar, the universal search icon
#    (Triangle opens the search, as before). Avatar from the console's profile cache for the initial user (tried in order,
#    the found path or the list of tried paths logged once; retried every 30 s); a person silhouette when none is found.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# --- navigation history switch
s = rep(s, '''            {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), &https_on_, 0, 1, kOnOff},           // v8.95''', '''            {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), &https_on_, 0, 1, kOnOff},           // v8.95
            {T("Circle goes back to the previous page", "Cerchio torna alla pagina precedente"), &nav_hist_, 0, 1, kOnOff}, // v8.96''')
s = rep(s, '''            {2, 100, 101, 102, 103, 50, 19, 90, 92, 30, -1},          // general (v8.85: + start on last page, confirm delete)''',
           '''            {2, 100, 101, 102, 103, 50, 19, 90, 96, 92, 30, -1},      // general (v8.85: + start on last page, confirm delete; v8.96: + history)''')
s = rep(s, '''        Row rows[96]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches + v8.94: web PIN + v8.95: HTTPS''',
           '''        Row rows[97]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches + v8.94: web PIN + v8.95: HTTPS + v8.96: history''')
s = rep(s, '''        rows[95] = {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), ""}; // v8.95''', '''        rows[96] = {T("Circle goes back to the previous page", "Cerchio torna alla pagina precedente"), ""}; // v8.96
        std::snprintf(rows[96].value, 32, "%s", kOnOff[nav_hist_ ? 1 : 0]);
        rows[96].toggle = nav_hist_ ? 1 : 0;
        rows[95] = {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), ""}; // v8.95''')
s = rep(s, '''        while (!nav_stack_.empty()) // v8.82: back to the previous page''', '''        while (nav_hist_ && !nav_stack_.empty()) // v8.82: back to the previous page (v8.96: only when the switch is on)''')
s = rep(s, '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/switches.txt"), "rb")) // v8.85''', '''            if (FILE *nf = std::fopen(psplay::dp("/data/ps_play/config/nav_history.txt"), "rb")) // v8.96
            { int v = 0; if (std::fscanf(nf, "%d", &v) == 1) nav_hist_ = v != 0; std::fclose(nf); nav_hist_last_ = nav_hist_; }
            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/switches.txt"), "rb")) // v8.85''')
s = rep(s, '''    void switches_tick(app::Feedback &feedback)
    {''', '''    int nav_hist_ = 0, nav_hist_last_ = 0; // v8.96: Circle walks back through the pages (off: Circle goes home)
    void switches_tick(app::Feedback &feedback)
    {
        if (nav_hist_ != nav_hist_last_) // v8.96
        {
            nav_hist_last_ = nav_hist_;
            if (!nav_hist_) nav_stack_.clear();
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/nav_history.txt"), "wb")) { std::fprintf(f, "%d\\n", nav_hist_); std::fclose(f); }
        }''')
# --- home header: search, avatar, clock
s = rep(s, '''    void draw_clock(gfx::DrawList &list) const
    {
        if (!show_clock_ || page_ == Page::video || page_ == Page::player || page_ == Page::emuplay || saver_active()) return;
        if (page_ == Page::home && notif_entries().size() >= 5) return; // the top-right notification column is in use
        char hm[8];
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::strftime(hm, sizeof(hm), "%H:%M", &lt);
        const ui::Fonts &fonts = context_.fonts;
        const float w = fonts.semibold.measure(hm, 24.0f) + 32.0f;
        const Rect r{1860.0f - w, 18.0f, w, 40.0f};
        list.rounded_rect(r, 20, Color::rgb(0x000000, 0.45f));
        ui::text(list, fonts.semibold, hm, r.cx(), r.cy() + 8, 24, kWhite.with_alpha(0.92f), gfx::Align::center);
    }''', '''    // v8.96: the avatar of the console's user (profile cache), looked for once and again every 30 s until found
    mutable std::string avatar_path_;
    mutable double avatar_t_ = -100.0;
    const std::string &avatar_path() const
    {
        if (!avatar_path_.empty() || clock_ - avatar_t_ < 30.0) return avatar_path_;
        const bool first = avatar_t_ < -50.0;
        avatar_t_ = clock_;
        int uid = -1;
        if (sceUserServiceGetInitialUser(&uid) != 0 || uid == -1) return avatar_path_;
        static const char *const kFmt[] = {"/system_data/priv/cache/profile/0x%08x/avatar.png", "/system_data/priv/cache/profile/0x%08x/avatar260.png",
                                           "/system_data/priv/cache/profile/0x%08x/avatar440.png", "/system_data/priv/cache/profile/0x%08x/avatar128.png",
                                           "/system_data/priv/cache/profile/0x%08x/avatar64.png", "/user/home/%08x/avatar.png"};
        std::string tried;
        for (const char *fmt : kFmt)
        {
            char p[160];
            std::snprintf(p, sizeof p, fmt, static_cast<unsigned>(uid));
            if (::access(psplay::dp(p), R_OK) == 0) { avatar_path_ = psplay::dp(p); break; }
            tried += std::string(tried.empty() ? "" : ", ") + p;
        }
        if (!avatar_path_.empty()) PPL_I("ui", "avatar: %s", avatar_path_.c_str());
        else if (first) PPL_I("ui", "avatar not found (user 0x%08x), tried: %s", static_cast<unsigned>(uid), tried.c_str());
        return avatar_path_;
    }
    void draw_clock(gfx::DrawList &list) const
    {
        const bool home = page_ == Page::home;
        if ((!show_clock_ && !home) || page_ == Page::video || page_ == Page::player || page_ == Page::emuplay || saver_active()) return;
        if (home && notif_entries().size() >= 5) return; // the top-right notification column is in use
        const ui::Fonts &fonts = context_.fonts;
        float right = 1860.0f;
        if (show_clock_)
        {
            char hm[8];
            const std::time_t now = std::time(nullptr);
            std::tm lt{};
            localtime_r(&now, &lt);
            std::strftime(hm, sizeof(hm), "%H:%M", &lt);
            const float w = fonts.semibold.measure(hm, 24.0f) + 32.0f;
            const Rect r{right - w, 18.0f, w, 40.0f};
            list.rounded_rect(r, 20, Color::rgb(0x000000, 0.45f));
            ui::text(list, fonts.semibold, hm, r.cx(), r.cy() + 8, 24, kWhite.with_alpha(0.92f), gfx::Align::center);
            right = r.x - 10.0f;
        }
        if (!home) return;
        { // v8.96: the user's avatar, between the clock and the search
            const float cx = right - 20.0f, cy = 38.0f;
            list.circle(cx, cy, 20.0f, Color::rgb(0x000000, 0.45f));
            std::uint32_t tex = 0;
            const std::string &ap = avatar_path();
            if (!ap.empty())
            {
                auto &cc = psplay::CoverCache::get();
                tex = cc.texture_if_ready(ap);
                if (!tex) cc.texture(ap);
            }
            if (tex) list.image(tex, {cx - 18.0f, cy - 18.0f, 36.0f, 36.0f}, gfx::kFullUv, kWhite, 18.0f);
            else
            {
                list.push_clip({cx - 20.0f, cy - 20.0f, 40.0f, 38.0f});
                list.circle(cx, cy - 5.0f, 6.5f, kWhite.with_alpha(0.85f));  // head
                list.circle(cx, cy + 13.0f, 9.0f, kWhite.with_alpha(0.85f)); // shoulders
                list.pop_clip();
            }
            list.ring(cx, cy, 19.0f, 1.5f, kWhite.with_alpha(0.35f));
            right = cx - 20.0f - 10.0f;
        }
        { // v8.96: universal search (Triangle)
            const float cx = right - 20.0f, cy = 38.0f;
            list.circle(cx, cy, 20.0f, Color::rgb(0x000000, 0.45f));
            list.ring(cx - 3.0f, cy - 3.0f, 8.0f, 2.5f, kWhite.with_alpha(0.92f));
            list.line(cx + 2.8f, cy + 2.8f, cx + 9.5f, cy + 9.5f, 3.0f, kWhite.with_alpha(0.92f));
        }
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v896_a_nav_header: ok')
