# v7.83 (a): pannello notifiche - cancellazione singola e di gruppo + hint
#  - NotifEntry porta id del download e un flag "cancellabile"
#  - Quadrato: cancella la notifica scelta (download finito/errore/in coda/pausa, torrent,
#    copia finita, aggiornamento letto); le attive in corso non si cancellano a meta'
#  - Options: cancella tutte le notifiche inattive in un colpo
#  - hint in basso aggiornati
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# NotifEntry: id + removable
s = rep(s, '''        int kind = 0;    // v7.29: 1 riproduzione, 2 download, 3 torrent, 4 copia, 5 aggiornamento
        std::string key; // v7.29: etichetta del download (per trovare il gioco nello shop)
    };''', '''        int kind = 0;    // v7.29: 1 riproduzione, 2 download, 3 torrent, 4 copia, 5 aggiornamento
        std::string key; // v7.29: etichetta del download (per trovare il gioco nello shop)
        int id = -1;        // v7.83: id del download (per rimuoverlo)
        int tslot = -1;     // v7.83: slot del torrent
        bool removable = false; // v7.83: Quadrato puo' cancellare questa notifica
    };''')
# download: segna id e removable (finito/errore/coda/pausa)
s = rep(s, '''                NotifEntry e{"DOWNLOAD", d.label[0] ? d.label : d.url, sub,
                             d.state == PP_DL_DONE ? 1.0f : frac, col, Page::downloads};
                e.kind = 2;
                e.key = d.label;
                v.push_back(std::move(e));''', '''                NotifEntry e{"DOWNLOAD", d.label[0] ? d.label : d.url, sub,
                             d.state == PP_DL_DONE ? 1.0f : frac, col, Page::downloads};
                e.kind = 2;
                e.key = d.label;
                e.id = d.id; // v7.83
                e.removable = (d.state == PP_DL_DONE || d.state == PP_DL_ERROR ||
                               d.state == PP_DL_QUEUED || d.state == PP_DL_PAUSED);
                v.push_back(std::move(e));''')
# torrent: slot + removable se finito/errore/pausa
s = rep(s, '''            NotifEntry e{"TORRENT", st.name[0] ? st.name : "torrent", sub, st.progress / 100.0f,
                         st.status == 5 ? Color::rgb(0xe74c3c) : page_accent_, Page::torrent};
            e.kind = 3;
            v.push_back(std::move(e));''', '''            NotifEntry e{"TORRENT", st.name[0] ? st.name : "torrent", sub, st.progress / 100.0f,
                         st.status == 5 ? Color::rgb(0xe74c3c) : page_accent_, Page::torrent};
            e.kind = 3;
            e.tslot = sl; // v7.83
            e.removable = (st.status == 5 || st.progress >= 100 || st.paused);
            v.push_back(std::move(e));''')
# copia/estrazione: removable se finita o errore
s = rep(s, '''        for (const auto &j : jobs_.snapshot())
            v.push_back({T("COPY / EXTRACT", "COPIA / ESTRAZIONE"), j.label,
                         j.state == 2 ? T("completed", "completato") : j.state == -1 ? T("error", "errore") : T("in progress", "in corso"),
                         -1.0f,
                         j.state == 2 ? Color::rgb(0x58d68d) : j.state == -1 ? Color::rgb(0xe74c3c) : Color::rgb(0xf5b041),
                         Page::files});''', '''        for (const auto &j : jobs_.snapshot())
        {
            NotifEntry e{T("COPY / EXTRACT", "COPIA / ESTRAZIONE"), j.label,
                         j.state == 2 ? T("completed", "completato") : j.state == -1 ? T("error", "errore") : T("in progress", "in corso"),
                         -1.0f,
                         j.state == 2 ? Color::rgb(0x58d68d) : j.state == -1 ? Color::rgb(0xe74c3c) : Color::rgb(0xf5b041),
                         Page::files};
            e.kind = 4;
            e.removable = (j.state == 2 || j.state == -1); // v7.83
            v.push_back(std::move(e));
        }''')
# aggiornamenti: removable (informativi)
s = rep(s, '''        for (const std::string &n : update_names_)
            v.push_back({T("UPDATES AVAILABLE", "AGGIORNAMENTI DISPONIBILI"), n, T("payload update", "aggiornamento payload"),
                         -1.0f, Color::rgb(0xf5b041), Page::payloads});''', '''        for (const std::string &n : update_names_)
        {
            NotifEntry e{T("UPDATES AVAILABLE", "AGGIORNAMENTI DISPONIBILI"), n, T("payload update", "aggiornamento payload"),
                         -1.0f, Color::rgb(0xf5b041), Page::payloads};
            e.kind = 5;
            e.removable = true; // v7.83: si nasconde dalla lista
            v.push_back(std::move(e));
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v783_a_notif_dismiss: ok')
