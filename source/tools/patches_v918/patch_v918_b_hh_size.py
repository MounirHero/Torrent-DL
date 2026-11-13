# v9.18 (b): Homebrew Shop detail pane - the SIZE line (y 652) was drawn over the description (fixed y 658).
#  The description now starts below the last info line, with as many lines as the pane has room for (max 7).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''            if (!e.description.empty())
                ui::paragraph(list, fonts.regular, e.description.c_str(), pane.x + 30, shot.y + shot.h + 40, 19, pane.w - 60, 26,
                              kWhite.with_alpha(0.75f), 7);''', '''            if (!e.description.empty()) // v9.18: below the info lines (SIZE was drawn over it)
            {
                const float dy = std::max(shot.y + shot.h + 40, y + 12);
                const int dl = std::clamp(static_cast<int>((pane.y + pane.h - 48 - dy) / 26.0f), 1, 7);
                ui::paragraph(list, fonts.regular, e.description.c_str(), pane.x + 30, dy, 19, pane.w - 60, 26,
                              kWhite.with_alpha(0.75f), dl);
            }''')
save('src/concepts/psplay.cpp', p)
print('patch_v918_b_hh_size: ok')
