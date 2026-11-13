# v8.62 (a): fixes from the v8.59 console logs and the user's report
#  1) Games did not start: sceLncUtilLaunchApp was looked for only in libSceLncUtil.sprx (not loadable here, log:
#     "LncUtil modulo=-2147352574 sym=0"), then SystemService answered 0x80940005. The SDK exports
#     sceLncUtilLaunchApp from libSceSystemService, which the app already loads: look there first.
#  2) PKG install had a fake progress (15% -> send to etaHEN -> 100%) and no real "completed": the "install
#     finished" log fired when the package was SENT. Now the title ID is read from the PKG header (content ID at
#     0x40, magic 7F 'CNT'), and /user/app/<ID>/app.pkg is watched: progress grows with the installed size and
#     "Installation complete" shows when it reaches the package size and stops growing.
#  3) Daily video limit: a "time is almost up" warning 5 minutes before, and "Time is up - go take a rest!".
#  4) Video: the frame texture is recreated for every new video (before, only when the resolution changed, so a
#     new video of the same size could show the previous one's last frame); the first frame is logged.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1) launch
s = rep(s, '''        int (*lnc)(const char *, const char **, LncParam *) = nullptr;
        const int32_t hl = sceKernelLoadStartModule("/system/common/lib/libSceLncUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (hl >= 0)
            sceKernelDlsym(hl, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));''', '''        int (*lnc)(const char *, const char **, LncParam *) = nullptr;
        // v8.62: the SDK exports sceLncUtilLaunchApp from libSceSystemService (already loaded by the app);
        // libSceLncUtil.sprx does not load here (v8.59 log: module=-2147352574)
        const int32_t hss = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (hss >= 0)
            sceKernelDlsym(hss, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));
        PPL_I("gametools", "LncUtil in SystemService: module=%d sym=%d", static_cast<int>(hss), lnc ? 1 : 0);
        int32_t hl = hss;
        if (!lnc)
        {
            hl = sceKernelLoadStartModule("/system/common/lib/libSceLncUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
            if (hl >= 0)
                sceKernelDlsym(hl, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));
        }''')
# 2) PKG tracking on the main thread
s = rep(s, '''        // v7.20: a fine installazione PKG la nuova app compare subito nelle tile''', '''        pkg_track_tick(); // v8.62: real install progress and completion
        // v7.20: a fine installazione PKG la nuova app compare subito nelle tile''')
impl = r'''    // ================= v8.62: real PKG install progress =================
    double pkg_track_t_ = 0, pkg_track_start_ = -1, pkg_track_stable_ = 0;
    long long pkg_track_last_ = -1;
    void pkg_track_tick()
    {
        if (!psplay::g_pkg_track_tid[0] || psplay::g_pkg_installing) return;
        if (pkg_track_start_ < 0) { pkg_track_start_ = clock_; pkg_track_last_ = -1; pkg_track_stable_ = 0; }
        if (clock_ - pkg_track_t_ < 3.0) return;
        const double step = clock_ - pkg_track_t_;
        pkg_track_t_ = clock_;
        const std::string tid = psplay::g_pkg_track_tid;
        struct stat st {};
        const long long sz = ::stat(("/user/app/" + tid + "/app.pkg").c_str(), &st) == 0 ? static_cast<long long>(st.st_size) : -1;
        const long long want = psplay::g_pkg_track_size;
        if (sz > 0 && want > 0)
            psplay::g_pkg_install_progress = std::clamp(static_cast<int>(20 + 79.0 * sz / want), 20, 99);
        if (sz == pkg_track_last_ && sz > 0) pkg_track_stable_ += step; else pkg_track_stable_ = 0;
        pkg_track_last_ = sz;
        const bool done = sz > 0 && want > 0 && sz >= want * 98 / 100 && pkg_track_stable_ >= 6.0;
        if (done)
        {
            psplay::g_pkg_install_progress = 100;
            std::snprintf(psplay::g_pkg_install_status, sizeof(psplay::g_pkg_install_status), "Installation complete: %s", tid.c_str());
            store_note_ = std::string(T("Installation complete: ", "Installazione completata: ")) + tid;
            PPL_I("pkg", "install complete %s (%lld bytes)", tid.c_str(), sz);
            scan_games();
            psplay::g_pkg_track_tid[0] = 0;
            pkg_track_start_ = -1;
        }
        else if (clock_ - pkg_track_start_ > 3600.0)
        {
            std::snprintf(psplay::g_pkg_install_status, sizeof(psplay::g_pkg_install_status), "Could not confirm the install of %s", tid.c_str());
            PPL_W("pkg", "install of %s not confirmed after 60 min (app.pkg %lld of %lld)", tid.c_str(), sz, want);
            psplay::g_pkg_track_tid[0] = 0;
            pkg_track_start_ = -1;
        }
        else
            std::snprintf(psplay::g_pkg_install_status, sizeof(psplay::g_pkg_install_status), "Installing %s on the console...", tid.c_str());
    }
'''
s = rep(s, '    // ================= v8.21: photo screensaver =================', impl + '    // ================= v8.21: photo screensaver =================')
# 3) daily limit warnings
s = rep(s, '''        static const int kMin[] = {0, 30, 60, 90, 120, 180};
        if (day_limit_ > 0 && day_secs_ >= kMin[std::clamp(day_limit_, 0, 5)] * 60L + day_extra_)
        {
            playing_ = false;
            video_.set_paused(true);
            store_note_ = pin_.empty() ? T("Daily video limit reached", "Limite video giornaliero raggiunto")''', '''        static const int kMin[] = {0, 30, 60, 90, 120, 180};
        const long limit_s = kMin[std::clamp(day_limit_, 0, 5)] * 60L + day_extra_;
        if (day_limit_ > 0 && day_secs_ >= limit_s - 300 && day_secs_ < limit_s && day_warned_ != limit_s) // v8.62
        {
            day_warned_ = limit_s;
            store_note_ = T("Time is almost up: about 5 minutes left", "Il tempo sta per scadere: restano circa 5 minuti");
            PPL_I("limit", "5 minutes left");
        }
        if (day_limit_ > 0 && day_secs_ >= limit_s)
        {
            playing_ = false;
            video_.set_paused(true);
            store_note_ = pin_.empty() ? T("Time is up - go take a rest!", "Tempo scaduto: vai a riposarti!")''')
