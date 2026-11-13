# v7.27: Torrent - causa trovata e riprodotta sul PC
# libtransmission 3.00 + pp_bt_download compilati per il PC con le stesse opzioni della build
# PS5 (libevent 2.1, mbedtls 2.28) e avviati come nell'app:
#  - stack normale: avvio completo (INIT OK, START OK)
#  - thread creati con lo stack predefinito ridotto (24 o 16 KB, come i thread di un titolo
#    PS5 senza attributi): SIGSEGV durante l'inizializzazione della sessione, nel thread
#    eventi - stessa fase del crash nei log v7.24 (~100 ms dopo l'avvio del thread eventi,
#    chiamata a indirizzo 0 con primo argomento = descrittore della pipe)
#  - con la correzione v7.25 (--wrap=pthread_create, 1 MB minimo): avvio completo
# L'ELF girava come payload, con stack predefiniti diversi; il titolo PPSA no.
# Rinforzi:
#  - tr_threadNew (thread eventi, bootstrap DHT) chiede esplicitamente 1 MB di stack
#  - libevent torna al backend predefinito (kqueue), quello con cui l'ELF funzionava sulla
#    PS5: il passaggio a poll della v7.24 nasceva da un sospetto smentito dalla simulazione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

p = load('src/vendor/transmission/libtransmission/platform.c')
p = rep(p, '''    pthread_create(&t->thread, NULL, (void* (*)(void*))ThreadFunc, t);''',
        '''    /* v7.27 (PS Play): 1 MB di stack - con lo stack predefinito di un titolo PS5 l'avvio
       della sessione (thread eventi) andava in overflow (riprodotto sul PC) */
    {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 1024 * 1024);
        pthread_create(&t->thread, &attr, (void* (*)(void*))ThreadFunc, t);
        pthread_attr_destroy(&attr);
    }''')
save('src/vendor/transmission/libtransmission/platform.c', p)

t = load('src/vendor/transmission/libtransmission/trevent.c')
t = rep(t, '''    /* v7.24 (PS Play): niente kqueue - con la pipe di risveglio era il punto fragile */
    {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        struct event_config* cfg = event_config_new();
        base = NULL;
        if (cfg != NULL)
        {
            event_config_avoid_method(cfg, "kqueue");
            base = event_base_new_with_config(cfg);
            event_config_free(cfg);
        }
        if (base == NULL)
        {
            base = event_base_new();
        }
        pp_log_write("torrent", "libevent", "thread eventi: backend %s",
                     base != NULL ? event_base_get_method(base) : "NESSUNO");
    }''', '''    /* v7.27 (PS Play): backend predefinito (kqueue), come nell'ELF che funzionava sulla PS5;
       la causa dei crash era lo stack del thread, non il backend */
    base = event_base_new();
    pp_log_write("torrent", "libevent", "thread eventi: backend %s",
                 base != NULL ? event_base_get_method(base) : "NESSUNO");''')
save('src/vendor/transmission/libtransmission/trevent.c', t)
print('patch_v727_a_torrent: ok')
