# v8.98 (a): Gallery - .nomedia, console captures in two albums, 5x4 grids.
#  - A folder with a ".nomedia" file is skipped with everything under it (gallery scans of the app - not the wallpaper
#    picker or the pkg scan, which share scan_media_into - and the web panel's photo albums). Before scanning,
#    PS Play writes .nomedia into its own folders under /data/ps_play that exist (cache, config, themes, catalogs, roms,
#    saves, ladybird...) - never into user content (downloads, recordings, clips, music). The app's asset folders in
#    the package get one too.
#  - /user/av_contents (one folder per game) is no longer split into albums: all its pictures go to "Screenshots" and
#    all its videos to "Screen recordings" (virtual albums), newest first, 5000 each (own cap, the folder albums keep
#    theirs); the console's thumbnail folders are skipped (duplicates). "On this day" still sees them.
#  - Albums grid 5 x 4 (was 4 x 3), photos grid 5 x 4 (was 5 x 3); album tile text resized; "video" for video albums.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1. .nomedia honoured by the scan
a = s.index('    void scan_gallery()')
seg_start = s.rfind('    static void scan_media_into(', 0, a)
assert seg_start > 0
seg = s[seg_start:a]
seg2 = seg.replace('''        while (dirent *de = ::readdir(dir))''', '''        if (s_gal_nomedia && ::access((std::string(dir_path) + "/.nomedia").c_str(), F_OK) == 0) // v8.98: gallery scans only (wallpaper picker, pkg scan unchanged)
        {
            ::closedir(dir);
            return;
        }
        while (dirent *de = ::readdir(dir))''', 1)
assert seg2 != seg
s = s[:seg_start] + seg2 + s[a:]
# 2. scan_gallery: .nomedia marks, av_contents as two virtual albums
s = rep(s, '''        std::vector<std::pair<std::string, std::string>> found;
        // v5.6: /user/av_contents solo con jailbreak (e' enorme e lento)
        if (psplay::g_root)
            scan_media_into("/user/av_contents", {"jpg", "jpeg", "png", "webp", "gif", "bmp", "mp4", "mkv", "mov", "m4v", "webm", "avi"},
                            found, 4); // v7.68: screenshot della console piu' in profondita'
''', '''        std::vector<std::pair<std::string, std::string>> found;
        nomedia_mark(); // v8.98: the app's own folders stay out of the gallery
        s_gal_nomedia = true; // v8.98: .nomedia applies to this scan only
        struct NomediaOff { ~NomediaOff() { s_gal_nomedia = false; } } nomedia_off;
        // v8.98: the console's captures (one folder per game) become two albums, newest first
        std::vector<std::pair<long, std::string>> av_shots, av_recs;
        if (psplay::g_root) av_collect("/user/av_contents", av_shots, av_recs, 6);
''')
s = rep(s, '''        for (auto &album : albums_)
            std::sort(album.second.begin(), album.second.end());
        {''', '''        for (auto &album : albums_)
            std::sort(album.second.begin(), album.second.end());
        { // v8.98: virtual albums of the console's captures, after the sort (they keep the newest-first order)
            auto newest = [](std::vector<std::pair<long, std::string>> &v) {
                std::sort(v.begin(), v.end(), [](const auto &x, const auto &y) { return x.first != y.first ? x.first > y.first : x.second < y.second; });
                std::vector<std::string> out;
                out.reserve(v.size());
                for (auto &e : v) out.push_back(e.second);
                return out;
            };
            if (!av_recs.empty()) albums_.insert(albums_.begin(), {"Screen recordings", newest(av_recs)});
            if (!av_shots.empty()) albums_.insert(albums_.begin(), {"Screenshots", newest(av_shots)});
            for (const auto &e : av_shots) found.push_back({"Screenshots", e.second}); // "On this day" sees them too
            for (const auto &e : av_recs) found.push_back({"Screen recordings", e.second});
            PPL_I("gallery", "console captures: %zu screenshots, %zu screen recordings", av_shots.size(), av_recs.size());
        }
        {''')
