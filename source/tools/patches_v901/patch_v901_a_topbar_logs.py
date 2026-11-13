# v9.01 (a): the home's top bar and a "Logs & support" settings page.
#  - From the section titles (Games / Media & tools), Right on the last one moves along the top bar: notifications ->
#    search -> settings -> user -> clock (Left goes back, Down leaves). Cross: notifications panel, global search
#    keyboard, Settings, Settings > Profile, screensaver (also when the automatic screensaver is off: saver_force_,
#    cleared by the first button). The bar is drawn right to left: clock, avatar, gear (new), search, bell with the
#    notification count; the item with the focus has a ring. It replaces the v7.77 notification pills in the header
#    (they shared that corner; the bell opens the same entries).
#  - Settings > System > Logs & support (subpage 121): "Send logs to phone" (from Sharing & remote) and "App info".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# ---- logs section
s = rep(s, '    static constexpr int kSettingSubCount = 21;', '    static constexpr int kSettingSubCount = 22; // v9.01: + Logs & support')
s = rep(s, '''        {24, 62, 54, 94, 95, -1},           // 105 Sharing & remote (v8.94: + web panel PIN, v8.95: + HTTPS)''',
           '''        {24, 62, 94, 95, -1},               // 105 Sharing & remote (v8.94: + web panel PIN, v8.95: + HTTPS; v9.01: logs moved)''')
s = rep(s, '''        {17, 27, 29, 89, -1}};              // 120 Developer (v8.84: + new emulator cores)''',
           '''        {17, 27, 29, 89, -1},               // 120 Developer (v8.84: + new emulator cores)
        {54, 28, -1}};                      // 121 Logs & support (v9.01: send logs, app info)''')
s = rep(s, '''            "Background", "Tiles & icons", "Storage & data", "Backup", "Updates", "Power", "Developer"};''',
           '''            "Background", "Tiles & icons", "Storage & data", "Backup", "Updates", "Power", "Developer", "Logs & support"};''')
s = rep(s, '''            "Sfondo", "Riquadri e icone", "Memoria e dati", "Backup", "Aggiornamenti", "Energia", "Sviluppatore"};''',
           '''            "Sfondo", "Riquadri e icone", "Memoria e dati", "Backup", "Aggiornamenti", "Energia", "Sviluppatore", "Log e assistenza"};''')
s = rep(s, '''            {116, 117, 118, 119, 120, 22, 68, 77, 28, -1}};           // system''',
           '''            {116, 117, 118, 119, 120, 121, 22, 68, 77, -1}};          // system (v9.01: + Logs & support, App info moved there)''')
# ---- screensaver on demand
s = rep(s, '''        return saver_on_ && idle_t_ > 300.0 && page_ != Page::video && page_ != Page::emuplay && page_ != Page::player;''',
           '''        return (saver_force_ || (saver_on_ && idle_t_ > 300.0)) && page_ != Page::video && page_ != Page::emuplay && page_ != Page::player; // v9.01: + clock''')
s = rep(s, '''        if (saver_active() && (input.pressed || input.nav != Direction::none)) // v8.21: wake only
        {
            idle_t_ = 0;''', '''        if (saver_active() && (input.pressed || input.nav != Direction::none)) // v8.21: wake only
        {
            saver_force_ = false; // v9.01
            idle_t_ = 0;''')
# ---- top bar input
s = rep(s, '''            if (zone_tabs_ && hdr_notif_ >= 0) // v7.77: dentro le notifiche dell'header''', '''            if (zone_tabs_ && top_sel_ >= 0) // v9.01: along the top bar
            {
                const int next = top_sel_ + (input.nav == Direction::right ? 1 : -1);
                if (next < 0)
                    top_sel_ = -1; // back to the section titles
                else if (next <= 4)
                    top_sel_ = next;
                else
                    refused = !input.nav_repeat;
                feedback.play(audio::Cue::focus, 0.9f);
            }
            else if (zone_tabs_ && hdr_notif_ >= 0) // v7.77: dentro le notifiche dell'header''')
