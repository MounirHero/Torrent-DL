# v7.29: Stremio - info del film: filtro "solo fonti riproducibili"
# Gli addon restituiscono anche fonti solo torrent (infoHash) o link esterni: ora, per
# impostazione predefinita, l'elenco mostra solo le fonti con un link diretto riproducibile.
# Quadrato mostra/nasconde le altre (preferenza salvata in /data/ps_play/sx_filter.txt).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        else
            for (std::size_t i = 0; i < dt_streams_.size(); ++i)
            {
                const SxStream &st = dt_streams_[i];
                ui::ListItem it;''', '''        else
            for (std::size_t i = 0; i < dt_streams_.size(); ++i)
            {
                const SxStream &st = dt_streams_[i];
                if (dt_playable_only_ && st.url.empty())
                    continue; // v7.29: solo fonti riproducibili
                ui::ListItem it;''')
s = rep(s, '''            if (dt_mode_ == 1 && (input.nav == Direction::left || input.nav == Direction::right) &&
                dt_seasons_.size() > 1)''', '''            if (dt_mode_ != 1 && input.is_pressed(Action::west)) // v7.29: filtro fonti
            {
                dt_playable_only_ = !dt_playable_only_;
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/sx_filter.txt"), "wb"))
                {
                    std::fprintf(f, "%d\\n", dt_playable_only_ ? 1 : 0);
                    std::fclose(f);
                }
                std::size_t direct = 0;
                for (const SxStream &st : dt_streams_)
                    direct += st.url.empty() ? 0 : 1;
                dt_note_ = dt_playable_only_
                               ? std::string(T("Playable sources only: ", "Solo fonti riproducibili: ")) +
                                     std::to_string(direct) + T(" (Square: show all)", " (Quadrato: mostra tutte)")
                               : std::string(T("All sources: ", "Tutte le fonti: ")) + std::to_string(dt_streams_.size()) +
                                     T(" (Square: playable only)", " (Quadrato: solo riproducibili)");
                dt_build_list();
                feedback.play(audio::Cue::toggle, 0.8f);
                return;
            }
            if (dt_mode_ == 1 && (input.nav == Direction::left || input.nav == Direction::right) &&
                dt_seasons_.size() > 1)''')
s = rep(s, '''                           : std::to_string(dt_streams_.size()) + " fonti, " + std::to_string(direct) +
                                 " riproducibili";''', '''                           : std::to_string(dt_streams_.size()) + T(" sources, ", " fonti, ") + std::to_string(direct) +
                                 T(" playable", " riproducibili") +
                                 (dt_playable_only_ ? T("  \\xC2\\xB7  Square: show all", "  \\xC2\\xB7  Quadrato: mostra tutte")
                                                    : T("  \\xC2\\xB7  Square: playable only", "  \\xC2\\xB7  Quadrato: solo riproducibili"));''')
s = rep(s, '''                           : dt_streams_.empty() ? "Nessuna fonte trovata dagli addon installati"''',
        '''                           : dt_streams_.empty() ? T("No sources found by the installed addons", "Nessuna fonte trovata dagli addon installati")''')
s = rep(s, '''    std::vector<SxStream> dt_streams_;''', '''    std::vector<SxStream> dt_streams_;
    bool dt_playable_only_ = [] { // v7.29: filtro fonti (predefinito: solo riproducibili)
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/sx_filter.txt"), "rb"))
        {
            int v = 1;
            const int ok = std::fscanf(f, "%d", &v);
            std::fclose(f);
            return ok != 1 || v != 0;
        }
        return true;
    }();''')
save('src/concepts/psplay.cpp', s)
print('patch_v729_d_streamfilter: ok')
