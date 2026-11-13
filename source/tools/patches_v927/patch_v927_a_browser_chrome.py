# v9.27 (a): browser front end like Chrome, sharper page, PS5-browser-like controls (user). Needs the rebuilt
#  libnetsurf_fb.a with patch_gui_chrome_psplay.py (psplay_ns_get_info: title, status, loading, back/forward, zoom and
#  the page area inside NetSurf's surface; zoom/home commands).
#  - Sharper: NetSurf draws the page 2560 px wide at 200% zoom (same 1280 CSS px layout as before) and PS Play scales it
#    down into the page area - supersampled text instead of 1:1 pixels.
#  - Front end: PS Play shows only NetSurf's page area (its toolbar, status row and scroll bar are cropped away) and draws
#    a Chrome-like tab strip + toolbar (back/forward dimmed when not possible, reload/stop, omnibox with lock and URL,
#    zoom %, menu), a blue loading bar, and a readable status bubble bottom-left.
#  - Controls: L stick pointer, R stick scroll, Cross click, Circle back (leaves the browser when there is no page to go
#    back to), L1/R1 back/forward, L2/R2 zoom out/in, R3 zoom 100%, L3 home, Triangle address, Square type, Options
#    reload, touchpad: open in the PS5 browser.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
# surface: 2560 px of page + NetSurf's own bars (cropped away), page area on screen 1920 x 952 below an 88 px bar
p = rep(p, '''    static constexpr int kNsW = 1920, kNsH = 1080; // v9.21: drawn at the screen size (720p stretched looked blurry)''',
           '''    // v9.27: NetSurf draws 2560 px of page (+ its toolbar 30 / furniture 24, cropped away) at 200%: supersampled
    static constexpr int kNsTop = 30, kNsFurn = 24, kNsPageW = 2560, kNsPageH = 1270;
    static constexpr int kNsW = kNsPageW + kNsFurn, kNsH = kNsPageH + kNsTop + kNsFurn;
    static constexpr float kWebY = 88.0f, kWebH = 952.0f; // the page area on screen (below PS Play's bar)
    psplay_ns_info ns_info_{};''')
p = rep(p, '''a3[] = "-w", a4[] = "1920", a5[] = "-h", a6[] = "1080";''', '''a3[] = "-w", a4[] = "2584", a5[] = "-h", a6[] = "1324"; // v9.27: kNsW x kNsH''')
p = rep(p, '''                                 "fb_toolbar_size:54\\n"
                                 "fb_furniture_size:30\\n"
                                 "fb_font_monochrome:0\\n"
                                 "scale:150\\n", f); // v9.21: 1080p page, 150% zoom for a TV''', '''                                 "fb_toolbar_size:30\\n"
                                 "fb_furniture_size:24\\n"
                                 "fb_font_monochrome:0\\n"
                                 "scale:200\\n", f); // v9.27: 2560 px page at 200% (PS Play draws its own bars)''')
# info + controls
p = rep(p, '''        if (kbd_open_) return;
        // pointer (left stick)
        const float sx = input.stick_x, sy = input.stick_y;''', '''        psplay_ns_get_info(&ns_info_); // v9.27: title, status, loading, history, zoom, page area
        if (kbd_open_) return;
        // pointer (left stick)
        const float sx = input.stick_x, sy = input.stick_y;''')