s = rep(s, '''            else if (zone_tabs_ && input.nav == Direction::right && tab_ == static_cast<int>(tabs_.size()) - 1 &&
                     !notif_entries().empty())
            {
                hdr_notif_ = 0; // v7.77: dall'ultima scheda verso le notifiche''', '''            else if (zone_tabs_ && input.nav == Direction::right && tab_ == static_cast<int>(tabs_.size()) - 1)
            {
                top_sel_ = 0; // v9.01: from the last section title onto the top bar (was the v7.77 notification pills)''')
s = rep(s, '''        if (input.is_pressed(Action::confirm) && zone_tabs_ && hdr_notif_ >= 0) // v7.77: apre l'app della notifica''',
           '''        if (!zone_tabs_) top_sel_ = -1; // v9.01
        if (input.is_pressed(Action::confirm) && zone_tabs_ && top_sel_ >= 0) // v9.01: the top bar
        {
            top_activate(top_sel_, feedback);
            return;
        }
        if (input.is_pressed(Action::confirm) && zone_tabs_ && hdr_notif_ >= 0) // v7.77: apre l'app della notifica''')
s = rep(s, '''    int hdr_notif_ = -1; // voce evidenziata (-1: nessuna, il fuoco e' sulle schede)''', '''    int hdr_notif_ = -1; // voce evidenziata (-1: nessuna, il fuoco e' sulle schede)
    int top_sel_ = -1;            // v9.01: top bar item with the focus: 0 notifications, 1 search, 2 settings, 3 user, 4 clock
    bool saver_force_ = false;    // v9.01: screensaver started from the clock
    void top_activate(int i, app::Feedback &feedback)
    {
        PPL_I("ui", "top bar item %d", i);
        top_sel_ = -1;
        zone_tabs_ = false;
        switch (i)
        {
        case 0: notif_toggle(feedback); break;
        case 1: kbd_open(60, feedback); break; // global search, as Triangle
        case 2: open_page(Page::settings, feedback); break;
        case 3: // the user: Settings > General > Profile
            open_page(Page::settings, feedback);
            settings_section_ = 0;
            set_sub_ = 0;
            settings_sel_ = kSettingSubs[0][0];
            break;
        default: // the clock starts the screensaver
            saver_force_ = true;
            saver_t_ = 0;
            feedback.play(audio::Cue::modal_open, 0.8f);
            break;
        }
    }''')
# the v7.77 header pills give way to the top bar's bell
s = rep(s, '''        PP_TRACE("PsPlay::draw_activity_widgets"); // v8.30: flight recorder''', '''        PP_TRACE("PsPlay::draw_activity_widgets"); // v8.30: flight recorder
        if (page_ == Page::home) return; // v9.01: the top bar's bell shows these (the pills used the same corner)''')
s = rep(s, '            if (active && zone_tabs_ && hdr_notif_ < 0)\n', '            if (active && zone_tabs_ && hdr_notif_ < 0 && top_sel_ < 0) // v9.01: not while the top bar has the focus\n')
# ---- top bar drawing
a = s.index('    void draw_clock(gfx::DrawList &list) const\n')
i = s.index('{', a); d = 0
for j in range(i, len(s)):
    if s[j] == '{': d += 1
    elif s[j] == '}':
        d -= 1
        if d == 0: b = j + 1; break
