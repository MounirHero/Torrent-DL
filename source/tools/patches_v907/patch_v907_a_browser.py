# v9.07 (a): the Browser - NetSurf inside PS Play (tools/netsurf/STATUS.md has the whole story).
#  Build: NetSurf's PS5 libraries (third_party/prebuilt/netsurf) linked before the PacBrew ones they use; + freetype,
#  expat, sharpyuv. Assets: tools/netsurf/browser_assets -> assets/browser (framebuffer res + Choices, 8 DejaVu fonts).
#  App: the "Ladybird" tile (an old multi-process frame viewer) becomes "Browser" and Page::ladybird runs NetSurf:
#  started once on its own thread (8 MB stack, 1280x720 scaled to the screen; it keeps running when you leave the page),
#  only the changed rows uploaded to the texture each frame. Controls: left stick pointer, Cross click (armed after the
#  first release), right stick / d-pad up-down scroll, L1/R1 back/forward, Options reload, R2 open in the PS5 browser,
#  Triangle address (words -> DuckDuckGo search), Square type into the focused field (PS5 keyboard), Circle home.
#  Downloads go to PS Play's download manager.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# assets
dst = os.path.join(ROOT, 'assets/browser')
if os.path.isdir(dst): shutil.rmtree(dst)
shutil.copytree(os.path.join(ROOT, 'tools/netsurf/browser_assets'), dst)
# build
m = load('Makefile')
m = rep(m, 'override APP_INCLUDE_PATHS := $(strip src $(OPENGL_SDK)/include $(PACBREW_SYSROOT)/include $(APP_INCLUDE_PATHS))',
           'override APP_INCLUDE_PATHS := $(strip src $(OPENGL_SDK)/include $(PACBREW_SYSROOT)/include third_party/prebuilt/netsurf/include $(APP_INCLUDE_PATHS))')
NS = ' '.join('third_party/prebuilt/netsurf/lib/%s.a' % l for l in ['libnetsurf_fb', 'libnsfb', 'libcss', 'libdom', 'libhubbub', 'libparserutils',
      'libwapcaplet', 'libnsgif', 'libnsbmp', 'libnsutils', 'libnspsl', 'libutf8proc', 'libnetsurf_psplay_shims'])
m = rep(m, 'override APP_STATIC_ARCHIVES := $(strip .deps/ps5-opengl/libps5opengl-group.a \\\n',
           'override APP_STATIC_ARCHIVES := $(strip .deps/ps5-opengl/libps5opengl-group.a \\\n\t' + NS +
           ' $(PACBREW_SYSROOT)/lib/libfreetype.a $(PACBREW_SYSROOT)/lib/libexpat.a \\\n')
m = rep(m, '$(PACBREW_SYSROOT)/lib/libwebpdemux.a $(PACBREW_SYSROOT)/lib/libvpx.a', '$(PACBREW_SYSROOT)/lib/libwebpdemux.a $(PACBREW_SYSROOT)/lib/libsharpyuv.a $(PACBREW_SYSROOT)/lib/libvpx.a')
save('Makefile', m)
# app
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/https_panel.hpp" // v8.95', '#include "psplay/https_panel.hpp" // v8.95\n#include "psplay_netsurf.h" // v9.07: the browser (NetSurf)\n#include "psplay_nsfb.h"')
s = rep(s, '''        tm.tiles.push_back({"Ladybird", "Browser web indipendente (in sviluppo)", Color::rgb(0xd35400),
                            Page::ladybird, FilesMode::all,
                            {{"Fotogrammi e input fra processi", d}, {"Ladybird engine for PS5", g}},''',
           '''        tm.tiles.push_back({"Browser", "Web browser (NetSurf)", Color::rgb(0xd35400), // v9.07: was Ladybird
                            Page::ladybird, FilesMode::all,
                            {{"Pages, downloads, PS5 keyboard", d}, {"NetSurf engine", g}},''')
