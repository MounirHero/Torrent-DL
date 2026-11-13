# v7.84 (b): download falliti - cancellazione chiara dalla pagina Download
#  - Triangolo rimuove SEMPRE un download fallito, anche se l'errore era "serve il telefono"
#    (prima Croce lo intercettava col risolutore e il Triangolo sembrava non funzionare)
#  - l'hint di Options dice chiaramente "Togli completati e falliti"
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# hint piu' chiaro
s = rep(s, '''            h.push_back({B::cross, "Pausa / riprendi", B::none});
            h.push_back({B::triangle, "Annulla / togli", B::none});
        }
        h.push_back({B::square, "Scarica da link", B::none});
        if (tag < 1000)
            h.push_back({B::options, "Togli completati", B::none});''', '''            h.push_back({B::cross, "Pausa / riprendi", B::none});
            h.push_back({B::triangle, "Annulla / togli", B::none});
        }
        h.push_back({B::square, "Scarica da link", B::none});
        if (tag < 1000)
            h.push_back({B::options, "Togli completati e falliti", B::none});''')
# Triangolo: un fallito si toglie sempre (anche dl_blocked), prima di qualsiasi altra cosa
s = rep(s, '''        if (input.is_pressed(Action::north))
        {
            if (d->state == PP_DL_DONE || d->state == PP_DL_ERROR || d->state == PP_DL_CANCELED)
                pp_dl_remove(d->id); // dall'elenco; il file completato resta
            else
            {
                pp_dl_cancel(d->id); // ferma ed elimina il file parziale
                dl_note_ = std::string("Annullato: ") + d->label;
            }
            dl_dirty_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }''', '''        if (input.is_pressed(Action::north))
        {
            if (d->state == PP_DL_DONE || d->state == PP_DL_ERROR || d->state == PP_DL_CANCELED)
            {
                pp_dl_remove(d->id); // v7.84: anche i falliti (incl. "serve il telefono")
                dl_note_ = T("Removed from the list: ", "Tolto dall'elenco: ") + std::string(d->label);
            }
            else
            {
                pp_dl_cancel(d->id); // ferma ed elimina il file parziale
                dl_note_ = std::string("Annullato: ") + d->label;
            }
            dl_dirty_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v784_b_dl_remove: ok')
