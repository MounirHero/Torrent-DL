# v8.68 (b): Shop > Settings showed information as catalog posters (disk space, folders, version) instead of useful
# options. It now opens the real, editable download settings - Settings > Network > Downloads (simultaneous downloads,
# background downloads, install after download, download hours, speed limit, rest when done) - and Circle goes back to
# the Shop tab you came from. (Debrid accounts for the link resolver are in General > Accounts & keys.)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            const int which = pos - (n - 3);
            shop_pos_ = pos;''', '''            const int which = pos - (n - 3);
            if (which == 2) // v8.68: the real download settings, Circle comes back here
            {
                settings_from_shop_ = true;
                shop_back_pos_ = shop_pos_ >= n - 3 ? 0 : shop_pos_;
                page_ = Page::settings;
                settings_section_ = 1; // Network
                set_sub_ = 4;          // Downloads (row 104)
                settings_sel_ = kSettingSubs[4][0];
                return;
            }
            shop_pos_ = pos;''')
s = rep(s, '''        // v8.65: subpages - Cross on a ">" row opens it, Circle goes back to the section
        if (set_sub_ >= 0 && input.is_pressed(Action::back))''', '''        if (settings_from_shop_ && input.is_pressed(Action::back)) // v8.68: opened from Shop > Settings
        {
            settings_from_shop_ = false;
            set_sub_ = -1;
            page_ = Page::shop;
            page_ate_back_ = true;
            shop_select(shop_back_pos_);
            feedback.play(audio::Cue::back, 0.8f);
            return;
        }
        // v8.65: subpages - Cross on a ">" row opens it, Circle goes back to the section
        if (set_sub_ >= 0 && input.is_pressed(Action::back))''')
s = rep(s, '''    int pc_tab_ = 0;''', '''    int pc_tab_ = 0;
    bool settings_from_shop_ = false; // v8.68
    int shop_back_pos_ = 0;''')
save('src/concepts/psplay.cpp', s)
print('patch_v868_b_shop_settings: ok')
