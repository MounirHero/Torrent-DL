# v9.00 (c): Circle inside an emulator game went back to the home (user: every emulator but PS2).
#  update_emuplay passes Circle to the core as O, but the generic Circle handler at the end of update_page then ran
#  close_page() for any page that did not set page_ate_back_ - the game page never did. Now that handler skips the game
#  page: Circle belongs to the game; L3+R3 and the touchpad menu's Exit still leave it.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_pressed(Action::back) && !(page_ == Page::files && fm_swallow_back_) &&
            !page_ate_back_)''', '''        if (input.is_pressed(Action::back) && !(page_ == Page::files && fm_swallow_back_) &&
            !page_ate_back_ && page_ != Page::emuplay) // v9.00: in a game Circle is the game's button (exit: L3+R3)''')
save('src/concepts/psplay.cpp', s)
print('patch_v900_c_emu_circle: ok')
