# v9.15 (a): fewer draw operations - more room for streaming playback. The prebuilt GL driver stalls ~300 ms once per
#  10000 draw batches (its "[ps5-batch-summary] profile=1"); fewer batches = rarer stalls (user's choice, v9.14 analysis).
#  1) The home (backdrop, tabs, tiles, hero) was recorded on EVERY page at opacity 0 - DrawList keeps zero-alpha
#     commands and the shader discards them pixel by pixel, so they cost real batches. Now drawn only when visible.
#  2) Full-screen video (video page fully open and a frame on screen): no animated backdrop, no wallpaper, no
#     high-contrast veil behind it. While loading the backdrop stays. (The OSD already hides itself after 3.5 s.)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''            gfx::BackdropMode::vista};
        frame.backdrop.mode = (wall_full_cover() || anim_bg_ >= 8)''', '''            gfx::BackdropMode::vista};
        // v9.15: a full-screen video covers everything - nothing behind it (fewer GL batches, rarer driver stalls)
        const bool video_full = page_ == Page::video && page_fade_.value > 0.99f && video_tex_ != 0;
        frame.backdrop.mode = (video_full || wall_full_cover() || anim_bg_ >= 8)''')
p = rep(p, '''        gfx::DrawList &list = frame.scene;
        draw_wallpaper(list); // v6.4: sfondo personalizzato
        if (ui::g_high_contrast) // v8.82: a calmer background behind solid text''', '''        gfx::DrawList &list = frame.scene;
        if (!video_full) // v9.15
            draw_wallpaper(list); // v6.4: sfondo personalizzato
        if (ui::g_high_contrast && !video_full) // v8.82: a calmer background behind solid text''')
p = rep(p, '''        const float away = page_fade_.value;
        list.push_opacity(1.0f - away);
        list.push_transform(1.0f - 0.04f * away, 960, 540, 0, 0);
        draw_home_backdrop(list); // v7.76: artwork del gioco evidenziato
        draw_tabs(list);
        draw_tiles(list);
        draw_hero(list);
        list.pop_transform();
        list.pop_opacity();''', '''        const float away = page_fade_.value;
        if (away < 0.999f) // v9.15: the home only when it can be seen (at opacity 0 it still cost GL batches)
        {
            list.push_opacity(1.0f - away);
            list.push_transform(1.0f - 0.04f * away, 960, 540, 0, 0);
            draw_home_backdrop(list); // v7.76: artwork del gioco evidenziato
            draw_tabs(list);
            draw_tiles(list);
            draw_hero(list);
            list.pop_transform();
            list.pop_opacity();
        }''')
save('src/concepts/psplay.cpp', p)
print('patch_v915_a_fewer_draws: ok')