s = rep(s, '''"PKG Install", "Settings", "PC", "Ladybird", "Jailbreak News"}''', '''"PKG Install", "Settings", "PC", "Browser", "Jailbreak News"}''')
s = rep(s, '''"IPTV", "DLNA", "Gallery", "Music", "PC", "Ladybird", "Settings"};''', '''"IPTV", "DLNA", "Gallery", "Music", "PC", "Browser", "Settings"};''')
s = rep(s, '''            case Page::ladybird: // v7.63
                draw_ladybird(list);''', '''            case Page::ladybird: // v7.63 (v9.07: the NetSurf browser)
                draw_web(list);''')
s = rep(s, '''        case Page::ladybird: // v7.63
            update_ladybird(input, feedback);''', '''        case Page::ladybird: // v7.63 (v9.07: the NetSurf browser)
            update_web(input, feedback);''')
s = rep(s, '''        if (kbd_target_ == 92) // v8.94: web panel PIN''', '''        if (kbd_target_ == 93) // v9.07: browser address (words -> search)
        {
            std::string u = q;
            while (!u.empty() && u.back() == ' ') u.pop_back();
            while (!u.empty() && u.front() == ' ') u.erase(0, 1);
            if (!u.empty())
            {
                if (u.find("://") == std::string::npos)
                    u = (u.find(' ') == std::string::npos && u.find('.') != std::string::npos) ? "https://" + u
                                                                                               : "https://html.duckduckgo.com/html/?q=" + url_enc(u);
                psplay_ns_command(PSNS_GO, u.c_str());
                PPL_I("browser", "go %s", u.c_str());
            }
            return;
        }
        if (kbd_target_ == 94) // v9.07: text into the focused field of the page
        {
            if (!q.empty()) psplay_ns_command(PSNS_TEXT, q.c_str());
            return;
        }
        if (kbd_target_ == 92) // v8.94: web panel PIN''')
