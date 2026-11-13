# v7.25: copertine dello shop piu' veloci
# Dai log v7.24: copertine da archive.org (PNG fino a 520 KB) in 1,7-3,2 s l'una, con solo 2
# thread. Le visibili hanno gia' la precedenza nella coda.
#  - 4 thread per le copertine (prima 2)
#  - sessioni HTTPS contemporanee 6 (prima 4): le copertine non tolgono spazio al resto
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''        spawn_worker("cover_worker_b", &CoverCache::thread_main, this);''',
        '''        spawn_worker("cover_worker_b", &CoverCache::thread_main, this);
        spawn_worker("cover_worker_c", &CoverCache::thread_main, this); // v7.25
        spawn_worker("cover_worker_d", &CoverCache::thread_main, this);''')
save('src/psplay/cover_cache.hpp', c)
t = load('src/psplay/tls.hpp')
t = rep(t, '''? 1 : 4;''', '''? 1 : 6; // v7.25: 6 (prima 4)''')
save('src/psplay/tls.hpp', t)
print('patch_v725_d_covers: ok')