p = rep(p, '''            ns_cx_ = std::clamp(ns_cx_ + sx / std::max(mag, 0.001f) * mag * sp, 0.0f, 1919.0f);
            ns_cy_ = std::clamp(ns_cy_ + sy / std::max(mag, 0.001f) * mag * sp, 0.0f, 1079.0f);
            ns_push(NSFB_EVENT_MOVE_ABSOLUTE, 0, static_cast<int>(ns_cx_ * kNsW / 1920.0f), static_cast<int>(ns_cy_ * kNsH / 1080.0f));''', '''            ns_cx_ = std::clamp(ns_cx_ + sx / std::max(mag, 0.001f) * mag * sp, 0.0f, 1919.0f);
            ns_cy_ = std::clamp(ns_cy_ + sy / std::max(mag, 0.001f) * mag * sp, kWebY, kWebY + kWebH - 1.0f);
            // v9.27: screen page area -> NetSurf's page area (inside its toolbar / status row / scroll bar)
            const int top = ns_info_.top > 0 ? ns_info_.top : kNsTop, bot = ns_info_.bottom > 0 ? ns_info_.bottom : kNsFurn;
            const int right = ns_info_.right > 0 ? ns_info_.right : kNsFurn;
            const float pw = static_cast<float>((ns_tw_ > 0 ? ns_tw_ : kNsW) - right), ph = static_cast<float>((ns_th_ > 0 ? ns_th_ : kNsH) - top - bot);
            ns_push(NSFB_EVENT_MOVE_ABSOLUTE, 0, static_cast<int>(ns_cx_ * pw / 1920.0f), top + static_cast<int>((ns_cy_ - kWebY) * ph / kWebH));''')
p = rep(p, '''        char url[2048];
        if (input.is_pressed(Action::page_prev)) psplay_ns_command(PSNS_BACK, nullptr);
        if (input.is_pressed(Action::page_next)) psplay_ns_command(PSNS_FORWARD, nullptr);
        if (input.is_pressed(Action::menu)) psplay_ns_command(PSNS_RELOAD, nullptr);
        if (input.is_pressed(Action::north)) { psplay_ns_url(url, sizeof url); kbd_open(93, feedback, url); }
        if (input.is_pressed(Action::west)) kbd_open(94, feedback, "");
        if (input.is_pressed(Action::jump_next) && psplay_ns_url(url, sizeof url) > 0)''', '''        char url[2048];
        if (input.is_pressed(Action::back) && ns_info_.can_back) // v9.27: Circle = back, like a console browser
        {
            psplay_ns_command(PSNS_BACK, nullptr);
            page_ate_back_ = true;
            feedback.play(audio::Cue::back, 0.7f);
        }
        if (input.is_pressed(Action::page_prev)) psplay_ns_command(PSNS_BACK, nullptr);
        if (input.is_pressed(Action::page_next)) psplay_ns_command(PSNS_FORWARD, nullptr);
        if (input.is_pressed(Action::menu)) psplay_ns_command(ns_info_.loading ? PSNS_STOP : PSNS_RELOAD, nullptr);
        if (input.is_pressed(Action::jump_prev)) psplay_ns_command(PSNS_ZOOM_OUT, nullptr); // v9.27: L2/R2 zoom
        if (input.is_pressed(Action::jump_next)) psplay_ns_command(PSNS_ZOOM_IN, nullptr);
        if (input.is_pressed(Action::r3)) psplay_ns_command(PSNS_ZOOM_RESET, nullptr);
        if (input.is_pressed(Action::l3)) psplay_ns_command(PSNS_HOME, nullptr);
        if (input.is_pressed(Action::north)) { psplay_ns_url(url, sizeof url); kbd_open(93, feedback, url); }
        if (input.is_pressed(Action::west)) kbd_open(94, feedback, "");
        if (input.is_pressed(Action::touch) && psplay_ns_url(url, sizeof url) > 0) // v9.27: was R2''')
