# v7.78 (b): motore di download - aggancio per i download del servizio in background
# La pagina Download usa direttamente l'interfaccia C del motore (pp_dl_list, pp_dl_pause,
# ...). Invece di cambiarla in dieci punti, il motore accetta un "fornitore remoto": i suoi
# download compaiono in pp_dl_list con id da PP_DL_REMOTE_BASE in su, e pausa / ripresa /
# annullamento / rimozione su quegli id vengono inoltrati. Nel servizio ppdl l'aggancio resta
# vuoto e il motore si comporta come prima.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

h = load('src/ppcore/pp_dl_engine.h')
h = rep(h, '''int  pp_dl_active_count(void);   /* queued + active */''', '''int  pp_dl_active_count(void);   /* queued + active */

/* v7.78: download di un servizio esterno (ppdl, in background) mostrati e comandati come i
 * locali. list riempie out con id gia' spostati di PP_DL_REMOTE_BASE; cmd riceve il verbo
 * (PAUSE, RESUME, CANCEL, REMOVE, CLEAR) e l'id del servizio; active conta in coda + attivi.
 * Le funzioni devono essere rapide (dati in cache): si chiamano dal thread dell'interfaccia. */
#define PP_DL_REMOTE_BASE 100000
void pp_dl_set_remote(int (*list)(pp_dl_info *out, int max), void (*cmd)(const char *verb, int id),
                      int (*active)(void));''')
save('src/ppcore/pp_dl_engine.h', h)

c = load('src/ppcore/pp_dl_engine.c')
c = rep(c, '''void pp_dl_pause(int id) {\n''', '''/* v7.78: fornitore remoto (servizio di download in background) */
static int  (*g_remote_list)(pp_dl_info *out, int max) = 0;
static void (*g_remote_cmd)(const char *verb, int id) = 0;
static int  (*g_remote_active)(void) = 0;
void pp_dl_set_remote(int (*list)(pp_dl_info *out, int max), void (*cmd)(const char *verb, int id),
                      int (*active)(void)) {
    g_remote_list = list; g_remote_cmd = cmd; g_remote_active = active;
}
static int remote_route(const char *verb, int id) {
    if (id < PP_DL_REMOTE_BASE) return 0;
    if (g_remote_cmd) g_remote_cmd(verb, id - PP_DL_REMOTE_BASE);
    return 1;
}

void pp_dl_pause(int id) {\n''')
c = rep(c, '''        snprintf(o->source, sizeof(o->source), "%s", s->source);
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}''', '''        snprintf(o->source, sizeof(o->source), "%s", s->source);
    }
    pthread_mutex_unlock(&g_lock);
    if (g_remote_list && n < max) /* v7.78: poi quelli del servizio in background */
        n += g_remote_list(out + n, max - n);
    return n;
}''')
for verb, fn in (('PAUSE', 'pause'), ('RESUME', 'resume'), ('CANCEL', 'cancel'), ('REMOVE', 'remove')):
    c = rep(c, 'void pp_dl_%s(int id) {\n' % fn, 'void pp_dl_%s(int id) {\n    if (remote_route("%s", id)) return; /* v7.78 */\n' % (fn, verb))
c = rep(c, '''void pp_dl_clear_finished(void) {''', '''void pp_dl_clear_finished(void) {
    if (g_remote_cmd) g_remote_cmd("CLEAR", 0); /* v7.78 */''')
n = c.index('int pp_dl_active_count(void) {')
e = c.index('\n}\n', n)
body = c[n:e]
assert 'return n;' in body, body
c = c[:n] + body.replace('return n;', 'return n + (g_remote_active ? g_remote_active() : 0); /* v7.78 */') + c[e:]
save('src/ppcore/pp_dl_engine.c', c)
print('patch_v778_b_engine_remote: ok')
