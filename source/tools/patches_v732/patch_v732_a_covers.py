# v7.32: copertine - caricamento continuo e asincrono di tutto il catalogo
# Prima si caricavano solo le copertine dello schermo e delle righe vicine: scorrendo, ogni
# copertina nuova aspettava la rete.
#  - CoverCache: coda di "riscaldamento" a bassa priorita' (warm): scarica le copertine solo su
#    disco, senza decodificarle (la memoria non si riempie); i thread servono prima lo schermo,
#    poi le precariche, poi il riscaldamento
#  - Shop: aperto un catalogo, tutte le sue copertine in sottofondo (prima quelle vicine alla
#    posizione corrente); Stremio: i poster di ogni pagina di catalogo appena arrivano
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''    void prefetch(const std::string &url)
    {''', '''    // v7.32: riscaldamento su disco (bassa priorita', nessuna decodifica). Se reset, la coda
    // precedente si svuota (nuovo catalogo: le sue copertine passano davanti).
    void warm(const std::vector<std::string> &urls, bool reset)
    {
        lock();
        if (reset)
            warm_.clear();
        for (const std::string &u : urls)
        {
            if (u.empty() || u.rfind("http", 0) != 0 || warm_.size() >= 30000)
                continue;
            if (!warm_seen_.insert(u).second)
                continue;
            warm_.push_back(u);
        }
        if (warm_seen_.size() > 60000)
            warm_seen_.clear();
        ::pthread_cond_broadcast(&cv_);
        unlock();
    }
    std::size_t warm_pending()
    {
        lock();
        const std::size_t n = warm_.size();
        unlock();
        return n;
    }

    void prefetch(const std::string &url)
    {''')
c = rep(c, '''            std::string url, path, trim;
            lock();
            while (queue_.empty() && trim_dir_.empty())
                ::pthread_cond_wait(&cv_, &mx_);
            if (!trim_dir_.empty())
            {
                trim.swap(trim_dir_);
                unlock();
                trim_disk(trim);
                continue;
            }''', '''            std::string url, path, trim;
            lock();
            while (queue_.empty() && trim_dir_.empty() && warm_.empty())
                ::pthread_cond_wait(&cv_, &mx_);
            if (!trim_dir_.empty())
            {
                trim.swap(trim_dir_);
                unlock();
                trim_disk(trim);
                continue;
            }
            if (queue_.empty()) // v7.32: niente da mostrare -> riscaldamento su disco
            {
                url = warm_.front();
                warm_.pop_front();
                const std::string wpath = root_.empty() ? std::string() : root_ + disk_name(url);
                unlock();
                if (!wpath.empty())
                    fetch(url, wpath);
                continue;
            }''')
c = rep(c, '''    std::deque<std::string> queue_;''', '''    std::deque<std::string> queue_;
    std::deque<std::string> warm_;          // v7.32
    std::unordered_set<std::string> warm_seen_;''')
if '#include <unordered_set>' not in c:
    c = c.replace('#include <deque>', '#include <deque>\n#include <unordered_set>', 1)
save('src/psplay/cover_cache.hpp', c)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''                for (std::size_t i = 0; i < shop_items_.size() && i < 24; ++i)
                    psplay::CoverCache::get().prefetch(shop_items_[i].poster);''', '''                for (std::size_t i = 0; i < shop_items_.size() && i < 24; ++i)
                    psplay::CoverCache::get().prefetch(shop_items_[i].poster);
                {   // v7.32: tutte le copertine del catalogo in sottofondo, su disco
                    std::vector<std::string> all;
                    all.reserve(shop_items_.size());
                    for (const auto &it : shop_items_)
                        all.push_back(it.poster);
                    psplay::CoverCache::get().warm(all, true);
                    PPL_I("covers", "riscaldamento: %zu copertine del catalogo in sottofondo", all.size());
                }''')
s = rep(s, '''        const int f = stream_grid_.focus(), n = static_cast<int>(stream_items_.size());
        for (int i = std::max(0, (f / 6 - 1) * 6); i < std::min(n, (f / 6 + 3) * 6); ++i)
            psplay::CoverCache::get().prefetch(stream_items_[static_cast<std::size_t>(i)].poster);''', '''        const int f = stream_grid_.focus(), n = static_cast<int>(stream_items_.size());
        for (int i = std::max(0, (f / 6 - 1) * 6); i < std::min(n, (f / 6 + 3) * 6); ++i)
            psplay::CoverCache::get().prefetch(stream_items_[static_cast<std::size_t>(i)].poster);
        if (n != stream_warmed_) // v7.32: i poster nuovi del catalogo in sottofondo
        {
            std::vector<std::string> all;
            for (int i = std::max(0, stream_warmed_ > n ? 0 : stream_warmed_); i < n; ++i)
                all.push_back(stream_items_[static_cast<std::size_t>(i)].poster);
            psplay::CoverCache::get().warm(all, stream_warmed_ > n || stream_warmed_ == 0);
            stream_warmed_ = n;
        }''')
s = rep(s, '''    bool notif_open_ = false;''', '''    bool notif_open_ = false;
    int stream_warmed_ = 0; // v7.32''')
save('src/concepts/psplay.cpp', s)
print('patch_v732_a_covers: ok')
