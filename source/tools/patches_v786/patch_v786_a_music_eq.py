# v7.86 (a): pagina Musica - miniplayer in basso + equalizzatore
#  - una barra miniplayer fissa in basso quando c'e' musica: stato (play/pausa), titolo,
#    tempo, barra di avanzamento e il preset equalizzatore attivo
#  - R2 cambia il preset equalizzatore (FLAT/VOICE/CINEMA/NIGHT), applicato subito e salvato;
#    L2 resta per marcare la playlist (prima L2/R2 erano insieme)
#  - la lista si accorcia un po' per fare spazio alla barra
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# lista piu' corta per la barra in basso
s = rep(s, '''            music_list_.set_bounds({kMargin, 300, 1824 - kMargin, 700});''',
        '''            music_list_.set_bounds({kMargin, 300, 1824 - kMargin, 620}); // v7.86: spazio per il miniplayer''')
# R2 cambia equalizzatore (prima L2/R2 marcavano la playlist insieme)
s = rep(s, '''        // playlist (v7.1): L2 marca, R2 salva .m3u8
        if (input.is_pressed(Action::jump_prev) && f >= 0 && f < static_cast<int>(music_.size()))
        {
            const std::string &p = music_[static_cast<std::size_t>(f)].second;
            if (!pl_marks_.erase(p))
                pl_marks_.insert(p);
            mu_dirty_ = true;
            feedback.play(audio::Cue::focus, 1.0f, 0.0f, 1.2f);
        }
        if (input.is_pressed(Action::jump_next))
            kbd_open(10, feedback);''', '''        // playlist (v7.1): L2 marca il brano
        if (input.is_pressed(Action::jump_prev) && f >= 0 && f < static_cast<int>(music_.size()))
        {
            const std::string &p = music_[static_cast<std::size_t>(f)].second;
            if (!pl_marks_.erase(p))
                pl_marks_.insert(p);
            mu_dirty_ = true;
            feedback.play(audio::Cue::focus, 1.0f, 0.0f, 1.2f);
        }
        if (input.is_pressed(Action::jump_next)) // v7.86: R2 cambia l'equalizzatore
        {
            eq_preset_ = (eq_preset_ + 1) % 4;
            if (context_.mixer)
                context_.mixer->set_eq(eq_preset_);
            if (FILE *ef = std::fopen(psplay::dp("/data/ps_play/eq.txt"), "wb"))
            {
                std::fprintf(ef, "%d\\n", eq_preset_);
                std::fclose(ef);
            }
            static const char *const kEqN[] = {"FLAT", "VOICE", "CINEMA", "NIGHT"};
            mu_note_ = std::string(T("Equaliser: ", "Equalizzatore: ")) + kEqN[eq_preset_];
            feedback.play(audio::Cue::toggle, 0.8f);
        }''')
# hint: L2 playlist, R2 equalizzatore
s = rep(s, '''        h.push_back({B::square, kModes[mu_mode_], B::none});
        h.push_back({B::l2, "Playlist", B::r2});
        h.push_back({B::circle, "Indietro", B::none});''', '''        h.push_back({B::square, kModes[mu_mode_], B::none});
        h.push_back({B::l2, "Playlist", B::none});
        h.push_back({B::r2, "Equalizzatore", B::none});
        h.push_back({B::circle, "Indietro", B::none});''')
# miniplayer in basso nel disegno
s = rep(s, '''        else
            ui::text(list, fonts.regular,
                     (std::to_string(music_.size()) + " brani  \\xC2\\xB7  tutti i formati in sottofondo: "
                                                     "la musica continua anche cambiando pagina")
                         .c_str(),
                     48, y, 18, kWhite.with_alpha(0.5f));
    }''', '''        else
            ui::text(list, fonts.regular,
                     (std::to_string(music_.size()) + " brani  \\xC2\\xB7  tutti i formati in sottofondo: "
                                                     "la musica continua anche cambiando pagina")
                         .c_str(),
                     48, y, 18, kWhite.with_alpha(0.5f));
        // v7.86: miniplayer fisso in basso con l'equalizzatore
        {
            static const char *const kEqN[] = {"FLAT", "VOICE", "CINEMA", "NIGHT"};
            const Rect bar{kMargin, 952, 1824 - 2 * kMargin + kMargin, 104};
            list.rounded_rect(bar, 20, Color::rgb(0x0b0e17, 0.92f));
            list.bordered_rect(bar, 20, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.08f));
            // stato play/pausa
            const float px = bar.x + 40, pcy = bar.cy();
            const bool playing = bgm_on_ && !video_.paused();
            if (playing)
            {
                list.rounded_rect({px - 6, pcy - 14, 7, 28}, 2, page_accent_);
                list.rounded_rect({px + 7, pcy - 14, 7, 28}, 2, page_accent_);
            }
            else
            {
                const float tri[6] = {px - 7, pcy - 14, px - 7, pcy + 14, px + 14, pcy};
                list.polygon(tri, 3, bgm_on_ ? page_accent_ : kWhite.with_alpha(0.3f));
            }
            // titolo + tempo + barra
            if (bgm_on_)
            {
                ui::text(list, fonts.semibold, bgm_name_.c_str(), bar.x + 90, bar.y + 40, 22, kWhite);
                const double pos = video_.position(), dur = video_.duration();
                const std::string tt = mmss(pos) + (dur > 0 ? " / " + mmss(dur) : "");
                ui::text(list, fonts.regular, tt.c_str(), bar.x + 90, bar.y + 74, 18, kWhite.with_alpha(0.6f));
                const Rect pb{bar.x + 260, bar.y + 66, bar.w - 620, 6};
                list.rounded_rect(pb, 3, kWhite.with_alpha(0.12f));
                if (dur > 0)
                    list.rounded_rect({pb.x, pb.y, pb.w * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)), pb.h}, 3, page_accent_);
            }
            else
                ui::text(list, fonts.regular, T("No track playing", "Nessun brano in riproduzione"),
                         bar.x + 90, bar.cy() + 7, 20, kWhite.with_alpha(0.4f));
            // equalizzatore a destra
            const Rect eqp{bar.x + bar.w - 230, bar.y + 28, 200, 48};
            list.rounded_rect(eqp, 24, page_accent_.with_alpha(0.14f));
            list.bordered_rect(eqp, 24, Color::rgb(0x000000, 0.0f), 1.2f, page_accent_.with_alpha(0.5f));
            char eqs[48];
            std::snprintf(eqs, sizeof(eqs), "EQ  \\xC2\\xB7  %s", kEqN[std::clamp(eq_preset_, 0, 3)]);
            ui::text(list, fonts.semibold, eqs, eqp.cx(), eqp.cy() + 7, 20, page_accent_, gfx::Align::center);
        }
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v786_a_music_eq: ok')
