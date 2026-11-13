# v7.84 (c): torrent - il download non fa piu' laggare l'app
# Causa: notif_entries() veniva chiamata fino a 8 volte per frame, e ognuna interrogava i 3
# slot torrent (modulo runtime) + la lista download. Ora notif_entries() tiene una cache
# aggiornata al massimo 4 volte al secondo: il modulo torrent viene interrogato molto meno,
# e il resto dell'interfaccia riusa lo stesso risultato nel frame.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# PRIMA invalida-cache dentro notif_remove (tag unico prima di rinominare notif_entries)
s = rep(s, '''        else if (e.kind == 5)
            notif_hidden_updates_.insert(e.title);
        else
            return false;
        return true;
    }''', '''        else if (e.kind == 5)
            notif_hidden_updates_.insert(e.title);
        else
            return false;
        notif_cache_t_ = -1.0; // v7.84: forza la ricostruzione al prossimo notif_entries()
        return true;
    }''')
# POI rinomina il corpo in notif_entries_build() e fai di notif_entries() una cache
s = rep(s, '''    std::vector<NotifEntry> notif_entries() const
    {
        std::vector<NotifEntry> v;
        if (!media_name_.empty())''', '''    // v7.84: cache delle notifiche: il contenuto cambia lentamente ma veniva ricostruito
    // fino a 8 volte per frame (ognuna interrogava i 3 slot torrent). Aggiorniamo al piu'
    // 4 volte al secondo e riusiamo la copia nel resto del frame.
    mutable std::vector<NotifEntry> notif_cache_;
    mutable double notif_cache_t_ = -1.0;
    const std::vector<NotifEntry> &notif_entries() const
    {
        if (notif_cache_t_ < 0.0 || clock_ - notif_cache_t_ >= 0.25)
        {
            notif_cache_ = notif_entries_build();
            notif_cache_t_ = clock_;
        }
        return notif_cache_;
    }
    std::vector<NotifEntry> notif_entries_build() const
    {
        std::vector<NotifEntry> v;
        if (!media_name_.empty())''')
save('src/concepts/psplay.cpp', s)
print('patch_v784_c_torrent_lag: ok')
