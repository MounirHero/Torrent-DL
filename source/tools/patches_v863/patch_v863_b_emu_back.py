# v8.63 (b): Emulators - Circle in a console's game list went back to the app home. The page keeps its level in
# emu_level_ (0 consoles, 1 game list) but the general Circle handler ignored it and closed the page. Now Circle in
# the game list returns to the console choice; from the consoles it leaves the page as before.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
old = '''            else if (page_ == Page::gamedetail)
            {
                close_page(feedback);
            }'''
assert s.count(old) == 1, s.count(old)
s = s.replace(old, '''            else if (page_ == Page::emulators && emu_level_ == 1) // v8.63: game list -> console choice
            {
                emu_level_ = 0;
                feedback.play(audio::Cue::back, 0.8f);
            }
''' + old)
save('src/concepts/psplay.cpp', s)
print('patch_v863_b_emu_back: ok')
