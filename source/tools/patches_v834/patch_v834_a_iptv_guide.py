# v8.34 (a): IPTV - Cross plays full screen, the channel's guide replaces the preview
#  - Cross on a channel opens it full screen with sound (zapping and return to the list as before);
#    the small live preview in the right pane and the Options step are gone.
#  - The right pane shows the channel's guide: the programme on now (green, with its progress
#    bar and minutes left) and the next ones with their start time, as many as fit. Without guide
#    data it says so.
#  - Also: the channel logo in the pane loaded synchronously (could stall a frame) -> async cache;
#    "In onda:" was still Italian -> English.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# ---- Cross = full screen ----
s = rep(s, '''                if (video_.open(ch.url))
                {
                    // anteprima live nel pannello di destra (Options: tutto schermo)
                    iptv_preview_ = true;
                    media_name_ = ch.name;
                    playing_ = true;
                    play_time_ = 0.0f;
                    feedback.play(audio::Cue::open, 0.9f);
                    started = true;
                }''', '''                if (video_.open(ch.url))
                {
                    // v8.34: straight to full screen with sound (no preview in the pane)
                    if (context_.mixer)
                    {
                        if (!context_.mixer->swap_stream(1, &video_.ring_))
                            context_.mixer->attach_stream(1, &video_.ring_);
                        context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                    }
                    iptv_preview_ = false;
                    media_name_ = ch.name;
                    playing_ = true;
                    play_time_ = 0.0f;
                    page_accent_ = accent_or(Color::rgb(0x5dade2));
                    page_ = Page::video;
                    from_iptv_ = true;
                    osd_t_ = 0.0f;
                    zap_t_ = 0.0f;
                    apply_palette(false);
                    feedback.play(audio::Cue::open, 0.9f);
                    started = true;
                }''')
# ---- pane: guide instead of preview ----
a = s.find('''            if (iptv_preview_)
            {
                // anteprima di riproduzione live nel pannello''')
b_marker = '''            ui::text(list, fonts.semibold, T("Watch", "Guarda"), play.x + 66, play.cy() + 9, 25,
                     on_accent());
'''
b = s.find(b_marker, a)
assert a > 0 and b > a
new_pane = r'''            // v8.34: the channel's guide (Cross plays full screen, no preview)
            if (!ch.logo.empty())
            {
                auto &lcc = psplay::CoverCache::get();
                std::uint32_t lt = lcc.texture_if_ready(ch.logo);
                if (!lt) lcc.texture(ch.logo);
                if (lt)
                    list.image(lt, {pane.x + pane.w - 136, pane.y + 28, 96, 96}, {0, 0, 1, 1}, kWhite, 14.0f);
            }
            {
                const std::string nm = fonts.display.font ? fonts.display.font->fit(ch.name, 40, pane.w - 210) : ch.name;
                ui::text(list, fonts.display, nm.c_str(), pane.x + 36, pane.y + 78, 40, kWhite);
                ui::text(list, fonts.semibold, ui::upper(ch.group), pane.x + 36, pane.y + 116, 18, page_accent_,
                         gfx::Align::left, 3.0f);
            }
            const long nowt = static_cast<long>(std::time(nullptr));
            const auto &slots = guide_slots(ch, nowt - 3600, nowt + 14 * 3600);
            float gy = pane.y + 170;
            int shown = 0;
            for (const auto &p : slots)
            {
                if (p.stop <= nowt) continue;
                if (gy > pane.y + pane.h - 70) break;
                const bool on = p.start <= nowt;
                std::tm lt{};
                const std::time_t st = static_cast<std::time_t>(p.start);
                localtime_r(&st, &lt);
                char hm[8];
                std::strftime(hm, sizeof(hm), "%H:%M", &lt);
                const Color col = on ? Color::rgb(0x2ecc71) : kWhite.with_alpha(0.78f);
                ui::text(list, on ? fonts.semibold : fonts.regular, hm, pane.x + 36, gy, 21, col);
                const std::string tt = fonts.regular.font ? fonts.regular.font->fit(p.title, 21, pane.w - 170) : p.title;
                ui::text(list, on ? fonts.semibold : fonts.regular, tt.c_str(), pane.x + 120, gy, 21, col);
                if (on)
                {
                    const float bw = pane.w - 156;
                    const float fr = p.stop > p.start ? static_cast<float>(nowt - p.start) / static_cast<float>(p.stop - p.start) : 0.0f;
                    list.rounded_rect({pane.x + 120, gy + 12, bw, 5}, 2.5f, kWhite.with_alpha(0.12f));
                    list.rounded_rect({pane.x + 120, gy + 12, bw * std::clamp(fr, 0.0f, 1.0f), 5}, 2.5f, Color::rgb(0x2ecc71));
                    char lf[48];
                    std::snprintf(lf, sizeof(lf), T("%ld min left", "ancora %ld min"), (p.stop - nowt) / 60);
                    ui::text(list, fonts.regular, lf, pane.x + pane.w - 36, gy, 17, kWhite.with_alpha(0.55f), gfx::Align::right);
                    gy += 26;
                }
                gy += 42;
                ++shown;
            }
            if (!shown)
            {
                const std::string fb = epg_for(ch.name);
                ui::paragraph(list, fonts.regular,
                              fb.empty() ? T("No guide for this channel. Triangle loads the EPG.",
                                             "Nessuna guida per questo canale. Triangolo carica l'EPG.")
                                         : (std::string(T("On now: ", "In onda: ")) + fb).c_str(),
                              pane.x + 36, gy + 10, 21, pane.w - 72, 28, kWhite.with_alpha(0.6f), 3);
            }
            ui::text(list, fonts.regular, T("X: watch full screen", "X: guarda a schermo intero"), pane.x + 36,
                     pane.y + pane.h - 28, 18, kWhite.with_alpha(0.45f));
'''
s = s[:a] + new_pane + s[b + len(b_marker):]
save('src/concepts/psplay.cpp', s)
print('patch_v834_a_iptv_guide: ok')
