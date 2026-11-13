# v8.82 (c): review of (a) before shipping.
#  - Holding Circle went home from every page but the home - also in an emulated game, where Circle is a game button (often
#    held, e.g. to run) and the core was left running. Holding Circle no longer leaves the emulator.
#  - The page tracking ran only off the home (nav_tick sits in the non-home branch): going back home was not seen, so the next
#    page opened from the home pushed the old page and Circle returned there instead of home (Music > home > Downloads,
#    Circle -> Music). The tracking now runs every frame (nav_track), and so do the notification-center checks (a download
#    finishing while on the home was noticed only after leaving it).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_held(Action::back) && page_ != Page::home && !kbd_open_) // hold Circle: straight home''',
        '''        if (input.is_held(Action::back) && page_ != Page::home && page_ != Page::emuplay && !kbd_open_) // hold Circle: straight home (not in a game: Circle is a game button there)''')
s = rep(s, '''    void nav_tick(const InputFrame &input, app::Feedback &feedback)
    {''', '''    void nav_track() // every frame, the home included: the history must see every page change
    {
        if (page_ == nav_seen_) return;
        if (page_ == Page::home) nav_stack_.clear();
        else if (!nav_popping_ && nav_keepable(nav_seen_) && (nav_stack_.empty() || nav_stack_.back() != nav_seen_))
        {
            nav_stack_.push_back(nav_seen_);
            if (nav_stack_.size() > 12) nav_stack_.erase(nav_stack_.begin());
        }
        nav_seen_ = page_;
        nav_popping_ = false;
    }
    void nav_tick(const InputFrame &input, app::Feedback &feedback)
    {''')
s = rep(s, '''        if (vncform_open_ && !kbd_open_) { vncform_update(input, feedback); return; } // v8.57''', '''        if (vncform_open_ && !kbd_open_) { vncform_update(input, feedback); return; } // v8.57
        nav_track();         // v8.82 (c): page history, the home included
        notif_events_tick(); // v8.82 (c): notification-center checks on every page''')
save('src/concepts/psplay.cpp', s)
print('patch_v882_c_review: ok')