web = r'''    // ================= v9.07: the browser (NetSurf on its own thread, psplay surface) =================
    static constexpr int kNsW = 1280, kNsH = 720; // drawn at 720p, scaled to the screen
    bool ns_started_ = false, ns_btn_ = false, ns_armed_ = false;
    std::uint32_t ns_tex_ = 0;
    int ns_tw_ = 0, ns_th_ = 0;
    float ns_cx_ = 960.0f, ns_cy_ = 540.0f, ns_wheel_ = 0.0f;
    double ns_enter_t_ = -100.0, ns_last_t_ = -100.0;
    static std::mutex &ns_dl_mx() { static std::mutex m; return m; }
    static std::vector<std::pair<std::string, std::string>> &ns_dl_q() { static std::vector<std::pair<std::string, std::string>> q; return q; }
    static void ns_on_download(const char *url, const char *name) // NetSurf thread
    {
        std::lock_guard<std::mutex> lk(ns_dl_mx());
        ns_dl_q().push_back({url ? url : "", name && *name ? name : "download"});
    }
    static void *ns_thread_main(void *)
    {
        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720";
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, nullptr};
        PPL_I("browser", "NetSurf thread start");
        netsurf_fb_main(7, argv);
        PPL_I("browser", "NetSurf thread end (state %d: %s)", psplay_ns_state(), psplay_ns_error());
        return nullptr;
    }
    void ns_start()
    {
        ns_started_ = true;
        ::mkdir(psplay::dp("/data/ps_play/browser"), 0777);
        psplay_ns_set_download_cb(&PsPlay::ns_on_download);
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 8u * 1024u * 1024u); // layout recursion
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_t t;
        const int rc = pthread_create(&t, &at, &PsPlay::ns_thread_main, nullptr);
        pthread_attr_destroy(&at);
        PPL_I("browser", "start: %s", rc == 0 ? "thread running" : "thread failed");
    }
    void ns_push(int type, int key, int x, int y)
    {
        nsfb_event_t e;
        std::memset(&e, 0, sizeof e);
        e.type = static_cast<enum nsfb_event_type_e>(type);
        if (type == NSFB_EVENT_MOVE_ABSOLUTE) { e.value.vector.x = x; e.value.vector.y = y; }
        else e.value.keycode = static_cast<enum nsfb_key_code_e>(key);
        psplay_fb_push_event(&e);
    }
    void ns_click_key(int key) { ns_push(NSFB_EVENT_KEY_DOWN, key, 0, 0); ns_push(NSFB_EVENT_KEY_UP, key, 0, 0); }
    void update_web(const InputFrame &input, app::Feedback &feedback)
    {
        if (!ns_started_) ns_start();
        if (clock_ - ns_last_t_ > 0.5) { ns_enter_t_ = clock_; ns_armed_ = false; } // (re)entering the page
        ns_last_t_ = clock_;
        { // the page: only the changed rows go to the texture
            std::uint8_t *p = nullptr;
            int w = 0, h = 0, st = 0;
            nsfb_bbox_t d{};
            unsigned seq = 0;
            if (psplay_fb_take_frame(&p, &w, &h, &st, &d, &seq) && p && w > 0 && h > 0)
            {
                if (ns_tex_ == 0 || w != ns_tw_ || h != ns_th_)
                {
                    if (ns_tex_ == 0) glGenTextures(1, &ns_tex_);
                    glBindTexture(GL_TEXTURE_2D, ns_tex_);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                    ns_tw_ = w; ns_th_ = h;
                    d.y0 = 0; d.y1 = h;
                }
                const int y0 = std::clamp(static_cast<int>(d.y0), 0, h), y1 = std::clamp(static_cast<int>(d.y1), 0, h);
                if (y1 > y0 && st == w * 4)
                {
                    glBindTexture(GL_TEXTURE_2D, ns_tex_);
                    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, w, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, p + static_cast<std::size_t>(y0) * st);
                }
            }
        }
        { // downloads started by pages -> PS Play's download manager
            std::vector<std::pair<std::string, std::string>> q;
            { std::lock_guard<std::mutex> lk(ns_dl_mx()); q.swap(ns_dl_q()); }
            for (const auto &dl : q)
            {
                const int id = start_download(dl.second, dl.first, psplay::Downloader::kDir());
                PPL_I("browser", "download %s -> %s (%d)", psplay::redact_url(dl.first).c_str(), dl.second.c_str(), id);
                store_note_ = std::string(T("Download started: ", "Download avviato: ")) + dl.second;
                feedback.play(audio::Cue::open, 0.8f);
            }
        }
        if (kbd_open_) return;
        // pointer (left stick)
        const float sx = input.stick_x, sy = input.stick_y;
        if (std::fabs(sx) > 0.15f || std::fabs(sy) > 0.15f)
        {
            const float mag = std::min(1.0f, std::sqrt(sx * sx + sy * sy));
            const float sp = 4.0f + 22.0f * mag * mag;
            ns_cx_ = std::clamp(ns_cx_ + sx / std::max(mag, 0.001f) * mag * sp, 0.0f, 1919.0f);
            ns_cy_ = std::clamp(ns_cy_ + sy / std::max(mag, 0.001f) * mag * sp, 0.0f, 1079.0f);
            ns_push(NSFB_EVENT_MOVE_ABSOLUTE, 0, static_cast<int>(ns_cx_ * kNsW / 1920.0f), static_cast<int>(ns_cy_ * kNsH / 1080.0f));
        }
        // Cross = mouse button (armed only after it was released once on this page)
        const bool held = input.is_held(Action::confirm);
        if (!held) ns_armed_ = true;
        if (ns_armed_ && held != ns_btn_)
        {
            ns_push(held ? NSFB_EVENT_KEY_DOWN : NSFB_EVENT_KEY_UP, NSFB_KEY_MOUSE_1, 0, 0);
            ns_btn_ = held;
        }
        // scroll: right stick, or d-pad up/down when the left stick is still
        ns_wheel_ += input.stick2_y * 0.45f;
        if (std::fabs(sy) < 0.3f && input.is_pressed(Action::down)) ns_wheel_ += 3.0f;
        if (std::fabs(sy) < 0.3f && input.is_pressed(Action::up)) ns_wheel_ -= 3.0f;
        while (ns_wheel_ >= 1.0f) { ns_click_key(NSFB_KEY_MOUSE_5); ns_wheel_ -= 1.0f; }
        while (ns_wheel_ <= -1.0f) { ns_click_key(NSFB_KEY_MOUSE_4); ns_wheel_ += 1.0f; }
        if (input.stick2_y == 0.0f && std::fabs(ns_wheel_) < 1.0f) ns_wheel_ = 0.0f;
        char url[2048];
        if (input.is_pressed(Action::page_prev)) psplay_ns_command(PSNS_BACK, nullptr);
        if (input.is_pressed(Action::page_next)) psplay_ns_command(PSNS_FORWARD, nullptr);
        if (input.is_pressed(Action::menu)) psplay_ns_command(PSNS_RELOAD, nullptr);
        if (input.is_pressed(Action::north)) { psplay_ns_url(url, sizeof url); kbd_open(93, feedback, url); }
        if (input.is_pressed(Action::west)) kbd_open(94, feedback, "");
        if (input.is_pressed(Action::jump_next) && psplay_ns_url(url, sizeof url) > 0)
        {
            pp_sysbrowser_open(url);
            PPL_I("browser", "open in the PS5 browser: %s", psplay::redact_url(url).c_str());
        }
    }
    void draw_web(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0xffffff));
        if (ns_tex_ != 0) list.image(ns_tex_, {0, 0, 1920, 1080}, gfx::kFullUv, kWhite, 0.0f);
        const int st = psplay_ns_state();
        if (st == 2 || ns_tex_ == 0)
        {
            const char *msg = st == 2 ? psplay_ns_error() : T("Starting the browser...", "Avvio del browser...");
            ui::text(list, fonts.semibold, msg, 960, 540, 30, Color::rgb(0x1b1f2a), gfx::Align::center);
        }
        // pointer
        list.circle(ns_cx_, ns_cy_, 11.0f, Color::rgb(0x000000, 0.55f));
        list.circle(ns_cx_, ns_cy_, 7.0f, ns_btn_ ? page_accent_ : kWhite);
        if (clock_ - ns_enter_t_ < 7.0) // the controls, for a few seconds
        {
            const char *h = T("L stick pointer  \xC2\xB7  Cross click  \xC2\xB7  R stick scroll  \xC2\xB7  L1/R1 back/forward  \xC2\xB7  Triangle address  \xC2\xB7  Square type  \xC2\xB7  Options reload  \xC2\xB7  R2 PS5 browser  \xC2\xB7  Circle home",
                              "Levetta SX puntatore  \xC2\xB7  Croce clic  \xC2\xB7  Levetta DX scorri  \xC2\xB7  L1/R1 indietro/avanti  \xC2\xB7  Triangolo indirizzo  \xC2\xB7  Quadrato scrivi  \xC2\xB7  Options ricarica  \xC2\xB7  R2 browser PS5  \xC2\xB7  Cerchio home");
            const float w = fonts.regular.measure(h, 19.0f) + 48.0f;
            list.rounded_rect({960 - w / 2, 1010, w, 44}, 22, Color::rgb(0x000000, 0.72f));
            ui::text(list, fonts.regular, h, 960, 1039, 19, kWhite, gfx::Align::center);
        }
    }
'''
s = rep(s, '    void draw_ladybird(gfx::DrawList &list) const\n', web + '    void draw_ladybird(gfx::DrawList &list) const\n')
save('src/concepts/psplay.cpp', s)
print('patch_v907_a_browser: ok')
