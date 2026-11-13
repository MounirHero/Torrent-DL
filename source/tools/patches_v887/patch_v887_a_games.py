# v8.87 (a): only games that are really installed.
#  The v8.76 log: CUSA00001 failed with 0x80940031 = SCE_LNC_ERROR_APP_NOT_FOUND (not installed). v8.76 also lists the titles
#  of /user/appmeta, which keeps the data of removed titles too. A title found only there is now asked to the system
#  (sceAppInstUtilAppExists, through the libSceAppInstUtil module the PKG installer already loads - no new import) and
#  hidden when not installed; when the system cannot answer it stays. Initialize is shared with the PKG installer (one call
#  per process, under a mutex: a second Initialize could fail and break PKG installs).
#  A launch that still ends with 0x80940031 says so plainly.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/psplay/pkginstall.hpp')
p = rep(p, '''inline int g_last_stage = 0; // 1 modulo, 2 dlsym, 3 init''', '''inline int g_last_stage = 0; // 1 modulo, 2 dlsym, 3 init
inline int g_inited = 0;      // v8.87: Initialize done (shared with app_exists)
inline std::mutex g_init_mx;  // v8.87: the installer runs on a worker thread''')
p = rep(p, '''        const int ir = g_init();
        if (ir != 0)''', '''        int ir = 0;
        {
            std::lock_guard<std::mutex> lk(g_init_mx); // v8.87: one Initialize per process
            ir = g_inited ? 0 : g_init();
            if (ir == 0) g_inited = 1;
        }
        if (ir != 0)''')
p = rep(p, '''struct Job
{
    char path[768];
};

} // namespace pkg_detail''', '''struct Job
{
    char path[768];
};
// v8.87: is a title really installed? (/user/appmeta keeps the data of removed titles too) - 1 yes, 0 no, -1 unknown
inline int app_exists(const char *tid)
{
    typedef int (*ExistsFn)(const char *, int *);
    static ExistsFn fn = nullptr;
    static int tried = 0;
    {
        std::lock_guard<std::mutex> lk(g_init_mx);
        if (!tried)
        {
            tried = 1;
            if (g_module < 0)
            {
                const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
                if (h >= 0) g_module = h;
            }
            if (g_module >= 0)
            {
                if (!g_init) sceKernelDlsym(g_module, "sceAppInstUtilInitialize", reinterpret_cast<void **>(&g_init));
                sceKernelDlsym(g_module, "sceAppInstUtilAppExists", reinterpret_cast<void **>(&fn));
                if (fn && g_init && !g_inited && g_init() == 0) g_inited = 1;
                if (!g_inited) fn = nullptr;
            }
        }
    }
    if (!fn || !tid) return -1;
    int flag = 0;
    const int rc = fn(tid, &flag);
    return rc == 0 ? (flag ? 1 : 0) : -1;
}
} // namespace pkg_detail''')
if '#include <mutex>' not in p:
    p = p.replace('namespace psplay', '#include <mutex>\nnamespace psplay', 1)
save('src/psplay/pkginstall.hpp', p)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                if (!ok || tid.rfind("NPXS", 0) == 0 || tid == "PSPL47000" || !seen.insert(tid).second) continue;''', '''                if (!ok || tid.rfind("NPXS", 0) == 0 || tid == "PSPL47000" || !seen.insert(tid).second) continue;
                if (std::strcmp(root, "/user/appmeta") == 0 && psplay::pkg_detail::app_exists(tid.c_str()) == 0) // v8.87
                {
                    PPL_I("games", "%s: only its data is left in appmeta (not installed) - hidden", tid.c_str());
                    continue;
                }''')
s = rep(s, '''        PPL_I("gametools", "avvio %s: rc=0x%08x (%s)", tid.c_str(), static_cast<unsigned>(rc), via);
        return rc >= 0;''', '''        PPL_I("gametools", "avvio %s: rc=0x%08x (%s)", tid.c_str(), static_cast<unsigned>(rc), via);
        gd_last_rc_ = rc; // v8.87
        return rc >= 0;''')
msg = '''(gd_last_rc_ == static_cast<int>(0x80940031u) ? std::string(T("This game is not installed on the console (only its data is left): ", "Questo gioco non e' installato sulla console (ne restano solo i dati): ")) : std::string(T("The game could not be started: ", "Il gioco non parte: ")))'''
s = rep(s, '''                store_note_ = gd_launch(f[1]) ? std::string(T("Starting ", "Avvio ")) + f[1] : std::string(T("The game could not be started: ", "Il gioco non parte: ")) + f[1];''',
        '''                store_note_ = gd_launch(f[1]) ? std::string(T("Starting ", "Avvio ")) + f[1] : ''' + msg + ''' + f[1]; // v8.87''')
s = rep(s, '''            store_note_ = gd_launch(a.arg) ? std::string(T("Starting ", "Avvio ")) + a.arg : std::string(T("The game could not be started: ", "Il gioco non parte: ")) + a.arg;''',
        '''            store_note_ = gd_launch(a.arg) ? std::string(T("Starting ", "Avvio ")) + a.arg : ''' + msg + ''' + a.arg; // v8.87''')
s = rep(s, '''    int start_last_ = 0, nextep_auto_ = 1, confirm_del_ = 1, show_clock_ = 0;''', '''    int start_last_ = 0, nextep_auto_ = 1, confirm_del_ = 1, show_clock_ = 0;
    int gd_last_rc_ = 0; // v8.87: result of the last game launch''')
s = rep(s, '''                store_note_ = gd_launch(detail_tid_) ? T("Starting the game...", "Avvio del gioco...")
                                                     : T("Could not start the game", "Impossibile avviare il gioco");''', '''                store_note_ = gd_launch(detail_tid_) ? T("Starting the game...", "Avvio del gioco...")
                              : gd_last_rc_ == static_cast<int>(0x80940031u) ? T("This game is not installed on the console (only its data is left)", "Questo gioco non e' installato sulla console (ne restano solo i dati)") // v8.87
                                                     : T("Could not start the game", "Impossibile avviare il gioco");''')
save('src/concepts/psplay.cpp', s)
print('patch_v887_a_games: ok')
