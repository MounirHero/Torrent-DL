# v7.83 (b): tasti del pannello notifiche - Quadrato cancella la scelta, Options le inattive
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# set per gli aggiornamenti nascosti + helper di cancellazione (accanto a notif_entries)
s = rep(s, '''    std::vector<NotifEntry> notif_entries() const
    {
        std::vector<NotifEntry> v;''', '''    std::set<std::string> notif_hidden_updates_; // v7.83: aggiornamenti tolti dalla lista
    // cancella una notifica (se cancellabile); ritorna true se fatto
    bool notif_remove(const NotifEntry &e)
    {
        if (!e.removable)
            return false;
        if (e.kind == 2 && e.id >= 0)
            pp_dl_remove(e.id);
        else if (e.kind == 3 && e.tslot >= 0)
            pp_bt_dl_slot_stop(e.tslot);
        else if (e.kind == 4)
            jobs_.clear_finished();
        else if (e.kind == 5)
            notif_hidden_updates_.insert(e.title);
        else
            return false;
        return true;
    }
    std::vector<NotifEntry> notif_entries() const
    {
        std::vector<NotifEntry> v;''')
# filtra gli aggiornamenti nascosti
s = rep(s, '''        for (const std::string &n : update_names_)
        {
            NotifEntry e{T("UPDATES AVAILABLE", "AGGIORNAMENTI DISPONIBILI"), n, T("payload update", "aggiornamento payload"),''', '''        for (const std::string &n : update_names_)
        {
            if (notif_hidden_updates_.count(n)) // v7.83: gia' tolto dalla lista
                continue;
            NotifEntry e{T("UPDATES AVAILABLE", "AGGIORNAMENTI DISPONIBILI"), n, T("payload update", "aggiornamento payload"),''')
# gestione tasti in notif_update: Quadrato e Options, prima del confirm generico
s = rep(s, '''        const NotifEntry &cur = v[static_cast<std::size_t>(notif_focus_)];
        if (cur.kind == 1 && bgm_on_ && (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)))''', '''        const NotifEntry &cur = v[static_cast<std::size_t>(notif_focus_)];
        if (input.is_pressed(Action::west)) // v7.83: Quadrato cancella la notifica scelta
        {
            if (notif_remove(cur))
            {
                feedback.play(audio::Cue::modal_close, 0.8f);
                const int nn = static_cast<int>(notif_entries().size());
                notif_focus_ = std::clamp(notif_focus_, 0, std::max(0, nn - 1));
                if (nn == 0)
                    notif_toggle(feedback);
            }
            else
                feedback.play(audio::Cue::error, 0.6f);
            return;
        }
        if (input.is_pressed(Action::menu)) // v7.83: Options cancella tutte le inattive
        {
            int done = 0;
            for (const NotifEntry &e : v)
                if (e.removable && notif_remove(e))
                    ++done;
            feedback.play(done ? audio::Cue::modal_close : audio::Cue::error, 0.8f);
            const int nn = static_cast<int>(notif_entries().size());
            notif_focus_ = std::clamp(notif_focus_, 0, std::max(0, nn - 1));
            if (nn == 0)
                notif_toggle(feedback);
            return;
        }
        if (cur.kind == 1 && bgm_on_ && (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)))''')
# hint del pannello aggiornati
s = rep(s, '''                       "Su/Giù: scegli  \\xC2\\xB7  Croce: apri  \\xC2\\xB7  Cerchio/Touchpad: chiudi")
                   : T("Circle/Touchpad: close", "Cerchio/Touchpad: chiudi"),''', '''                       "Su/Giù: scegli  \\xC2\\xB7  Croce: apri  \\xC2\\xB7  Quadrato: cancella  \\xC2\\xB7  Options: pulisci  \\xC2\\xB7  Cerchio: chiudi")
                   : T("Square: dismiss  \\xC2\\xB7  Options: clear inactive  \\xC2\\xB7  Circle/Touchpad: close",
                       "Quadrato: cancella  \\xC2\\xB7  Options: pulisci  \\xC2\\xB7  Cerchio/Touchpad: chiudi"),''')
if '#include <set>' not in s:
    s = s.replace('#include <string>\n', '#include <set>\n#include <string>\n', 1)
save('src/concepts/psplay.cpp', s)
print('patch_v783_b_notif_keys: ok')