s = rep(s, '''    long day_extra_ = 0;     // seconds added with the PIN today''', '''    long day_extra_ = 0;     // seconds added with the PIN today
    long day_warned_ = -1;   // v8.62: limit for which the 5-minute warning was shown''')
# 4) new video -> new texture
s = rep(s, '''            if (fg_w_ != vw || fg_h_ != vh)
            {
                for (unsigned tex : {video_tex_, fg_prev_})''', '''            if (fg_media_ != media_path_) // v8.62: a new video always gets fresh textures
            {
                fg_media_ = media_path_;
                fg_w_ = fg_h_ = 0;
                PPL_I("video", "first frame %dx%d", vw, vh);
            }
            if (fg_w_ != vw || fg_h_ != vh)
            {
                for (unsigned tex : {video_tex_, fg_prev_})''')
s = rep(s, '''    mutable int fg_w_ = 0, fg_h_ = 0;''', '''    mutable int fg_w_ = 0, fg_h_ = 0;
    mutable std::string fg_media_; // v8.62''')
save('src/concepts/psplay.cpp', s)
# PKG: read the title ID and start tracking after a successful send
p = load('src/psplay/pkginstall.hpp')
p = rep(p, '''extern "C" char g_pkg_install_status[96];''', '''extern "C" char g_pkg_install_status[96];
inline char g_pkg_track_tid[16];      // v8.62: title being installed (watched by the app)
inline long long g_pkg_track_size = 0; // v8.62: package size
// v8.62: PS4-format PKG: magic 7F 'C' 'N' 'T', content ID (36 chars) at 0x40, title ID = chars 7..15
inline bool pkg_title_id(const char *path, char out[16], long long *size)
{
    out[0] = 0;
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    unsigned char h[0x70] = {0};
    const size_t n = std::fread(h, 1, sizeof(h), f);
    std::fseek(f, 0, SEEK_END);
    *size = std::ftell(f);
    std::fclose(f);
    if (n < 0x70 || h[0] != 0x7F || h[1] != 'C' || h[2] != 'N' || h[3] != 'T') return false;
    char cid[37] = {0};
    std::memcpy(cid, h + 0x40, 36);
    if (std::strlen(cid) < 16 || cid[6] != '-') return false;
    std::memcpy(out, cid + 7, 9);
    out[9] = 0;
    return true;
}''')
p = rep(p, '''    if (ret == 0)
    {
        g_pkg_install_progress = 100;
        std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                      "Sent to etaHEN - installing on the console");
    }''', '''    if (ret == 0)
    {
        long long sz = 0;
        if (pkg_title_id(j->path, g_pkg_track_tid, &sz)) // v8.62: the app follows the real install
        {
            g_pkg_track_size = sz;
            g_pkg_install_progress = 20;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status), "Installing %s on the console...", g_pkg_track_tid);
        }
        else
        {
            g_pkg_install_progress = 100;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                          "Sent to etaHEN - installing on the console");
        }
    }''')
save('src/psplay/pkginstall.hpp', p)
print('patch_v862_a_fixes: ok')
