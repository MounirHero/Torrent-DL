# v7.25: thread - stack minimo garantito + tracce dell'avvio libtransmission
# Molti thread nascono con lo stack predefinito (pthread_create con attr NULL, std::thread,
# thread interni di libtransmission/libevent, streaming musica, EPG, WebPanel/SSDP, PKG...),
# che sulla PS5 e' piccolo; parecchi fanno HTTPS (handshake mbedtls + buffer da 16 KB).
#  - --wrap=pthread_create: almeno 1 MB di stack a ogni thread del processo (anche codice di
#    terze parti); all'avvio il log riporta lo stack predefinito reale della console
#  - torrent: dai log v7.24 il thread eventi di libtransmission muore (chiamata a puntatore
#    nullo) ~100 ms dopo l'avvio: una riga di log per ogni passo dell'inizializzazione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

save('src/runtime/thread_stack.c', r'''// PS Play Native GL v7.25 - stack minimo per ogni thread del processo.
// tools/build.sh collega con --wrap=pthread_create quando questo file esiste.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <pthread.h>
#include <stddef.h>

#define PP_MIN_STACK ((size_t)1024 * 1024)

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg);

static size_t g_default_stack;

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    if (attr != NULL)
    {
        size_t ss = 0;
        if (pthread_attr_getstacksize(attr, &ss) == 0 && ss < PP_MIN_STACK)
            pthread_attr_setstacksize((pthread_attr_t *)attr, PP_MIN_STACK);
        return __real_pthread_create(thread, attr, fn, arg);
    }
    pthread_attr_t a;
    if (pthread_attr_init(&a) != 0)
        return __real_pthread_create(thread, NULL, fn, arg);
    pthread_attr_setstacksize(&a, PP_MIN_STACK);
    const int rc = __real_pthread_create(thread, &a, fn, arg);
    pthread_attr_destroy(&a);
    return rc;
}

/* stack predefinito della piattaforma (per i log), 0 se non leggibile */
size_t pp_thread_default_stack(void)
{
    if (g_default_stack == 0)
    {
        pthread_attr_t a;
        size_t ss = 0;
        if (pthread_attr_init(&a) == 0)
        {
            pthread_attr_getstacksize(&a, &ss);
            pthread_attr_destroy(&a);
        }
        g_default_stack = ss;
    }
    return g_default_stack;
}
''')

b = load('tools/build.sh')
b = rep(b, '''if [[ -f $root/src/runtime/app_heap.c ]]; then''', '''# v7.25: stack minimo per ogni thread (src/runtime/thread_stack.c)
if grep -qs '__wrap_pthread_create' "$root/src/runtime/thread_stack.c"; then
    wrap_options+=("--wrap=pthread_create")
fi
if [[ -f $root/src/runtime/app_heap.c ]]; then''')
save('tools/build.sh', b)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        psplay::tls_prime(); // v7.24: tabelle mbedtls pronte prima delle sessioni in parallelo''',
        '''        psplay::tls_prime(); // v7.24: tabelle mbedtls pronte prima delle sessioni in parallelo
        PPL_I("thread", "stack predefinito della console: %zu KB (ogni thread ne riceve almeno 1024)",
              pp_thread_default_stack() / 1024); // v7.25''')
s = rep(s, '''#include "ppcore/ppcore_webui_glue.hpp"
''',
        '''#include "ppcore/ppcore_webui_glue.hpp"
extern "C" std::size_t pp_thread_default_stack(void); // v7.25 (src/runtime/thread_stack.c)
''')
save('src/concepts/psplay.cpp', s)

# torrent: passi dell'inizializzazione
se = load('src/vendor/transmission/libtransmission/session.c')
steps = [
 ('''    tr_variantMergeDicts(&settings, clientSettings);

    TR_ASSERT(session->event_base != NULL);''', 'impostazioni pronte'),
 ('''    tr_setConfigDir(session, data->configDir);
''', 'cartella di configurazione'),
 ('''    session->peerMgr = tr_peerMgrNew(session);
''', 'peer manager'),
 ('''    session->shared = tr_sharedInit(session);
''', 'port forwarding (stub)'),
 ('''        loadBlocklists(session);
    }
''', 'blocklist'),
 ('''    tr_announcerInit(session);
''', 'announcer'),
 ('''    tr_statsInit(session);
''', 'statistiche'),
 ('''    tr_sessionSet(session, &settings);
''', 'impostazioni applicate (porta, DHT)'),
 ('''    tr_udpInit(session);

    if (session->isLPDEnabled)''', 'UDP'),
]
for old, label in steps:
    if label == 'UDP':
        se = rep(se, old, old.replace('tr_udpInit(session);\n', 'tr_udpInit(session);\n    PP_TR_STEP("UDP");\n'))
    else:
        se = rep(se, old, old + '    PP_TR_STEP("%s");\n' % label)
se = rep(se, '''static void tr_sessionInitImpl(void* vdata)
{''', '''/* v7.25 (PS Play): un passo per riga nel log, per localizzare i crash dell'avvio */
#define PP_TR_STEP(x) do { extern void pp_log_write(const char*, const char*, const char*, ...); \\
    pp_log_write("torrent", "init", "passo: %s", x); } while (0)
static void tr_sessionInitImpl(void* vdata)
{
    PP_TR_STEP("inizio (thread eventi)");''')
save('src/vendor/transmission/libtransmission/session.c', se)

t = load('src/vendor/transmission/libtransmission/trevent.c')
t = rep(t, '''    eh->session->evdns_base = evdns_base_new(base, true);
''', '''    pp_log_write("torrent", "libevent", "creo il DNS asincrono...");
    eh->session->evdns_base = evdns_base_new(base, true);
    pp_log_write("torrent", "libevent", "DNS asincrono: %s", eh->session->evdns_base ? "ok" : "NESSUNO");
''')
t = rep(t, '''    event_set_log_callback(logFunc);
''', '''    event_set_log_callback(logFunc);
    pp_log_write("torrent", "libevent", "pipe di risveglio in ascolto, entro nel ciclo eventi");
''')
t = rep(t, '''static void libeventThreadFunc(void* veh)
{''', '''extern void pp_log_write(const char*, const char*, const char*, ...);
static void libeventThreadFunc(void* veh)
{''')
save('src/vendor/transmission/libtransmission/trevent.c', t)
print('patch_v725_b_threads: ok')
