# v9.28 (a): browser. 1) "Only a few fragments of text" (user): host test with the PC NetSurf build and the console
#  settings (2584x1324 surface, 200%) renders a test page fully - boxes, flex columns, borders, PNG, table, text (only
#  gradients and rounded corners are NetSurf limits). The console log shows 191 resources HTTP 200 and 65 style sheets
#  loaded. What the user saw is the content: the start page html.duckduckgo.com/html is almost empty by design and
#  JavaScript sites (Yahoo...) show little without JS. New start page bundled (assets/browser/res/start.html): search
#  box + quick links to sites that work without JavaScript; checked with the PC build. 2) Bigger toolbar (user): the
#  Chrome-like bar goes from 88 to 116 px, larger icons, address, title and status; page area and surface follow.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
START = 'file:///app0/assets/browser/res/start.html'
for d in (os.path.join(HERE, '../netsurf/browser_assets/res'), os.path.join(ROOT, 'assets/browser/res')):
    if os.path.isdir(d):
        shutil.copyfile(os.path.join(HERE, 'start.html'), os.path.join(d, 'start.html'))
        ch = os.path.join(d, 'Choices')
        if os.path.exists(ch):
            t = io.open(ch, encoding='utf-8').read().replace('homepage_url:https://html.duckduckgo.com/html/', 'homepage_url:' + START)
            t = t.replace('fb_toolbar_size:54', 'fb_toolbar_size:30').replace('fb_furniture_size:30', 'fb_furniture_size:24').replace('scale:150', 'scale:200')
            io.open(ch, 'w', encoding='utf-8', newline='\n').write(t)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''            std::fputs("homepage_url:https://html.duckduckgo.com/html/\\n"''', '''            std::fputs("homepage_url:''' + START + '''\\n" // v9.28: PS Play's start page''')
p = rep(p, '''    static constexpr int kNsTop = 30, kNsFurn = 24, kNsPageW = 2560, kNsPageH = 1270;''', '''    static constexpr int kNsTop = 30, kNsFurn = 24, kNsPageW = 2560, kNsPageH = 1232; // v9.28: 924 px page area''')
p = rep(p, '''    static constexpr float kWebY = 88.0f, kWebH = 952.0f; // the page area on screen (below PS Play's bar)''',
           '''    static constexpr float kWebY = 116.0f, kWebH = 924.0f; // the page area on screen (below PS Play's bar; v9.28: taller bar)''')
p = rep(p, '''a3[] = "-w", a4[] = "2584", a5[] = "-h", a6[] = "1324"; // v9.27: kNsW x kNsH''', '''a3[] = "-w", a4[] = "2584", a5[] = "-h", a6[] = "1286"; // v9.27/v9.28: kNsW x kNsH''')
# bigger bars: tab strip 0..52, toolbar 52..116
p = rep(p, '''        list.rounded_rect({0, 0, 1920, 40}, 0, kStrip);
        {
            std::string title = ns_info_.title[0] ? ns_info_.title : T("New tab", "Nuova scheda");
            if (title.size() > 46) title = title.substr(0, 44) + "\\xE2\\x80\\xA6";
            const Rect tab{12, 6, 360, 34};
            list.rounded_rect({tab.x, tab.y, tab.w, tab.h + 10}, 10, kBar);
            list.circle(tab.x + 22, tab.y + 17, 7, ns_info_.loading ? kBlue : kDim.with_alpha(0.55f));
            ui::text(list, fonts.regular, title.c_str(), tab.x + 40, tab.y + 23, 16, kInk);
            ui::text(list, fonts.regular, "\\xC3\\x97", tab.x + tab.w - 22, tab.y + 23, 18, kDim, gfx::Align::center);
            ui::text(list, fonts.regular, "+", tab.x + tab.w + 24, tab.y + 24, 22, kDim, gfx::Align::center);
        }
        // toolbar
        list.rounded_rect({0, 40, 1920, 48}, 0, kBar);
        list.rounded_rect({0, 87, 1920, 1}, 0, Color::rgb(0xdadce0));
        auto icon = [&](float x, const char *glyph, bool on) {
            ui::text(list, fonts.semibold, glyph, x, 73, 26, on ? kInk : kDim.with_alpha(0.35f), gfx::Align::center);
        };
        icon(34, "\\xE2\\x86\\x90", ns_info_.can_back != 0);        // back
        icon(82, "\\xE2\\x86\\x92", ns_info_.can_fwd != 0);         // forward
        icon(130, ns_info_.loading ? "\\xC3\\x97" : "\\xE2\\x86\\xBB", true); // stop / reload
        icon(178, "\\xE2\\x8C\\x82", true);                           // home
        {
            const Rect omni{214, 47, 1500, 34};
            list.rounded_rect(omni, 17, kOmni);''', '''        list.rounded_rect({0, 0, 1920, 52}, 0, kStrip); // v9.28: everything ~1.3x bigger
        {
            std::string title = ns_info_.title[0] ? ns_info_.title : T("New tab", "Nuova scheda");
            if (title.size() > 44) title = title.substr(0, 42) + "\\xE2\\x80\\xA6";
            const Rect tab{14, 8, 470, 44};
            list.rounded_rect({tab.x, tab.y, tab.w, tab.h + 12}, 12, kBar);
            list.circle(tab.x + 28, tab.y + 22, 9, ns_info_.loading ? kBlue : kDim.with_alpha(0.55f));
            ui::text(list, fonts.regular, title.c_str(), tab.x + 50, tab.y + 30, 21, kInk);
            ui::text(list, fonts.regular, "\\xC3\\x97", tab.x + tab.w - 28, tab.y + 30, 24, kDim, gfx::Align::center);
            ui::text(list, fonts.regular, "+", tab.x + tab.w + 30, tab.y + 31, 28, kDim, gfx::Align::center);
        }
        // toolbar
        list.rounded_rect({0, 52, 1920, 64}, 0, kBar);
        list.rounded_rect({0, 115, 1920, 1}, 0, Color::rgb(0xdadce0));
        auto icon = [&](float x, const char *glyph, bool on) {
            ui::text(list, fonts.semibold, glyph, x, 97, 34, on ? kInk : kDim.with_alpha(0.35f), gfx::Align::center);
        };
        icon(42, "\\xE2\\x86\\x90", ns_info_.can_back != 0);        // back
        icon(104, "\\xE2\\x86\\x92", ns_info_.can_fwd != 0);        // forward
        icon(166, ns_info_.loading ? "\\xC3\\x97" : "\\xE2\\x86\\xBB", true); // stop / reload
        icon(228, "\\xE2\\x8C\\x82", true);                           // home
        {
            const Rect omni{276, 61, 1440, 46};
            list.rounded_rect(omni, 23, kOmni);''')
p = rep(p, '''            if (https) // a small lock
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
            ui::text(list, fonts.semibold, "\\xE2\\x8B\\xAE", 1880, 74, 26, kDim, gfx::Align::center);
        }
        if (ns_info_.loading) // the blue loading bar
        {
            const float t = static_cast<float>(std::fmod(clock_ * 0.6, 1.0));
            list.rounded_rect({0, 86, 1920, 3}, 0, kBlue.with_alpha(0.18f));
            list.rounded_rect({1920.0f * t - 300.0f, 86, 600, 3}, 1.5f, kBlue);
        }''', '''            if (https) // a small lock
            {
                list.rounded_rect({x - 2, omni.y + 21, 18, 14}, 3, kDim);
                list.bordered_rect({x + 2, omni.y + 10, 10, 16}, 5, Color::rgb(0x000000, 0.0f), 2.5f, kDim);
                x += 32;
            }
            const std::size_t slash = shown.find('/');
            const std::string host = shown.substr(0, slash), rest = slash == std::string::npos ? "" : shown.substr(slash);
            ui::text(list, fonts.regular, host.c_str(), x, omni.y + 31, 23, kInk);
            ui::text(list, fonts.regular, rest.c_str(), x + fonts.regular.measure(host.c_str(), 23), omni.y + 31, 23, kDim);
        }
        {
            char zb[24];
            std::snprintf(zb, sizeof zb, "%d%%", static_cast<int>(ns_info_.scale * 50.0f + 0.5f)); // 200% = 100% for the page
            ui::text(list, fonts.regular, zb, 1786, 92, 21, kDim, gfx::Align::center);
            ui::text(list, fonts.semibold, "\\xE2\\x8B\\xAE", 1876, 97, 34, kDim, gfx::Align::center);
        }
        if (ns_info_.loading) // the blue loading bar
        {
            const float t = static_cast<float>(std::fmod(clock_ * 0.6, 1.0));
            list.rounded_rect({0, 112, 1920, 4}, 0, kBlue.with_alpha(0.18f));
            list.rounded_rect({1920.0f * t - 300.0f, 112, 600, 4}, 2.0f, kBlue);
        }''')
p = rep(p, '''            const float w = fonts.regular.measure(s.c_str(), 18.0f) + 28.0f;
            list.rounded_rect({0, 1042, w, 38}, 0, Color::rgb(0xf8f9fa));
            list.bordered_rect({0, 1042, w, 38}, 0, Color::rgb(0x000000, 0.0f), 1, Color::rgb(0xdadce0));
            ui::text(list, fonts.regular, s.c_str(), 14, 1068, 18, kInk);''', '''            const float w = fonts.regular.measure(s.c_str(), 22.0f) + 32.0f;
            list.rounded_rect({0, 1034, w, 46}, 0, Color::rgb(0xf8f9fa));
            list.bordered_rect({0, 1034, w, 46}, 0, Color::rgb(0x000000, 0.0f), 1, Color::rgb(0xdadce0));
            ui::text(list, fonts.regular, s.c_str(), 16, 1065, 22, kInk);''')
p = rep(p, '''            ui::text(list, fonts.semibold, msg, 960, 560, 30, kInk, gfx::Align::center);''', '''            ui::text(list, fonts.semibold, msg, 960, 580, 30, kInk, gfx::Align::center);''')
save('src/concepts/psplay.cpp', p)
print('patch_v928_a_browser_start_bigger: ok')
