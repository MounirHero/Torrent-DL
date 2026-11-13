# v7.28: pagina Torrent (e Download) - il cursore saltava su e giu' da solo
# La lista si ricostruisce ogni 0,5 s per aggiornare l'avanzamento: set_items() riposizionava
# subito lo scorrimento sul VECCHIO indice di fuoco (nella nuova lista puo' essere un'altra
# riga), poi set_focus(..., false) animava lo scorrimento verso la voce giusta: un salto ogni
# mezzo secondo.
#  - stessa struttura (stessi titoli di sezione e stesse voci): righe aggiornate sul posto,
#    scorrimento e fuoco intatti (il caso normale dell'aggiornamento periodico)
#  - struttura cambiata: fuoco posizionato subito sulla stessa voce, senza animazione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void rebuild_keep(ui::ListView &l, std::vector<ui::ListItem> v)
    {
        // tiene il fuoco sulla stessa voce (tag) anche se l'elenco cambia
        const auto &old = l.items();''', '''    void rebuild_keep(ui::ListView &l, std::vector<ui::ListItem> v)
    {
        // v7.28: stessa struttura -> aggiornamento sul posto (niente salti del cursore)
        {
            const auto &cur = l.items();
            bool same = cur.size() == v.size();
            for (std::size_t i = 0; same && i < v.size(); ++i)
                same = cur[i].header == v[i].header && cur[i].tag == v[i].tag &&
                       (!v[i].header || cur[i].title == v[i].title);
            if (same)
            {
                for (std::size_t i = 0; i < v.size(); ++i)
                    l.item(static_cast<int>(i)) = std::move(v[i]);
                return;
            }
        }
        // tiene il fuoco sulla stessa voce (tag) anche se l'elenco cambia
        const auto &old = l.items();''')
s = rep(s, '''        l.set_items(std::move(v));
        l.set_focus(nf, false);
    }''', '''        l.set_items(std::move(v));
        l.set_focus(nf, true); // v7.28: subito, senza animazione
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v728_d_listjump: ok')
