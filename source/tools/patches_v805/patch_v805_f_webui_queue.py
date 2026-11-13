# v8.05 (f): WebUI - le richieste in eccesso aspettano invece di essere rifiutate
# Con il tetto di connessioni (v8.05 d), le richieste oltre il limite ricevevano subito un 503:
# una pagina della WebUI apre molte richieste insieme (miniature, aggiornamenti, stream) e parti
# della pagina non si caricavano. Ora: tetto 8 thread (prima 16 da 2 MB), e chi arriva in piu'
# aspetta il turno fino a 3 secondi; il 503 resta solo come ultima risorsa.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '#define WEBUI_MAX_CONN 6 /* v8.05: prima 16 */', '#define WEBUI_MAX_CONN 8 /* v8.05: prima 16; oltre si aspetta il turno */')
w = rep(w, '''        pthread_mutex_lock(&g_conn_mtx);
        const int busy = g_conn_active >= WEBUI_MAX_CONN;
        if (!busy) g_conn_active++;
        pthread_mutex_unlock(&g_conn_mtx);''', '''        int busy = 1;
        for (int waited = 0; waited <= 3000; waited += 50) { /* v8.05: attesa del turno (max 3 s) */
            pthread_mutex_lock(&g_conn_mtx);
            busy = g_conn_active >= WEBUI_MAX_CONN;
            if (!busy) g_conn_active++;
            pthread_mutex_unlock(&g_conn_mtx);
            if (!busy) break;
            usleep(50 * 1000);
        }''')
save('src/ppcore/pp_webui.c', w)
print('patch_v805_f_webui_queue: ok')
