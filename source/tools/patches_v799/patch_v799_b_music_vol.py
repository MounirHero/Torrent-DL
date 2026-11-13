# v7.99 (b): controllo volume nella pagina Musica (Sinistra/Destra)
# Il volume musica esisteva solo nelle impostazioni. Ora Sinistra/Destra nella pagina Musica
# regolano s.music_volume (0..10) e applicano il gain allo slot musica, con nota a schermo.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# dopo l'handle della lista, intercetta left/right per il volume
s = rep(s, '''        const bool activated = !input.is_pressed(Action::back) &&
                               music_list_.handle(input, feedback) == ui::Event::activated;
        const int f = music_list_.focus();''',
        '''        // v7.99: Sinistra/Destra = volume musica
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            int &mv = context_.settings.music_volume;
            mv = std::clamp(mv + (input.nav == Direction::right ? 1 : -1), 0, 10);
            if (context_.mixer)
            {
                const float g = mv / 10.0f;
                context_.mixer->set_stream_gain(0, g, 0.05f);
                context_.mixer->set_stream_gain(1, g, 0.05f);
            }
            char vn[48];
            std::snprintf(vn, sizeof(vn), "%s %d/10", T("Volume", "Volume"), mv);
            mu_note_ = vn;
            feedback.play(audio::Cue::focus, 0.9f);
        }
        const bool activated = !input.is_pressed(Action::back) &&
                               music_list_.handle(input, feedback) == ui::Event::activated;
        const int f = music_list_.focus();''')
# hint: aggiungi il volume
s = rep(s, '''        h.push_back({B::square, kModes[mu_mode_], B::none});
        h.push_back({B::l2, T("Playlist", "Playlist"), B::none});''',
        '''        h.push_back({B::dpad, T("Volume", "Volume"), B::none});
        h.push_back({B::square, kModes[mu_mode_], B::none});
        h.push_back({B::l2, T("Playlist", "Playlist"), B::none});''')
save('src/concepts/psplay.cpp', s)
print('patch_v799_b_music_vol: ok')