s = s[:a] + r'''    void draw_clock(gfx::DrawList &list) const // v9.01: on the home, the whole top bar
    {
        const bool home = page_ == Page::home;
        if ((!show_clock_ && !home) || page_ == Page::video || page_ == Page::player || page_ == Page::emuplay || saver_active()) return;
        const ui::Fonts &fonts = context_.fonts;
        const int sel = home && zone_tabs_ ? top_sel_ : -1;
        const float cy = 38.0f;
        auto focus_ring = [&](float cx, float r, bool on) {
            if (!on) return;
            list.glow({cx - r - 6, cy - r - 6, 2 * r + 12, 2 * r + 12}, r + 6, 20, page_accent_.with_alpha(0.5f));
            list.ring(cx, cy, r + 3.0f, 2.5f, kWhite);
        };
        float right = 1860.0f;
        { // 4: clock (always on the home: it is part of the bar)
            char hm[8];
            const std::time_t now = std::time(nullptr);
            std::tm lt{};
            localtime_r(&now, &lt);
            std::strftime(hm, sizeof(hm), "%H:%M", &lt);
            const float w = fonts.semibold.measure(hm, 24.0f) + 32.0f;
            const Rect r{right - w, 18.0f, w, 40.0f};
            if (sel == 4) list.glow({r.x - 6, r.y - 6, r.w + 12, r.h + 12}, 26, 20, page_accent_.with_alpha(0.5f));
            list.rounded_rect(r, 20, Color::rgb(0x000000, 0.45f));
            if (sel == 4) list.bordered_rect({r.x - 3, r.y - 3, r.w + 6, r.h + 6}, 23, Color::rgb(0x000000, 0.0f), 2.5f, kWhite);
            ui::text(list, fonts.semibold, hm, r.cx(), r.cy() + 8, 24, kWhite.with_alpha(0.92f), gfx::Align::center);
            right = r.x - 12.0f;
        }
        if (!home) return;
        { // 3: the user's avatar
            const float cx = right - 20.0f;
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
                list.circle(cx, cy - 5.0f, 6.5f, kWhite.with_alpha(0.85f));
                list.circle(cx, cy + 13.0f, 9.0f, kWhite.with_alpha(0.85f));
                list.pop_clip();
            }
            list.ring(cx, cy, 19.0f, 1.5f, kWhite.with_alpha(0.35f));
            focus_ring(cx, 20.0f, sel == 3);
            right = cx - 32.0f;
        }
        { // 2: settings (gear)
            const float cx = right - 20.0f;
            list.circle(cx, cy, 20.0f, Color::rgb(0x000000, 0.45f));
            for (int k = 0; k < 8; ++k)
            {
                const float an = static_cast<float>(k) * 0.785398f;
                list.circle(cx + std::cos(an) * 10.0f, cy + std::sin(an) * 10.0f, 2.8f, kWhite.with_alpha(0.92f));
            }
            list.ring(cx, cy, 7.0f, 3.2f, kWhite.with_alpha(0.92f));
            focus_ring(cx, 20.0f, sel == 2);
            right = cx - 32.0f;
        }
        { // 1: universal search (Triangle)
            const float cx = right - 20.0f;
            list.circle(cx, cy, 20.0f, Color::rgb(0x000000, 0.45f));
            list.ring(cx - 3.0f, cy - 3.0f, 8.0f, 2.5f, kWhite.with_alpha(0.92f));
            list.line(cx + 2.8f, cy + 2.8f, cx + 9.5f, cy + 9.5f, 3.0f, kWhite.with_alpha(0.92f));
            focus_ring(cx, 20.0f, sel == 1);
            right = cx - 32.0f;
        }
        { // 0: notifications (bell + count)
            const float cx = right - 20.0f;
            list.circle(cx, cy, 20.0f, Color::rgb(0x000000, 0.45f));
            list.circle(cx, cy - 2.0f, 7.5f, kWhite.with_alpha(0.92f));
            list.rounded_rect({cx - 9.5f, cy - 2.0f, 19.0f, 8.0f}, 2.0f, kWhite.with_alpha(0.92f));
            list.circle(cx, cy + 9.0f, 2.6f, kWhite.with_alpha(0.92f));
            const int n = static_cast<int>(notif_entries().size());
            if (n > 0)
            {
                char c[8];
                std::snprintf(c, sizeof c, "%d", n > 99 ? 99 : n);
                list.circle(cx + 14.0f, cy - 13.0f, 10.0f, Color::rgb(0xe74c3c));
                ui::text(list, fonts.semibold, c, cx + 14.0f, cy - 8.5f, 13, kWhite, gfx::Align::center);
            }
            focus_ring(cx, 20.0f, sel == 0);
        }
    }''' + s[b:]
save('src/concepts/psplay.cpp', s)
print('patch_v901_a_topbar_logs: ok')
