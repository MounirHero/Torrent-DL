# v8.69 (b): Screensaver (queued request).
#  - Sources: Gallery photos (as before), the pic1/pic0 pictures of installed games (/user/appmeta/<id>), and the Shop's
#    cached covers and backgrounds (they were excluded on purpose). New setting System > Power > Screensaver photos:
#    Everything / Gallery / Games / Shop / Gallery and games.
#  - Posters (portrait covers) are shown whole in the centre over a dimmed, enlarged copy of themselves.
#  - A gentle "Ken Burns" depth effect: each photo zooms smoothly from 1% to 7% with a slight drift in a direction that
#    changes from photo to photo, and the next photo cross-fades over the previous one (10 s each).
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# setting 84 (System > Power)
s = rep(s, '''            {T("Subtitles from audio (Whisper)", "Sottotitoli dall'audio (Whisper)"), &tool_row_, 0, 0, kJbNames}, // v8.61''',
        '''            {T("Subtitles from audio (Whisper)", "Sottotitoli dall'audio (Whisper)"), &tool_row_, 0, 0, kJbNames}, // v8.61
            {T("Screensaver photos", "Foto dello screensaver"), &saver_src_, 0, 4, nullptr},                     // v8.69''')
s = rep(s, '''        {67, 69, -1},                       // 119 Power''', '''        {67, 69, 84, -1},                   // 119 Power (v8.69: + screensaver photos)''')
s = rep(s, '''        Row rows[84]; // v8.10..v8.59 + v8.61: Whisper subtitles''', '''        Row rows[85]; // v8.10..v8.61 + v8.69: screensaver photos''')
s = rep(s, '''        rows[76] = {T("Text size", "Dimensione del testo"), ""}; // v8.40''', '''        rows[84] = {T("Screensaver photos", "Foto dello screensaver"), ""}; // v8.69
        {
            static const char *const kSS[] = {"Everything", "Gallery", "Games", "Shop", "Gallery and games"};
            static const char *const kSSi[] = {"Tutto", "Galleria", "Giochi", "Shop", "Galleria e giochi"};
            std::snprintf(rows[84].value, 32, "%s", lang_ == 1 ? kSSi[std::clamp(saver_src_, 0, 4)] : kSS[std::clamp(saver_src_, 0, 4)]);
        }
        rows[76] = {T("Text size", "Dimensione del testo"), ""}; // v8.40''')
s = rep(s, '''            if (settings_sel_ == 76) // v8.40: text size''', '''            if (settings_sel_ == 84) // v8.69: screensaver photo sources (rescanned)
            {
                if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/saver_src.txt"), "wb")) { std::fprintf(sf, "%d\\n", saver_src_); std::fclose(sf); }
                saver_scan_.store(0);
            }
            if (settings_sel_ == 76) // v8.40: text size''')
