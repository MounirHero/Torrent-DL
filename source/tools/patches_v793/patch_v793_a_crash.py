# v7.93 (a): crash nei cover_worker durante lo scorrimento (la causa definitiva)
# I 4 thread di decodifica copertine andavano ancora in crash (SIGILL rip corrotto, SIGSEGV):
#   1) la v7.81 serializzava solo FFmpeg; PNG+zlib e nanojpeg giravano ancora in parallelo
#      con stato condiviso -> corruzione.
#   2) stack dei worker a 1 MB: FFmpeg + riduzione HD (1280px) possono superarlo -> stack smash
#      (rip finisce a un indirizzo invalido, es. 0x4001b9).
# Correzione:
#   - UN SOLO lock globale attorno a tutta image_decode(): mai due decodifiche immagine insieme.
#   - stack dei cover_worker portato a 4 MB.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# 1) lock globale su image_decode
im = load('src/psplay/image.hpp')
im = rep(im, '''inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h)
{
    FILE *f = std::fopen(path.c_str(), "rb");''', '''// v7.93: una sola decodifica immagine alla volta. I decoder (nanojpeg, PNG+zlib, FFmpeg)
// hanno stato condiviso non rientrante; quattro cover_worker in parallelo corrompevano la
// memoria (crash SIGILL/SIGSEGV con rip invalido). La guardia si rilascia a ogni return.
inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h)
{
    static pthread_mutex_t g_decode_mx = PTHREAD_MUTEX_INITIALIZER;
    struct DecLock {
        DecLock() { ::pthread_mutex_lock(&g_decode_mx); }
        ~DecLock() { ::pthread_mutex_unlock(&g_decode_mx); }
    } dec_lock;
    FILE *f = std::fopen(path.c_str(), "rb");''')
if '#include <pthread.h>' not in im:
    im = im.replace('#include "zlib/zlib.h"\n', '#include "zlib/zlib.h"\n#include <pthread.h>\n', 1)
save('src/psplay/image.hpp', im)

# 2) stack piu' grande per i cover_worker: una spawn dedicata con 4 MB
cc = load('src/psplay/cover_cache.hpp')
cc = rep(cc, '''        spawn_worker("cover_worker_a", &CoverCache::thread_main, this);
        spawn_worker("cover_worker_b", &CoverCache::thread_main, this);
        spawn_worker("cover_worker_c", &CoverCache::thread_main, this); // v7.25
        spawn_worker("cover_worker_d", &CoverCache::thread_main, this);''', '''        // v7.93: stack 4 MB (FFmpeg + riduzione HD possono superare 1 MB -> stack smash)
        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");
        spawn_cover_worker("cover_worker_c"); // v7.25
        spawn_cover_worker("cover_worker_d");''')
# aggiungi la funzione spawn_cover_worker vicino a start()
cc = rep(cc, '''    void start()
    {
        if (started_)
            return;''', '''    void spawn_cover_worker(const char *name)
    {
        pthread_attr_t a;
        ::pthread_attr_init(&a);
        ::pthread_attr_setstacksize(&a, 4u << 20); // v7.93: 4 MB
        pthread_t th;
        if (::pthread_create(&th, &a, &CoverCache::thread_main, this) == 0)
            ::pthread_detach(th);
        else
            ::psplay::log::note_worker_failed(name);
        ::pthread_attr_destroy(&a);
    }
    void start()
    {
        if (started_)
            return;''')
save('src/psplay/cover_cache.hpp', cc)
print('patch_v793_a_crash: ok')
