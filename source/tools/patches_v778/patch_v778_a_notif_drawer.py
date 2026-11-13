# v7.78 (a): pannello notifiche - hint e cancellazione
#  - barra degli hint quando il pannello e' aperto (prima restavano quelli della home)
#  - Quadrato: toglie la notifica evidenziata se e' un download concluso o fallito
#  - Options: toglie tutte quelle inattive (download conclusi o falliti)
#    (sono le funzioni pp_dl_remove / pp_dl_clear_finished del motore, che non toccano i
#    download in corso)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        std::string key; // v7.29: etichetta del download (per trovare il gioco nello shop)
    };''', '''        std::string key; // v7.29: etichetta del download (per trovare il gioco nello shop)
        int dl_id = -1;     // v7.78: id nel motore dei download
        bool inactive = false; // v7.78: download concluso o fallito (si puo' togliere)
    };''')
s = rep(s, '''                e.kind = 2;
                e.key = d.label;
                v.push_back(std::move(e));''', '''                e.kind = 2;
                e.key = d.label;
                e.dl_id = d.id;                                                 // v7.78
                e.inactive = d.state == PP_DL_DONE || d.state == PP_DL_ERROR; // v7.78
                v.push_back(std::move(e));''')
s = rep(s, '''        const NotifEntry &cur = v[static_cast<std::size_t>(notif_focus_)];
        if (cur.kind == 1 && bgm_on_ && (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)))''', '''        const NotifEntry &cur = v[static_cast<std::size_t>(notif_focus_)];
        if (input.is_pressed(Action::west)) // v7.78: Quadrato: toglie questa (se inattiva)
        {
            if (cur.kind == 2 && cur.inactive && cur.dl_id >= 0)
            {
                pp_dl_remove(cur.dl_id);
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            else
                feedback.play(audio::Cue::error, 0.6f, 0.0f, 0.8f);
            return;
        }
        if (input.is_pressed(Action::menu)) // v7.78: Options: toglie tutte quelle inattive
        {
            pp_dl_clear_finished();
            notif_focus_ = 0;
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        if (cur.kind == 1 && bgm_on_ && (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)))''')
s = rep(s, '''        switch (page_)
        {
        case Page::home:
            add(B::cross, "Apri");''', '''        if (notif_open_) // v7.78: hint del pannello notifiche
        {
            add(B::dpad, T("Choose", "Scegli"));
            add(B::cross, T("Open", "Apri"));
            add(B::square, T("Remove", "Togli"));
            add(B::options, T("Clear inactive", "Togli inattive"));
            add(B::circle, T("Close", "Chiudi"));
            return;
        }
        switch (page_)
        {
        case Page::home:
            add(B::cross, "Apri");''')
save('src/concepts/psplay.cpp', s)
print('patch_v778_a_notif_drawer: ok')
