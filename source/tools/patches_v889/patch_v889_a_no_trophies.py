# v8.89 (a): trophies removed (out of reach: PS4 TROPHY.TRP entries are encrypted per title and the progress is sealed).
#  - Home: the Trophies tile is gone (and "System trophies" from the feature list).
#  - Game page: no trophy card, no trophy loading and no v8.69 trophy probe when a game opens; two wide cards - Save data and
#    Cheats. Their numbers stay 1 and 2 (views, actions and panels unchanged); the card focus moves only between them.
#  - Hero of a game: "Saves, cheats" next to Play. "Start on the last page" no longer restores the trophies page.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {"Trophies", "System trophies", Color::rgb(0xf1c40f), Page::trophies,
             FilesMode::all,
             {{"Scans /user/trophy", S::done}, {"Trophy unlock", S::planned}}},
''', '')
s = rep(s, '''              {"System trophies", S::planned},
''', '')
s = rep(s, '''        gd_card_ = std::clamp(gd_card_, 0, 2);''', '''        gd_card_ = std::clamp(gd_card_, 1, 2); // v8.89: 1 save data, 2 cheats (no trophies)''')
s = rep(s, '''        // trofei
        gd_trophies_ = gt::trophies(detail_tid_, std::string(psplay::dp("/data/ps_play/cache/trophies")) + "/" + detail_tid_,
                                    gd_trophy_note_, gd_trophy_icon_);
        detail_trophies_.clear();
        for (const auto &t : gd_trophies_)
            detail_trophies_.push_back(t.name);''', '''        gd_trophies_.clear(); // v8.89: trophies removed (encrypted per title)
        detail_trophies_.clear();''')
s = rep(s, '''        if (gd_trophies_.empty()) trophy_probe(detail_tid_); // v8.69
''', '')
s = rep(s, '''            if (input.nav == Direction::left && gd_card_ > 0)''', '''            if (input.nav == Direction::left && gd_card_ > 1) // v8.89: card 0 (trophies) removed''')
s = rep(s, '''        constexpr float hw = 560.0f, hgap = 24.0f, htop = 752.0f, hh = 240.0f;
        for (int sec = 0; sec < 3; ++sec)
        {
            const Rect card{kMargin + sec * (hw + hgap), htop, hw, hh};''', '''        constexpr float hw = 852.0f, hgap = 24.0f, htop = 752.0f, hh = 240.0f; // v8.89: two wide cards
        for (int sec = 1; sec < 3; ++sec) // v8.89: no trophies card
        {
            const Rect card{kMargin + (sec - 1) * (hw + hgap), htop, hw, hh};''')
s = rep(s, '''            constexpr float hw2 = 560.0f, hgap2 = 24.0f;
            const Rect sel{kMargin + gd_card_ * (hw2 + hgap2), 752.0f, hw2, 240.0f};''', '''            constexpr float hw2 = 852.0f, hgap2 = 24.0f; // v8.89
            const Rect sel{kMargin + (gd_card_ - 1) * (hw2 + hgap2), 752.0f, hw2, 240.0f};''')
s = rep(s, '''{T("Trophies, saves, cheats", "Trofei, salvataggi, cheat"), kHeroOpen, ""}''', '''{T("Saves, cheats", "Salvataggi, cheat"), kHeroOpen, ""}''')
s = rep(s, '''        case Page::trophies: case Page::about: case Page::winepc: case Page::news:''', '''        case Page::about: case Page::winepc: case Page::news: // v8.89: no trophies''')
save('src/concepts/psplay.cpp', s)
print('patch_v889_a_no_trophies: ok')