# draw: the whole front end
a = p.index('    void draw_web(gfx::DrawList &list) const')
b = p.index('    void draw_ladybird(gfx::DrawList &list) const', a)
p = p[:a] + r'''    void draw_web(gfx::DrawList &list) const
    {
        // v9.27: a Chrome-like front end around NetSurf's page (NetSurf's own bars are cropped away)
        const ui::Fonts &fonts = context_.fonts;
        const Color kStrip = Color::rgb(0xdee1e6), kBar = Color::rgb(0xffffff), kInk = Color::rgb(0x202124),
                    kDim = Color::rgb(0x5f6368), kOmni = Color::rgb(0xf1f3f4), kBlue = Color::rgb(0x1a73e8);
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0xffffff));
        // the page
        if (ns_tex_ != 0 && ns_tw_ > 0 && ns_th_ > 0)
        {
            const int top = ns_info_.top > 0 ? ns_info_.top : kNsTop, bot = ns_info_.bottom > 0 ? ns_info_.bottom : kNsFurn;
            const int right = ns_info_.right > 0 ? ns_info_.right : kNsFurn;
            const float tw = static_cast<float>(ns_tw_), th = static_cast<float>(ns_th_);
            const Rect uv{0.0f, top / th, (tw - right) / tw, (th - top - bot) / th};
            list.image(ns_tex_, {0, kWebY, 1920, kWebH}, uv, kWhite, 0.0f);
        }
        const int st = psplay_ns_state();
        if (st == 2 || ns_tex_ == 0)
        {
            const char *msg = st == 2 ? psplay_ns_error() : T("Starting the browser...", "Avvio del browser...");
            ui::text(list, fonts.semibold, msg, 960, 560, 30, kInk, gfx::Align::center);
        }
        // tab strip
        list.rounded_rect({0, 0, 1920, 40}, 0, kStrip);
        {
            std::string title = ns_info_.title[0] ? ns_info_.title : T("New tab", "Nuova scheda");
            if (title.size() > 46) title = title.substr(0, 44) + "\xE2\x80\xA6";
            const Rect tab{12, 6, 360, 34};
            list.rounded_rect({tab.x, tab.y, tab.w, tab.h + 10}, 10, kBar);
            list.circle(tab.x + 22, tab.y + 17, 7, ns_info_.loading ? kBlue : kDim.with_alpha(0.55f));
            ui::text(list, fonts.regular, title.c_str(), tab.x + 40, tab.y + 23, 16, kInk);
            ui::text(list, fonts.regular, "\xC3\x97", tab.x + tab.w - 22, tab.y + 23, 18, kDim, gfx::Align::center);
            ui::text(list, fonts.regular, "+", tab.x + tab.w + 24, tab.y + 24, 22, kDim, gfx::Align::center);
        }
        // toolbar
        list.rounded_rect({0, 40, 1920, 48}, 0, kBar);
        list.rounded_rect({0, 87, 1920, 1}, 0, Color::rgb(0xdadce0));
        auto icon = [&](float x, const char *glyph, bool on) {
            ui::text(list, fonts.semibold, glyph, x, 73, 26, on ? kInk : kDim.with_alpha(0.35f), gfx::Align::center);
        };
        icon(34, "\xE2\x86\x90", ns_info_.can_back != 0);        // back
        icon(82, "\xE2\x86\x92", ns_info_.can_fwd != 0);         // forward
        icon(130, ns_info_.loading ? "\xC3\x97" : "\xE2\x86\xBB", true); // stop / reload
        icon(178, "\xE2\x8C\x82", true);                           // home
        {
            const Rect omni{214, 47, 1500, 34};
            list.rounded_rect(omni, 17, kOmni);
            char url[2048];
            psplay_ns_url(url, sizeof url);
            std::string u = url;
            const bool https = u.rfind("https://", 0) == 0;
            std::string shown = u.substr(u.find("://") == std::string::npos ? 0 : u.find("://") + 3);
            if (shown.size() > 120) shown = shown.substr(0, 118) + "\xE2\x80\xA6";
            float x = omni.x + 22;
            if (https) // a small lock
            {
                list.rounded_rect({x - 2, omni.y + 15, 14, 11}, 2, kDim);
                list.bordered_rect({x + 1, omni.y + 7, 8, 12}, 4, Color::rgb(0x000000, 0.0f), 2, kDim);
                x += 26;
            }
            const std::size_t slash = shown.find('/');
            const std::string host = shown.substr(0, slash), rest = slash == std::string::npos ? "" : shown.substr(slash);
            ui::text(list, fonts.regular, host.c_str(), x, omni.y + 24, 18, kInk);
            ui::text(list, fonts.regular, rest.c_str(), x + fonts.regular.measure(host.c_str(), 18), omni.y + 24, 18, kDim);
        }
        {
            char zb[24];
            std::snprintf(zb, sizeof zb, "%d%%", static_cast<int>(ns_info_.scale * 50.0f + 0.5f)); // 200% = 100% for the page
            ui::text(list, fonts.regular, zb, 1790, 71, 17, kDim, gfx::Align::center);
            ui::text(list, fonts.semibold, "\xE2\x8B\xAE", 1880, 74, 26, kDim, gfx::Align::center);
        }
        if (ns_info_.loading) // the blue loading bar
        {
            const float t = static_cast<float>(std::fmod(clock_ * 0.6, 1.0));
            list.rounded_rect({0, 86, 1920, 3}, 0, kBlue.with_alpha(0.18f));
            list.rounded_rect({1920.0f * t - 300.0f, 86, 600, 3}, 1.5f, kBlue);
        }
        // status bubble (bottom left), readable
        if (ns_info_.status[0] && (ns_info_.loading || clock_ - ns_enter_t_ > 1.0))
        {
            std::string s = ns_info_.status;
            if (s.size() > 110) s = s.substr(0, 108) + "\xE2\x80\xA6";
            const float w = fonts.regular.measure(s.c_str(), 18.0f) + 28.0f;
            list.rounded_rect({0, 1042, w, 38}, 0, Color::rgb(0xf8f9fa));
            list.bordered_rect({0, 1042, w, 38}, 0, Color::rgb(0x000000, 0.0f), 1, Color::rgb(0xdadce0));
            ui::text(list, fonts.regular, s.c_str(), 14, 1068, 18, kInk);
        }
        // pointer
        list.circle(ns_cx_, ns_cy_, 11.0f, Color::rgb(0x000000, 0.55f));
        list.circle(ns_cx_, ns_cy_, 7.0f, ns_btn_ ? kBlue : kWhite);
        if (clock_ - ns_enter_t_ < 8.0) // the controls, for a few seconds
        {
            const char *h = T("L stick pointer \xC2\xB7 R stick scroll \xC2\xB7 \xE2\x9C\x95 click \xC2\xB7 \xE2\x97\x8B back \xC2\xB7 L1/R1 back/forward \xC2\xB7 L2/R2 zoom \xC2\xB7 R3 100% \xC2\xB7 L3 home \xC2\xB7 \xE2\x96\xB3 address \xC2\xB7 \xE2\x96\xA1 type \xC2\xB7 Options reload \xC2\xB7 touchpad PS5 browser",
                              "Levetta SX puntatore \xC2\xB7 levetta DX scorri \xC2\xB7 \xE2\x9C\x95 clic \xC2\xB7 \xE2\x97\x8B indietro \xC2\xB7 L1/R1 indietro/avanti \xC2\xB7 L2/R2 zoom \xC2\xB7 R3 100% \xC2\xB7 L3 home \xC2\xB7 \xE2\x96\xB3 indirizzo \xC2\xB7 \xE2\x96\xA1 scrivi \xC2\xB7 Options ricarica \xC2\xB7 touchpad browser PS5");
            const float w = fonts.regular.measure(h, 18.0f) + 44.0f;
            list.rounded_rect({960 - w / 2, 984, w, 42}, 21, Color::rgb(0x202124, 0.88f));
            ui::text(list, fonts.regular, h, 960, 1011, 18, kWhite, gfx::Align::center);
        }
    }
''' + p[b:]
save('src/concepts/psplay.cpp', p)
print('patch_v927_a_browser_chrome: ok')
