# v9.05 (a): picture-in-picture above everything, emulator games included (user).
#  - Drawn last (after notifications, messages, screensaver, clock, QR; only the brightness and sleep dims stay on top),
#    and during emulator games too (draw_emuplay returned before the PiP was reached).
#  - In a game the PiP only shows: R3 (load state) and the right stick stay the game's; no hint under it.
#  - Audio: the emulator took mixer stream 1 - the video's own - so a PiP video froze (its demuxer waits for the ring to
#    drain). The mixer has a 4th stream for the emulator; a PiP video keeps playing, silent, during the game (stream 1
#    gain 0 - still read), a song playing in the background is paused; both are restored when the game ends (the old
#    emu_stop detached stream 1 and left the music dead).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
m = load('src/audio/mixer.hpp')
m = rep(m, '''    static constexpr std::size_t kStreams = 3;     // music decks (0, 1) + v8.58: screen reader voice (2)''',
           '''    static constexpr std::size_t kStreams = 4;     // music decks (0, 1) + v8.58: screen reader voice (2) + v9.05: emulators (3)''')
save('src/audio/mixer.hpp', m)
s = load('src/concepts/psplay.cpp')
# 1. move the PiP drawing into draw_pip()
a = s.index('        // v7.0: picture in picture — il video continua in angolo mentre navighi\n        if (pip_ && page_ != Page::video && video_tex_ != 0)\n')
b = s.index('        draw_diag_banner(frame.overlay); // v7.8: marker / cambio root', a)
block = s[a:b]
s = s[:a] + s[b:]
body = block.replace('frame.overlay', 'ov').replace('if (pip_ && page_ != Page::video && video_tex_ != 0)', 'if (pip_ && page_ != Page::video && video_tex_ != 0) // v9.05: drawn last, games included')
body = body.replace('''            ui::text(ov, context_.fonts.regular, T("R3: full screen''', '''            if (page_ != Page::emuplay) // v9.05: in a game R3 and the right stick are the game's
            ui::text(ov, context_.fonts.regular, T("R3: full screen''')
fn = '    // v9.05: picture-in-picture, above everything\n    void draw_pip(gfx::DrawList &ov) const\n    {\n' + body.replace('\n        ', '\n        ') + '    }\n'
s = rep(s, '''        if (page_ == Page::player && player_share_) draw_share_qr(frame.overlay); // v8.82: share the photo or video by QR''',
           '''        if (page_ == Page::player && player_share_) draw_share_qr(frame.overlay); // v8.82: share the photo or video by QR
        draw_pip(frame.overlay); // v9.05: above everything (the brightness and sleep dims still cover it)''')
s = rep(s, '''            case Page::emuplay:
                draw_emuplay(list);
                return;''', '''            case Page::emuplay:
                draw_emuplay(list);
                draw_pip(frame.overlay); // v9.05: the PiP stays on top of emulator games
                return;''')
s = rep(s, '    // v7.34: picture-in-picture (R3) e posizione con la levetta destra; true = input consumato\n', fn + '    // v7.34: picture-in-picture (R3) e posizione con la levetta destra; true = input consumato\n')
# 2. no PiP controls in a game
s = rep(s, '''    bool pip_update(const InputFrame &input, app::Feedback &feedback)
    {''', '''    bool pip_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (page_ == Page::emuplay) return false; // v9.05: R3 and the right stick are the game's''')
# 3. audio: the emulator's own stream
s = rep(s, '''            if (context_.mixer)
                context_.mixer->attach_stream(1, &emu_ring_);''', '''            if (context_.mixer) // v9.05: the emulator's own stream (3); a PiP video keeps playing, silent; a song pauses
            {
                context_.mixer->attach_stream(3, &emu_ring_);
                context_.mixer->set_stream_gain(3, vol_, 0.0f);
                emu_paused_bgm_ = false;
                if (pip_ && video_.active())
                    context_.mixer->set_stream_gain(1, 0.0f, 0.3f);
                else if (video_.active() && !video_.paused())
                {
                    video_.set_paused(true);
                    emu_paused_bgm_ = true;
                }
            }''')
s = rep(s, '''        emu_core_deinit();
        if (context_.mixer)
            context_.mixer->swap_stream(1, nullptr);''', '''        emu_core_deinit();
        if (context_.mixer) // v9.05: release the emulator's stream; the PiP video's sound and a paused song come back
        {
            context_.mixer->swap_stream(3, nullptr);
            if (pip_ && video_.active())
                context_.mixer->set_stream_gain(1, vol_, 0.4f);
        }
        if (emu_paused_bgm_ && video_.active())
            video_.set_paused(false);
        emu_paused_bgm_ = false;''')
s = rep(s, '''    void emu_stop()
    {''', '''    bool emu_paused_bgm_ = false; // v9.05: a song paused by a game, resumed when it ends
    void emu_stop()
    {''')
save('src/concepts/psplay.cpp', s)
print('patch_v905_a_pip: ok')
