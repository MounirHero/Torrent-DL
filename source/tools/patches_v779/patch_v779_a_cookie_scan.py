# v7.79 (a): pp_browser_cookie - scanner cookie WebKit + auth-replay
# Il build scopre da solo i .c in src/ppcore (vedi app.ninja): basta copiarli.
# Aggancio: tentativo aggiuntivo in dl_resolve_direct (dopo i provider noti,
# prima del fallback HTML) e avvio dello scanner all'apertura della pagina Download.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# 1. copia i sorgenti del modulo
for f in ('pp_browser_cookie.h', 'pp_browser_cookie.c'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))

# 2. hook in dl_resolve_direct
c = load('src/ppcore/pp_dl_engine.c')
c = rep(c, '''    /* fallback generico: pagina -> primo URL con estensione file nota */
    char *html = NULL;''', '''    /* v7.79: cookie-replay con cf_clearance dal browser WebKit della console.
     * Lo scanner pp_bck parte all'apertura della pagina Download; se ha i cookie
     * dell'ultima sessione Cloudflare, un auth-replay HTTPS recupera il link
     * diretto anche dietro Cloudflare. Tentativo aggiuntivo: se fallisce si
     * prosegue col fallback sotto, esattamente come prima. */
    {
        extern int pp_bck_resolve_url(const char *url, char *out, size_t cap);
        extern int pp_bck_running(void);
        if (pp_bck_running()) {
            char bck_out[1024];
            if (pp_bck_resolve_url(page_url, bck_out, sizeof(bck_out)) == 0 && bck_out[0] && osz > 0) {
                strncpy(out, bck_out, osz - 1);
                out[osz - 1] = 0;
                pp_dl_elog("RESOLVE engine=cookie_replay url=%s -> %s", page_url, bck_out);
                g_resolve_blocked = 0;
                return 0;
            }
        }
    }
    /* fallback generico: pagina -> primo URL con estensione file nota */
    char *html = NULL;''')
save('src/ppcore/pp_dl_engine.c', c)

# 3. avvio scanner dalla pagina Download (entrambe le ensure())
s = load('src/concepts/psplay.cpp')
if '#include "ppcore/pp_browser_cookie.h"' not in s:
    s = rep(s, '#include "ppcore/pp_capture.h"\n',
            '#include "ppcore/pp_capture.h"\n#include "ppcore/pp_browser_cookie.h"\n')
n = s.count('downloader_.ensure();')
assert n == 2, n
s = s.replace('downloader_.ensure();',
              'downloader_.ensure();\n            pp_bck_start(); // v7.79: scanner cookie WebKit per il cookie-replay')
save('src/concepts/psplay.cpp', s)
print('patch_v779_a_cookie_scan: ok')
