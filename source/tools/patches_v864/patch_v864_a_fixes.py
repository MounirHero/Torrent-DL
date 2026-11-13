# v8.64 (a): user-reported issues
#  1) Recent files missed Stremio and most other sources: of 17 places that open a video only 6 recorded history
#     (missing: Stremio sx_play, IPTV, Jellyfin/Emby/Kodi, torrents, DLNA, YouTube, browser, phone cast...).
#     One central hook records any new video; record_history remembers the last path so the 6 that already
#     record are not duplicated.
#  2) Streaming: a centred row of 3D service icons with no card backgrounds; the selected icon is much bigger,
#     its description is shown under the row.
#  3) Emulators: the game list drew the old console grid behind it; now the 3D console row, dimmed.
#  4) File manager: going up to a parent that cannot be listed (e.g. /mnt) made load_dir fall back to the
#     sources list. Unreadable parents are skipped; from a source's root Circle returns to the sources.
#  5) Gallery: failed video thumbnails are written to the log (tag gallery) to find the cause on the console.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1) history
s = rep(s, '''    void record_history(const char *type, const std::string &name, const std::string &path)
    {''', '''    void record_history(const char *type, const std::string &name, const std::string &path)
    {
        last_recorded_path_ = path; // v8.64''')
s = rep(s, '''        sr_tick();           // v8.58: screen reader''', '''        sr_tick();           // v8.58: screen reader
        hist_tick();         // v8.64: every video goes to Recent''')
hist = r'''    // ================= v8.64: every played video goes to Recent =================
    std::string hist_seen_, last_recorded_path_;
    void hist_tick()
    {
        if (page_ != Page::video || !playing_ || media_path_.empty() || media_path_ == hist_seen_) return;
        hist_seen_ = media_path_;
        if (media_path_ == last_recorded_path_) return; // already recorded where it was opened
        std::string name = media_name_;
        if (name.empty())
        {
            name = media_path_.substr(media_path_.find_last_of('/') + 1);
            const std::size_t q = name.find('?');
            if (q != std::string::npos) name.erase(q);
        }
        const bool net = media_path_.find("://") != std::string::npos && media_path_.rfind("http://127.0.0.1", 0) != 0;
        record_history(net ? "stream" : "video", name, media_path_);
    }
'''
s = rep(s, '    // ================= v8.62: real PKG install progress =================', hist + '    // ================= v8.62: real PKG install progress =================')
# 2) streaming row
a = s.index('        // riga unica centrata e scorrevole con tutti e 6 i servizi')
b = s.index('        draw_hint_line(list, fonts.regular,\n                 T("Left/Right: browse \\xC2\\xB7 X: open \\xC2\\xB7 Triangle: sign in with QR"')
new_row = r'''        // v8.64: centred row of 3D service icons, no card backgrounds; the selected one is bigger
        const int n = static_cast<int>(services_.size());
        constexpr float slot = 260.0f, ch = 380.0f;
        const float x0 = 960.0f - n * slot * 0.5f, top = 440.0f;
        const float t = static_cast<float>(clock_);
        const bool rm = context_.settings.reduced_motion;
        for (int i = 0; i < n; ++i)
        {
            const Service &s = services_[static_cast<std::size_t>(i)];
            const bool sel = i == services_sel_;
            const float cx = x0 + slot * (static_cast<float>(i) + 0.5f);
            const float isz = sel ? 220.0f : 130.0f;
            const float bob = rm ? 0.0f : std::sin(t * 1.6f + i * 0.9f) * (sel ? 6.0f : 3.0f);
            const Rect ic{cx - isz * 0.5f, top + (220.0f - isz) * 0.5f + bob, isz, isz};
            if (sel) list.glow(ic, 34, 44, s.accent.with_alpha(0.45f));
            list.shadow({ic.x + 6, ic.y + 22, ic.w, ic.h}, 30, sel ? 42.0f : 24.0f, Color::rgb(0x000000, sel ? 0.6f : 0.4f));
            auto &cc = psplay::CoverCache::get();
            const std::string ip = std::string("/app0/assets/icons/svc_") + s.kind + ".jpg";
            std::uint32_t tex = cc.texture_if_ready(ip);
            if (!tex) cc.texture(ip);
            if (tex)
                list.image(tex, ic, gfx::kFullUv, sel ? kWhite : kWhite.with_alpha(0.75f), sel ? 34.0f : 24.0f);
            else
            {
                list.gradient_rect(ic, 28, gfx::mix(s.accent, kWhite, 0.15f), gfx::mix(s.accent, on_accent(), 0.35f));
                char initial[2] = {s.name[0], 0};
                ui::text(list, fonts.display, initial, ic.cx(), ic.cy() + isz * 0.28f, isz * 0.62f, kWhite.with_alpha(0.95f), gfx::Align::center);
            }
            list.gradient_rect({ic.x, ic.y, ic.w, ic.h * 0.45f}, sel ? 34.0f : 24.0f, kWhite.with_alpha(0.16f), kWhite.with_alpha(0.0f));
            if (!rm && sel)
            {
                list.push_clip(ic);
                const float ph = std::fmod(t * 0.45f + i * 0.23f, 1.7f);
                list.rotated_rect({ic.x - 90 + ph * (ic.w + 180), ic.y - 50, 28, ic.h + 100}, 0, 0.35f, kWhite.with_alpha(0.22f));
                list.pop_clip();
            }
            ui::text(list, sel ? fonts.semibold : fonts.regular, s.name, cx, top + 268, sel ? 32.0f : 22.0f,
                     sel ? kWhite : kWhite.with_alpha(0.6f), gfx::Align::center);
            list.circle(cx - 34, top + 296, 6, s.online ? Color::rgb(0x58d68d) : kWhite.with_alpha(0.3f));
            ui::text(list, fonts.regular, s.online ? "online" : "offline", cx - 22, top + 303, 17,
                     s.online ? Color::rgb(0x58d68d) : kWhite.with_alpha(0.45f));
        }
        if (services_sel_ >= 0 && services_sel_ < n) // description and status of the selected service
        {
            const Service &s = services_[static_cast<std::size_t>(services_sel_)];
            ui::paragraph(list, fonts.regular, s.desc, 460, top + 336, 21, 1000, 28, kWhite.with_alpha(0.7f), 2);
            if (!s.status.empty()) ui::text(list, fonts.regular, s.status.c_str(), 960, top + 404, 18, kWhite.with_alpha(0.5f), gfx::Align::center);
        }
'''
s = s[:a] + new_row + s[b:]
s = rep(s, '''                 960, top + ch + 60, 21, kWhite.with_alpha(0.5f), gfx::Align::center);
        draw_svcqr(list); // v8.03''', '''                 960, top + ch + 70, 21, kWhite.with_alpha(0.5f), gfx::Align::center);
        draw_svcqr(list); // v8.03''')
