# v8.05 (d): WebUI, download e torrent non rubano piu' la CPU all'interfaccia
#  - nuovo src/ppcore/pp_prio.h: abbassa la priorita' del thread corrente (scePthreadSetprio,
#    libkernel: 256 = massima, 767 = minima)
#  - priorita' bassa (760): thread della WebUI (server e connessioni), motore download,
#    torrent (thread di libtransmission e poller); copertine leggermente sotto la UI (720)
#  - WebUI: al massimo 6 connessioni contemporanee (prima 16 thread da 2 MB)
#  - torrent: cache disco 32 MB (prima 8: scritture piu' frequenti e piccole)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
io.open(os.path.join(ROOT, 'src/ppcore/pp_prio.h'), 'w', encoding='utf-8').write('''/* pp_prio.h - v8.05: priorita' dei thread di sottofondo (PS5: 256 massima, 767 minima) */
#ifndef PP_PRIO_H
#define PP_PRIO_H
#include <pthread.h>
#ifdef __cplusplus
extern "C" {
#endif
int scePthreadSetprio(pthread_t thread, int prio);
static inline void pp_thread_background(void) { scePthreadSetprio(pthread_self(), 760); }
static inline void pp_thread_below_ui(void) { scePthreadSetprio(pthread_self(), 720); }
#ifdef __cplusplus
}
#endif
#endif
''')
w = load('src/ppcore/pp_webui.c')
w = rep(w, '#define WEBUI_MAX_CONN 16', '#include "pp_prio.h"\n#define WEBUI_MAX_CONN 6 /* v8.05: prima 16 */')
w = rep(w, '''static void *conn_main(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);''', '''static void *conn_main(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_thread_background(); /* v8.05 */''')
w = rep(w, '''static void *server_thread(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);''', '''static void *server_thread(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_thread_background(); /* v8.05 */''')
save('src/ppcore/pp_webui.c', w)
e = load('src/ppcore/pp_dl_engine.c')
e = rep(e, '''static void *worker_main(void *arg) {
    (void)arg;''', '''#include "pp_prio.h"
static void *worker_main(void *arg) {
    (void)arg;
    pp_thread_background(); /* v8.05: il download non rallenta l'interfaccia */''')
save('src/ppcore/pp_dl_engine.c', e)
b = load('src/vendor/ppbt/pp_bt_download.c')
b = rep(b, '''static void *bt4_poller_main(void *arg)
{
    (void)arg;''', '''#include "../../ppcore/pp_prio.h"
static void *bt4_poller_main(void *arg)
{
    (void)arg;
    pp_thread_background(); /* v8.05 */''')
b = rep(b, 'tr_variantDictAddInt (&d, TR_KEY_cache_size_mb,             8);',
           'tr_variantDictAddInt (&d, TR_KEY_cache_size_mb,             32); /* v8.05: prima 8 */')
save('src/vendor/ppbt/pp_bt_download.c', b)
p = load('src/vendor/transmission/libtransmission/platform.c')
p = rep(p, '''static ThreadFuncReturnType ThreadFunc(void* _t)
{
#ifndef _WIN32
    pthread_detach(pthread_self());
#endif''', '''#if defined(__PROSPERO__) || defined(__FreeBSD__)
int scePthreadSetprio(pthread_t thread, int prio);
#endif
static ThreadFuncReturnType ThreadFunc(void* _t)
{
#ifndef _WIN32
    pthread_detach(pthread_self());
#endif
#if defined(__PROSPERO__) || defined(__FreeBSD__)
    scePthreadSetprio(pthread_self(), 760); /* PSPLAY v8.05: torrent sotto l'interfaccia */
#endif''')
save('src/vendor/transmission/libtransmission/platform.c', p)
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''    void spawn_cover_worker(const char *name)
    {''', '''    static void *cover_entry(void *self)
    {
        pp_thread_below_ui(); // v8.05: copertine appena sotto l'interfaccia
        return thread_main(self);
    }
    void spawn_cover_worker(const char *name)
    {''')
c = rep(c, 'if (::pthread_create(&th, &a, &CoverCache::thread_main, this) == 0)',
           'if (::pthread_create(&th, &a, &CoverCache::cover_entry, this) == 0)')
if '#include "ppcore/pp_prio.h"' not in c:
    i = c.find('#include')
    c = c[:i] + '#include "ppcore/pp_prio.h"\n' + c[i:]
save('src/psplay/cover_cache.hpp', c)
print('patch_v805_d_prio: ok')
