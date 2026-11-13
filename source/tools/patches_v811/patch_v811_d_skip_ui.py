# v8.11 (d): Skip pill in the player + sleep fade that the player can't undo
#  - the player re-applies its volume every 0.5 s: the sleep fade is now a factor of that
#    volume (sleep_k_), so the two no longer fight
#  - while an intro/credits chapter plays, a "Skip intro"/"Skip credits" pill appears and
#    Cross jumps to the end of the chapter
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# sleep fade as a factor of the player volume
s = rep(s, '''                vol_apply_t_ = 0.0f; // altri punti riportano lo slot 1 a 1.0: si riapplica
                context_.mixer->set_stream_gain(1, vol_, 0.05f);''',
        '''                vol_apply_t_ = 0.0f; // altri punti riportano lo slot 1 a 1.0: si riapplica
                context_.mixer->set_stream_gain(1, vol_ * sleep_k_, 0.05f); // v8.11: sleep fade''')
s = rep(s, '''                const float k = static_cast<float>(left / 60.0);
                context_.mixer->set_stream_gain(1, k, 0.2f);''', '''                const float k = static_cast<float>(left / 60.0);
                sleep_k_ = k;
                context_.mixer->set_stream_gain(1, vol_ * k, 0.2f);''')
s = rep(s, '''                sleep_fading_ = false;
                context_.mixer->set_stream_gain(1, 1.0f, 0.5f);''', '''                sleep_fading_ = false;
                sleep_k_ = 1.0f;
                context_.mixer->set_stream_gain(1, vol_, 0.5f);''')
s = rep(s, '''    float sleep_dim_ = 0.0f;     // v8.11: screen dimming while the sleep timer fades''',
        '''    float sleep_dim_ = 0.0f;     // v8.11: screen dimming while the sleep timer fades
    float sleep_k_ = 1.0f;       // v8.11: volume factor during the fade''')
# Cross skips while the pill is shown (before play/pause handling)
s = rep(s, '''                else if (input.is_pressed(Action::back))
                {
                    vexit_open_ = false;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }''', '''                else if (input.is_pressed(Action::back))
                {
                    vexit_open_ = false;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }
            {
                // v8.11: Skip intro / Skip credits
                double end_at = 0;
                if (input.is_pressed(Action::confirm) && skip_kind(end_at) != 0)
                {
                    video_.seek_rel(end_at - video_.position() + 0.2);
                    feedback.play(audio::Cue::select, 0.8f);
                    break;
                }
            }''')
s = rep(s, '''        if (sleep_dim_ > 0.01f) // v8.11: gentle sleep''', '''        if (page_ == Page::video) // v8.11: Skip intro / Skip credits pill
        {
            double end_at = 0;
            const int sk = skip_kind(end_at);
            if (sk != 0)
            {
                const ui::Fonts &fonts = context_.fonts;
                const char *lbl = sk == 1 ? T("Skip intro", "Salta sigla") : T("Skip credits", "Salta titoli");
                const float w = fonts.semibold.measure(lbl, 26) + 110.0f;
                const Rect p{1920 - 80 - w, 880, w, 64};
                frame.overlay.shadow({p.x, p.y + 8, p.w, p.h}, 32, 22, Color::rgb(0x000000, 0.5f));
                frame.overlay.rounded_rect(p, 32, Color::rgb(0xf5f6f8, 0.95f));
                ui::draw_button(frame.overlay, fonts, ui::GlyphStyle::dark(), ui::Button::cross, p.x + 38, p.cy(), 28);
                ui::text(frame.overlay, fonts.semibold, lbl, p.x + 74, p.cy() + 9, 26, Color::rgb(0x0b0d16));
            }
        }
        if (sleep_dim_ > 0.01f) // v8.11: gentle sleep''')
save('src/concepts/psplay.cpp', s)
print('patch_v811_d_skip_ui: ok')