# 3) emulators background
s = rep(s, '''        if (emu_level_ == 0) // v7.41: console 3D in una riga
            draw_emu_row(list);
        constexpr float cw = 560.0f, chh = 220.0f, gap = 28.0f;
        const float top = 300.0f;
        for (int i = 0; emu_level_ != 0 && i < static_cast<int>(emus_.size()); ++i)''', '''        if (emu_level_ == 0) // v7.41: console 3D in una riga
            draw_emu_row(list);
        else // v8.64: behind the game list the 3D console row, dimmed (it drew the old grid)
        {
            list.push_opacity(0.22f);
            draw_emu_row(list);
            list.pop_opacity();
        }
        constexpr float cw = 560.0f, chh = 220.0f, gap = 28.0f;
        const float top = 300.0f;
        for (int i = 0; false && i < static_cast<int>(emus_.size()); ++i) // v8.64: old grid no longer drawn''')
# 4) file manager up
s = rep(s, '''                else
                    files_cwd_ = slash == 0 ? "" : files_cwd_.substr(0, slash);''', '''                else // v8.64: skip parents that cannot be listed (load_dir fell back to the sources there)
                {
                    static const char *kSourceRoots[] = {"/data", "/data/ps_play", "/data/ps_play/downloads", "/mnt/usb0", "/mnt/usb1",
                                                         "/mnt/usb2", "/mnt/usb3", "/"};
                    bool at_source = false;
                    for (const char *r : kSourceRoots) if (files_cwd_ == r) at_source = true;
                    std::string up = slash == 0 ? "" : files_cwd_.substr(0, slash);
                    while (!at_source && !up.empty())
                    {
                        if (DIR *d = ::opendir(up.c_str())) { ::closedir(d); break; }
                        const std::size_t s2 = up.rfind('/');
                        up = (s2 == 0 || s2 == std::string::npos) ? "" : up.substr(0, s2);
                    }
                    files_cwd_ = at_source ? "" : up;
                }''')
save('src/concepts/psplay.cpp', s)
# 5) gallery log
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''            const bool vok = video_thumb_ffmpeg(path, out, w, h, kMaxSide);''', '''            const bool vok = video_thumb_ffmpeg(path, out, w, h, kMaxSide);
            static int logged = 0; // v8.64: why are video thumbnails missing on the console?
            if (!vok && logged < 20) { ++logged; PPL_W("gallery", "video thumbnail failed: %s", path.c_str()); }''')
if 'plog.hpp' not in c:
    c = c.replace('#pragma once', '#pragma once\n#include "psplay/plog.hpp" // v8.64', 1)
save('src/psplay/cover_cache.hpp', c)
print('patch_v864_a_fixes: ok')