helpers = r'''    // ================= v8.98: gallery - .nomedia and the console's captures =================
    static inline bool s_gal_nomedia = false; // set only while scan_gallery runs (scan_media_into is shared)
    // all pictures and videos under /user/av_contents (any depth up to depth), thumbnails and .nomedia folders skipped
    void av_collect(const std::string &dir, std::vector<std::pair<long, std::string>> &shots, std::vector<std::pair<long, std::string>> &recs, int depth) const
    {
        if (depth < 0 || shots.size() >= 5000 && recs.size() >= 5000) return;
        if (::access((dir + "/.nomedia").c_str(), F_OK) == 0) return;
        DIR *d = ::opendir(dir.c_str());
        if (!d) return;
        while (dirent *de = ::readdir(d))
        {
            if (de->d_name[0] == '.') continue;
            const std::string full = dir + "/" + de->d_name;
            struct stat st {};
            if (::stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode))
            {
                std::string low = de->d_name;
                for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (low.find("thumbnail") == std::string::npos && low != "thumbs") av_collect(full, shots, recs, depth - 1);
            }
            else if (has_ext(de->d_name, {"mp4", "mkv", "mov", "m4v", "webm", "avi"}))
            { if (recs.size() < 5000) recs.push_back({static_cast<long>(st.st_mtime), full}); }
            else if (has_ext(de->d_name, {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))
            { if (shots.size() < 5000) shots.push_back({static_cast<long>(st.st_mtime), full}); }
        }
        ::closedir(d);
    }
    // a ".nomedia" in each of the app's own folders that exists (once per run); user content is never marked
    void nomedia_mark()
    {
        static bool done = false;
        if (done) return;
        done = true;
        static const char *const kOwn[] = {"cache", "config", "logs", "torrents", "stats", "iptv", "wallpaper", "themes", "stremio",
                                           "catalogs", "payloads", "payload_store", "saves", "emu", "emuview", "emu_controls", "cheats",
                                           "psplay_cheats", "whisper", "subtitles", "epg", "profiles", "profile", "avatar", "extras",
                                           "extras2", "coverpf", "ps5_art", "services", "svc_accounts", "playlists", "plugins", "wine",
                                           "ladybird", "font", "kbd_kit", "messages", "roms", "certs", "ftp", "models", "https", "thumbs", "covers"};
        int made = 0;
        for (const char *n : kOwn)
        {
            const std::string dir = std::string(psplay::dp("/data/ps_play")) + "/" + n;
            struct stat st {};
            if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
            const std::string mark = dir + "/.nomedia";
            if (::access(mark.c_str(), F_OK) == 0) continue;
            if (FILE *f = std::fopen(mark.c_str(), "wb")) { std::fclose(f); ++made; }
        }
        if (made) PPL_I("gallery", ".nomedia written in %d app folders", made);
    }
'''
s = rep(s, '    void scan_gallery()\n', helpers + '    void scan_gallery()\n')
# 3. grids 5 x 4
s = rep(s, '''            constexpr float cw = 410.0f, chh = 210.0f, gap = 26.0f;
            const float top = 300.0f;
            const int cols = 4, rows_vis = 3; // v7.84: 3 righe visibili, poi scorre''', '''            constexpr float cw = 346.0f, chh = 163.0f, gap = 22.0f; // v8.98: 5 x 4 (was 4 x 3)
            const float top = 300.0f;
            const int cols = 5, rows_vis = 4;''')
s = rep(s, '''                list.rounded_rect({r.x, r.y + r.h - 56, r.w, 56}, 0,
                                  Color::rgb(0x05070f, 0.6f));
                const std::string folder = album.first.substr(album.first.rfind('/') + 1);
                char count[32];
                std::snprintf(count, sizeof(count), "%d", static_cast<int>(album.second.size()));
                ui::text(list, fonts.display, count, r.x + 28, r.y + 84, 60, kWhite);
                ui::text(list, fonts.regular, T("photo", "foto"), r.x + 30, r.y + 112, 20,
                         kWhite.with_alpha(0.6f));
                ui::text(list, sel ? fonts.semibold : fonts.regular, folder.c_str(),
                         r.x + 28, r.y + r.h - 30, 22,
                         kWhite.with_alpha(sel ? 1.0f : 0.7f));''', '''                list.rounded_rect({r.x, r.y + r.h - 46, r.w, 46}, 0,
                                  Color::rgb(0x05070f, 0.6f));
                const std::string folder = album.first.substr(album.first.rfind('/') + 1);
                char count[32];
                std::snprintf(count, sizeof(count), "%d", static_cast<int>(album.second.size()));
                const bool all_video = std::all_of(album.second.begin(), album.second.end(), [](const std::string &p) { return psplay::is_video_path(p); }); // v8.98
                ui::text(list, fonts.display, count, r.x + 22, r.y + 62, 46, kWhite); // v8.98: sized for the 5 x 4 tiles
                ui::text(list, fonts.regular, all_video ? T("video", "video") : T("photo", "foto"), r.x + 24, r.y + 86, 17,
                         kWhite.with_alpha(0.6f));
                const std::string fname = fonts.regular.font ? fonts.regular.font->fit(folder, 20, r.w - 40) : folder;
                ui::text(list, sel ? fonts.semibold : fonts.regular, fname.c_str(),
                         r.x + 22, r.y + r.h - 16, 20,
                         kWhite.with_alpha(sel ? 1.0f : 0.7f));''')
s = rep(s, '''                update_list_nav(input, feedback, static_cast<int>(albums_.size()),
                                gallery_album_, 4);''', '''                update_list_nav(input, feedback, static_cast<int>(albums_.size()),
                                gallery_album_, 5); // v8.98: 5 columns''')
s = rep(s, '''            constexpr float cw = 300.0f, chh = 190.0f, gap = 18.0f;''', '''            constexpr float cw = 300.0f, chh = 160.0f, gap = 18.0f; // v8.98: 4 rows (was 3)''')
s = rep(s, '''                const Rect r{kMargin + col * (cw + gap), top + row * (chh + 52) - off, cw,''', '''                const Rect r{kMargin + col * (cw + gap), top + row * (chh + 25) - off, cw,''')
s = rep(s, '''                                grid_sel_, 5, 242.0f); // v7.68: passo vero della griglia''', '''                                grid_sel_, 5, 185.0f); // v8.98: row step of the 5 x 4 grid (was 242)''')
save('src/concepts/psplay.cpp', s)
# 4. the web panel's album scan honours .nomedia too
c = load('src/ppcore/pp_webui.c')
c = rep(c, '''                if (stat(dp, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
                sd = opendir(dp);''', '''                if (stat(dp, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
                { char nm[1100]; snprintf(nm, sizeof nm, "%s/.nomedia", dp); if (access(nm, F_OK) == 0) continue; } /* v8.98 */
                sd = opendir(dp);''')
save('src/ppcore/pp_webui.c', c)
# 5. the app's asset folders in the package
made = 0
for d in sorted(os.listdir(os.path.join(ROOT, 'assets'))):
    p = os.path.join(ROOT, 'assets', d)
    if os.path.isdir(p):
        open(os.path.join(p, '.nomedia'), 'wb').close(); made += 1
print('patch_v898_a_gallery: ok (%d asset folders marked)' % made)