s = rep(s, '''            if (FILE *wf = std::fopen(psplay::dp("/data/ps_play/config/whisper_subs.txt"), "rb")) // v8.61''', '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/saver_src.txt"), "rb")) // v8.69
            { int v = 0; if (std::fscanf(sf, "%d", &v) == 1) saver_src_ = std::clamp(v, 0, 4); std::fclose(sf); }
            if (FILE *wf = std::fopen(psplay::dp("/data/ps_play/config/whisper_subs.txt"), "rb")) // v8.61''')
# sources
s = rep(s, '''                std::vector<std::pair<std::string, std::string>> found;
                static const char *kRoots[] = {"/data/ps_play", "/mnt/usb0", "/mnt/usb1"};
                for (const char *r : kRoots) scan_media_into(r, {"jpg", "jpeg", "png", "webp"}, found, 3);
                std::vector<std::string> v;
                for (const auto &f : found)
                    if (f.second.find("/cache/") == std::string::npos && f.second.find("/covers/") == std::string::npos &&
                        f.second.find("/backgrounds/") == std::string::npos)
                        v.push_back(f.second);''', '''                std::vector<std::pair<std::string, std::string>> found;
                static const char *kRoots[] = {"/data/ps_play", "/mnt/usb0", "/mnt/usb1"};
                for (const char *r : kRoots) scan_media_into(r, {"jpg", "jpeg", "png", "webp"}, found, 3);
                const int src = saver_src_; // v8.69: 0 everything, 1 gallery, 2 games, 3 shop, 4 gallery + games
                const bool want_gal = src == 0 || src == 1 || src == 4, want_games = src == 0 || src == 2 || src == 4, want_shop = src == 0 || src == 3;
                std::vector<std::string> v;
                for (const auto &f : found)
                {
                    const bool shop = f.second.find("/covers/") != std::string::npos || f.second.find("/backgrounds/") != std::string::npos;
                    if (shop ? want_shop : (want_gal && f.second.find("/cache/") == std::string::npos)) v.push_back(f.second);
                }
                if (want_games) // pictures of the installed games
                    if (DIR *d = ::opendir("/user/appmeta"))
                    {
                        while (dirent *e = ::readdir(d))
                        {
                            if (e->d_name[0] == '.') continue;
                            for (const char *pic : {"/pic1.png", "/pic0.png"})
                            {
                                const std::string p = std::string("/user/appmeta/") + e->d_name + pic;
                                if (::access(p.c_str(), R_OK) == 0) { v.push_back(p); break; }
                            }
                        }
                        ::closedir(d);
                    }
                PPL_I("saver", "%zu pictures (sources %d)", v.size(), src);''')
s = rep(s, '''        saver_t_ += dt;
        if (saver_t_ >= 8.0) { saver_t_ = 0; ++saver_idx_; }''', '''        saver_t_ += dt;
        if (saver_t_ >= 10.0) { saver_t_ = 0; ++saver_idx_; } // v8.69: 10 s, the next fades over the previous''')
# drawing: Ken Burns + cross-fade + posters whole
a = s.index('''        auto &cc = psplay::CoverCache::get();
        cc.request_hd(next); // ready before it is needed''')
b = s.index('''        char hm[8];
        const std::time_t now = std::time(nullptr);''', a)
s = s[:a] + r'''        std::string prev;
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(saver_mx_));
            prev = saver_idx_ > 0 ? saver_photos_[static_cast<std::size_t>(saver_idx_ - 1) % saver_photos_.size()] : std::string();
        }
        auto &cc = psplay::CoverCache::get();
        cc.request_hd(next); // ready before it is needed
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000));
        // v8.69: "Ken Burns" - a slow eased zoom (1% -> 7%) with a slight drift that changes direction for every photo
        auto draw_photo = [&](const std::string &path, int idx, double t, float alpha) {
            std::uint32_t tex = cc.texture_hd_if_ready(path);
            if (!tex) { cc.request_hd(path); tex = cc.texture_if_ready(path); if (!tex) cc.texture(path); }
            if (!tex || alpha <= 0.0f) return;
            const float u = static_cast<float>(std::clamp(t / 11.2, 0.0, 1.0));
            const float e = u * u * (3.0f - 2.0f * u); // smoothstep
            const float z = 1.01f + 0.06f * e;
            const float ang = static_cast<float>((idx * 2654435761u) % 360u) * 0.0174533f;
            const float dx = std::cos(ang) * 28.0f * e, dy = std::sin(ang) * 18.0f * e;
            const bool poster = path.find("/covers/") != std::string::npos;
            const float W = gfx::kVirtualWidth, H = gfx::kVirtualHeight;
            if (poster) // shown whole, over a dimmed enlarged copy of itself
            {
                const float bw = W * 1.15f * z, bh = H * 1.15f * z;
                list.image(tex, {(W - bw) * 0.5f + dx, (H - bh) * 0.5f + dy, bw, bh}, gfx::kFullUv, kWhite.with_alpha(alpha * 0.28f), 0.0f);
                const float ph = H * 0.86f * z, pw = ph * 2.0f / 3.0f;
                list.shadow({(W - pw) * 0.5f + 10, (H - ph) * 0.5f + 24, pw, ph}, 18, 50, Color::rgb(0x000000, 0.7f * alpha));
                list.image(tex, {(W - pw) * 0.5f + dx * 0.4f, (H - ph) * 0.5f + dy * 0.4f, pw, ph}, gfx::kFullUv, kWhite.with_alpha(alpha), 18.0f);
                return;
            }
            const float w = W * z, h = H * z;
            list.image(tex, {(W - w) * 0.5f + dx, (H - h) * 0.5f + dy, w, h}, gfx::kFullUv, kWhite.with_alpha(alpha), 0.0f);
        };
        const float fade = static_cast<float>(std::min(1.0, saver_t_ / 1.4));
        if (!prev.empty() && fade < 1.0f) draw_photo(prev, saver_idx_ - 1, saver_t_ + 10.0, 1.0f); // previous one, still moving
        draw_photo(cur, saver_idx_, saver_t_, fade);
''' + s[b:]
s = rep(s, '''    int saver_on_ = 1;''', '''    int saver_on_ = 1;
    int saver_src_ = 0; // v8.69: 0 everything, 1 gallery, 2 games, 3 shop, 4 gallery + games''')
save('src/concepts/psplay.cpp', s)
print('patch_v869_b_screensaver: ok')
