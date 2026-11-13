# v9.25 (a): fixes from the v9.24 console log and the user's list.
#  1) CRASH on the browser page after R2 (SIGSEGV rip 0x0, main thread, update_page): pp_sysbrowser_open() called
#     sceSystemServiceLaunchWebBrowser / sceShellCoreUtilLaunchByUri directly; when the firmware does not export them
#     the import stays 0 and the call jumps to address 0. Both are now weak and checked before the call.
#  2) Browser: probe 6 proved the network (same libcurl + CA list: HTTP 200, 3108 B, 0.5 s) - probe removed. NetSurf
#     accepts "-v" (its own detailed log) ONLY as argv[1] (utils/log.c nslog_init); v9.14 put it last and it was
#     refused. Now argv[1] = "-v": netsurf.log will show what NetSurf does with the page.
#  3) Slow app with music + downloads/torrents: the main thread waited up to 1.5 s inside video_.open() (150 x 10 ms,
#     log: 430-1530 ms "logica" on every track change / channel, longer while downloads use the disk and network).
#     open(url, start, wait): music (bgm_play) and IPTV channels no longer wait - opening continues in background as it
#     already did after 1.5 s; failures come back through the usual error path. Other callers unchanged.
#  4) Jailbreak News: the user's sites added to the built-in list (feeds checked: gamesradar feeds.xml, PlayStation
#     Blog / Pixpen / PSX Extreme / Mighty Gadget WordPress feeds, PS5 Home, Push Square /feeds/latest, N4G best guess).
#  5) Web panel: only HTTP on port 2124 (the HTTPS option is gone and forced off); "PIN" becomes "PIN or password":
#     4-32 characters, letters/digits/symbols (no spaces), password field on the login page; 5 wrong tries = 30 s pause.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# 1
c = load('src/ppcore/pp_capture.c')
c = rep(c, '''    extern int sceSystemServiceLaunchWebBrowser(const char *uri, void *reserved);''',
           '''    extern int sceSystemServiceLaunchWebBrowser(const char *uri, void *reserved) __attribute__((weak)); /* v9.25 */''')
c = rep(c, '''    int r = sceSystemServiceLaunchWebBrowser(url, NULL);''', '''    if (!sceSystemServiceLaunchWebBrowser) { /* v9.25: not exported by this firmware - calling it jumped to 0 */
        cap_log("sysbrowser: sceSystemServiceLaunchWebBrowser not available");
        return -6;
    }
    int r = sceSystemServiceLaunchWebBrowser(url, NULL);''')
c = rep(c, '''        int sceShellCoreUtilLaunchByUri(const char *uri, void *a, int b);''', '''        int sceShellCoreUtilLaunchByUri(const char *uri, void *a, int b) __attribute__((weak)); /* v9.25 */
        if (!sceShellCoreUtilLaunchByUri) return r;''')
save('src/ppcore/pp_capture.c', c)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''            pp_sysbrowser_open(url);
            PPL_I("browser", "open in the PS5 browser: %s", psplay::redact_url(url).c_str());''', '''            const int rr = pp_sysbrowser_open(url); // v9.25: -6 = not available on this firmware (was a crash)
            PPL_I("browser", "open in the PS5 browser: %s -> %d", psplay::redact_url(url).c_str(), rr);
            if (rr != 0)
                store_note_ = T("The PS5 browser cannot be opened from here on this firmware", "Il browser della PS5 non si apre da qui con questo firmware");''')
# 2
p = rep(p, '''        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1920", a5[] = "-h", a6[] = "1080"; // v9.21
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, nullptr}; // v9.19: no "-v" (NetSurf refused it)''', '''        static char a0[] = "nsfb", av[] = "-v", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1920", a5[] = "-h", a6[] = "1080";
        char *argv[] = {a0, av, a1, a2, a3, a4, a5, a6, nullptr}; // v9.25: "-v" must be argv[1] (NetSurf's own log)''')
p = rep(p, '''        netsurf_fb_main(7, argv);''', '''        netsurf_fb_main(8, argv);''')
a = p.index('        psplay::ns_probe_net("https://html.duckduckgo.com/html/"')
b = p.index('; // v9.23', a) + len('; // v9.23')
p = p[:a] + '        // v9.25: probe 6 removed - the network works (v9.24 log: HTTP 200 in 0.5 s)' + p[b:]
# 3
p = rep(p, '''        if (!video_.open(tr.second))
        {
            mu_note_ = T("Format not playable: ", "Formato non riproducibile: ") + tr.first;''', '''        if (!video_.open(tr.second, 0.0, false)) // v9.25: no wait on the UI thread
        {
            mu_note_ = T("Format not playable: ", "Formato non riproducibile: ") + tr.first;''')
p = rep(p, '''        zap_t_ = 0.0f;
        if (video_.open(ch.url))''', '''        zap_t_ = 0.0f;
        if (video_.open(ch.url, 0.0, false)) // v9.25''')
p = rep(p, '''                if (video_.open(ch.url))
                {
                    // v8.34: straight to full screen with sound (no preview in the pane)''', '''                if (video_.open(ch.url, 0.0, false)) // v9.25: no wait on the UI thread
                {
                    // v8.34: straight to full screen with sound (no preview in the pane)''')
