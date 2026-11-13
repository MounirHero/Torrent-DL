# v7.21: l'app si incantava ~2 s dopo l'apertura (log console v7.19, segnalazione utente).
# Un download da akirabox (pagina dietro Cloudflare) era rimasto nella coda salvata
# (logs/queue.db). A ogni avvio il motore lo riprendeva da solo: risoluzione -> "needs_browser"
# -> RESOLVE FAIL -> download della pagina HTML (dl_fetch_page) -> crash del thread del motore
# (SIGSEGV, 7 volte nel crash.log). Riprodotto sul PC il percorso senza crash con un server
# locale: il crash dipende dalla pagina/certificato reale, quindi si chiude il percorso:
#  1. pagina che richiede un browser (needs_browser/captcha): nessun download della pagina,
#     errore chiaro sulla voce ("serve il browser: usa il tunnel dallo shop")
#  2. alla ricarica della coda, i download ancora da risolvere ripartono IN PAUSA: un link
#     problematico non puo' piu' bloccare l'app a ogni apertura (si riprende a mano)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/pp_dl_engine.c')
s = io.open(p, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)

rep('''static int dl_resolve_direct(const char *page_url, char *out, size_t osz) {''',
    '''/* v7.21: ultima risoluzione bloccata da captcha/browser (letta dal worker subito dopo) */
static volatile int g_resolve_blocked;
static int dl_resolve_direct(const char *page_url, char *out, size_t osz) {
    g_resolve_blocked = 0;''')
rep('''        if (rr == PP_RES_CAPTCHA || rr == PP_RES_NEEDSBROWSER)
            pp_dl_elog("RESOLVE blocked (%s) url=%s",''', '''        if (rr == PP_RES_CAPTCHA || rr == PP_RES_NEEDSBROWSER)
            g_resolve_blocked = 1;
        if (rr == PP_RES_CAPTCHA || rr == PP_RES_NEEDSBROWSER)
            pp_dl_elog("RESOLVE blocked (%s) url=%s",''')
rep('''                pp_dl_elog("RESOLVE FAIL label=%s url=%s", s->label, url);''',
    '''                pp_dl_elog("RESOLVE FAIL label=%s url=%s", s->label, url);
                if (g_resolve_blocked) {
                    /* v7.21: pagina dietro captcha/Cloudflare: non la si scarica (su console
                     * questo passaggio mandava in crash il motore) e non si riprova */
                    pthread_mutex_lock(&g_lock);
                    snprintf(s->err, sizeof(s->err), "%s",
                             "serve il browser (captcha/Cloudflare): usa il tunnel dallo shop");
                    pthread_mutex_unlock(&g_lock);
                    return -1;
                }''')
rep('''    if (err && strstr(err, "empty response")) return 0;''', '''    if (err && strstr(err, "empty response")) return 0;
    if (err && strstr(err, "serve il browser")) return 0; /* v7.21: inutile riprovare */''')
rep('''            s->used = 1; s->id = g_next_id++;
            s->state = PP_DL_QUEUED;''', '''            s->used = 1; s->id = g_next_id++;
            /* v7.21: i link ancora da risolvere ripartono in pausa (niente ripresa automatica
             * di una pagina che puo' bloccare l'app a ogni avvio); gli altri come prima */
            s->state = resolve ? PP_DL_PAUSED : PP_DL_QUEUED;
            if (resolve)
                snprintf(s->err, sizeof(s->err), "%s", "in pausa al riavvio: Croce per riprendere");''')

# 3. BUG DEL MOTORE ELF: ev_push() prende g_lock al suo interno ma il worker la chiama mentre
#    tiene gia' g_lock (rami "DONE" e "FAIL"). Con un mutex normale il thread si blocca da solo
#    e con lui chiunque chieda la lista dei download (pagina Download, WebUI, tick dell'app):
#    l'app si incanta. Riprodotto sul PC (thread principale fermo in pp_dl_list ->
#    pthread_mutex_lock). g_lock diventa ricorsivo all'avvio del motore.
rep('''void pp_dl_engine_init(void) {''', '''void pp_dl_engine_init(void) {
    {   /* v7.21: g_lock ricorsivo (ev_push lo riprende mentre il worker lo tiene) */
        static int lock_ready;
        if (!lock_ready) {
            pthread_mutexattr_t ma;
            pthread_mutexattr_init(&ma);
            pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
            pthread_mutex_init(&g_lock, &ma);
            pthread_mutexattr_destroy(&ma);
            lock_ready = 1;
        }
    }''')
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v721_a_dl_blocked: ok')
