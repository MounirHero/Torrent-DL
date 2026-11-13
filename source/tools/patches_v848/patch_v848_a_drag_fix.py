# v8.48 (a): fix found by auditing v8.47 - "Move" from the tile menu could not be finished
# The drag (v8.44) ends only when a HELD Cross is released. Started from the Options menu, Cross is
# not held, so the drag stayed on; and the home's Circle handler ("Circle = exit") runs before the
# drag code, so pressing Circle to finish opened the exit dialog instead.
#  - While dragging, Circle (and a Cross press) drops the tile and saves the layout.
#  - The home's exit-on-Circle is skipped while a tile is being dragged.
#  - The hint now says "X or O: drop".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (input.is_pressed(Action::back) && !page_ate_back_) // v7.74: Cerchio sulla home = uscita''',
        '''        if (tile_drag_ && input.is_pressed(Action::back)) // v8.48: Circle drops a dragged tile (not exit)
        {
            tile_drag_ = false;
            xhold_on_ = false;
            tile_drag_save();
            page_ate_back_ = true;
            feedback.play(audio::Cue::toggle, 0.9f);
            return;
        }
        if (input.is_pressed(Action::back) && !page_ate_back_) // v7.74: Cerchio sulla home = uscita''')
s = rep(s, '''                status = T("Release X to drop", "Rilascia X per posare");''',
        '''                status = T("X or O: drop", "X o O: posa"); // v8.48''')
save('src/concepts/psplay.cpp', s)
print('patch_v848_a_drag_fix: ok')