# 4
p = rep(p, '''            {"Wololo", "https://wololo.net/feed/"}, {"PSXHax", "https://www.psxhax.com/forums/-/index.rss"}};''', '''            {"Wololo", "https://wololo.net/feed/"}, {"PSXHax", "https://www.psxhax.com/forums/-/index.rss"},
            // v9.25: the user's sites
            {"GamesRadar+", "https://www.gamesradar.com/feeds.xml"}, {"PS5 Home", "https://ps5home.com/feed"},
            {"PSX Extreme", "https://psxextreme.com/category/news/ps5/feed/"}, {"Mighty Gadget", "https://mightygadget.co.uk/tag/ps5/feed/"},
            {"PlayStation Blog", "https://blog.playstation.com/category/ps5/feed/"}, {"Pixpen", "https://pixpen.co.uk/category/ps5/feed/"},
            {"N4G", "https://n4g.com/rss/news?channel=ps5&sort=latest"}, {"Push Square", "https://www.pushsquare.com/feeds/latest"}};''')
p = rep(p, '''        if (v.empty()) v = {"https://wololo.net/feed/", "https://www.psxhax.com/forums/-/index.rss"}; // v8.75: PSX-Place answers 403''', '''        if (v.empty()) // v8.75: PSX-Place answers 403; v9.25: every built-in site
            for (const auto &pr : nw_presets()) v.push_back(pr.second);''')
# 5
p = rep(p, '''        {62, 94, 95, -1}, // v9.24: FTP server (row 24) removed''', '''        {62, 94, -1}, // v9.24: FTP server (row 24) removed; v9.25: HTTPS (row 95) removed - plain HTTP on 2124''')
p = rep(p, '''if (std::fscanf(f, "%d", &v) == 1) https_on_ = v ? 1 : 0;''', '''if (std::fscanf(f, "%d", &v) == 1) https_on_ = 0; /* v9.25: HTTPS removed */''')
p = rep(p, '''        if (kbd_target_ == 92) // v8.94: web panel PIN - 4 to 8 digits, empty removes it
        {
            std::string p;
            for (char ch : q) if (ch >= '0' && ch <= '9') p += ch;''', '''        if (kbd_target_ == 92) // v8.94: web panel PIN; v9.25: PIN or password - 4 to 32 characters, no spaces
        {
            std::string p;
            for (char ch : q) if (static_cast<unsigned char>(ch) > 32 && ch != 127) p += ch;''')
p = rep(p, '''            else if (p.size() < 4 || p.size() > 8 || p.size() != q.size())
                store_note_ = T("The PIN must be 4 to 8 digits", "Il PIN deve avere da 4 a 8 cifre");''', '''            else if (p.size() < 4 || p.size() > 32 || p.size() != q.size())
                store_note_ = T("PIN or password: 4 to 32 characters, no spaces", "PIN o password: da 4 a 32 caratteri, senza spazi");''')
p = rep(p, '''        rows[94] = {T("Web panel PIN", "PIN del pannello web"), ""}; // v8.94''', '''        rows[94] = {T("Web panel PIN or password", "PIN o password del pannello web"), ""}; // v8.94, v9.25''')
p = rep(p, '''            {T("Web panel PIN", "PIN del pannello web"), &tool_row_, 0, 0, kJbNames},''', '''            {T("Web panel PIN or password", "PIN o password del pannello web"), &tool_row_, 0, 0, kJbNames},''')
save('src/concepts/psplay.cpp', p)
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''    bool open(const std::string &url, double start_at = 0.0)''', '''    bool open(const std::string &url, double start_at = 0.0, bool wait = true) // v9.25: wait=false never blocks the caller''')
v = rep(v, '''        for (int i = 0; i < 150 && !opened_ && !failed_; ++i)
            usleep(10000);''', '''        for (int i = 0; wait && i < 150 && !opened_ && !failed_; ++i)
            usleep(10000);''')
save('src/psplay/video_engine_ps5.hpp', v)
w = load('src/ppcore/pp_webui.c')
w = rep(w, 'static char g_pin[16];', 'static char g_pin[64]; /* v9.25: PIN or password, up to 32 characters */')
w = rep(w, '''    char pin[16] = {0};
    if (body) query_param(body, "pin", pin, sizeof pin);''', '''    char pin[64] = {0};
    if (body) query_param(body, "pin", pin, sizeof pin);''')
w = rep(w, '''<p>Enter the web panel PIN set on the PS5.</p><input name=pin type=password inputmode=numeric autocomplete=current-password \"
             \"maxlength=8 autofocus>''', '''<p>Enter the web panel PIN or password set on the PS5.</p><input name=pin type=password autocomplete=current-password \"
             \"maxlength=32 autofocus>''')
w = rep(w, '''"Too many wrong PINs: wait 30 seconds."''', '''"Too many wrong attempts: wait 30 seconds."''')
save('src/ppcore/pp_webui.c', w)
print('patch_v925_a_fixes: ok')
