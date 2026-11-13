# v8.13 (d): settings groups scroll
# The settings page drew a group's rows one under the other with room for 11. The System group
# already had 13 rows since v8.12 (the last two were off screen) and v8.13 adds 4 more. Now the
# list scrolls to keep the selected row visible, with a scrollbar on the right when needed.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const float row_h = count > 9 ? 58.0f : count > 8 ? 70.0f : 82.0f; // v7.78: 10 righe in Sistema
        float y = 356.0f;
        for (int gi = 0; gi < count; ++gi)
        {''', '''        const float row_h = count > 9 ? 58.0f : count > 8 ? 70.0f : 82.0f; // v7.78: 10 righe in Sistema
        float y = 356.0f;
        // v8.13: scroll when the group has more rows than fit (System has 17)
        const int vis = std::max(1, static_cast<int>((1040.0f - 356.0f) / row_h));
        const int sp = std::max(0, set_group_pos(sec, settings_sel_));
        const int first = count > vis ? std::clamp(sp - vis + 1, 0, count - vis) : 0;
        if (count > vis)
        {
            const float track_h = vis * row_h - 10.0f;
            const float thumb_h = std::max(40.0f, track_h * vis / count);
            const float thumb_y = 348.0f + (track_h - thumb_h) * first / std::max(1, count - vis);
            list.rounded_rect({1872, 348, 6, track_h}, 3, kWhite.with_alpha(0.08f));
            list.rounded_rect({1872, thumb_y, 6, thumb_h}, 3, kWhite.with_alpha(0.45f));
        }
        for (int gi = first; gi < count && gi < first + vis; ++gi)
        {''')
save('src/concepts/psplay.cpp', s)
print('patch_v813_d_settings_scroll: ok')
