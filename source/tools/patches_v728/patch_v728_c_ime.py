# v7.28: tastiera di sistema - causa del crash trovata nei log v7.27
# Crash del thread principale aprendo la tastiera: chiamata a indirizzo 0 con argomenti
# (&param, NULL) e r13 = 0x15F895EF (l'ID utente, uguale alla cartella dell'avatar) = la
# chiamata a sceImeDialogInit. Il modulo libSceImeDialog non e' caricato nel processo,
# quindi l'import restava 0.
#  - il modulo si carica esplicitamente (sceKernelLoadStartModule, come l'installatore PKG
#    gia' verificato sulla console) e le funzioni si risolvono con sceKernelDlsym;
#    libSceCommonDialog caricato e inizializzato se presente
#  - se manca anche una sola funzione: tastiera dell'app, senza crash (codice nel log)
#  - la disattivazione automatica causata dal crash della v7.26/7.27 viene tolta una volta
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

c = load('src/ppcore/pp_ime.c')
c = rep(c, '''int sceImeDialogInit(const PpImeParam *param, const void *extended);
int sceImeDialogGetStatus(void);
int sceImeDialogGetResult(PpImeResult *result);
int sceImeDialogTerm(void);
int sceUserServiceGetInitialUser(int32_t *user);''', '''int sceUserServiceGetInitialUser(int32_t *user);
int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, uint32_t flags,
                                 void *opt, int *res);
int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);

/* v7.28: il modulo non e' caricato nel processo -> caricamento esplicito + dlsym */
static int (*p_init)(const PpImeParam *, const void *);
static int (*p_status)(void);
static int (*p_result)(PpImeResult *);
static int (*p_term)(void);
static int s_loaded; /* 0 = da provare, 1 = pronto, -1 = non disponibile */
static int s_load_err;

static int ime_load(void)
{
    if (s_loaded)
        return s_loaded;
    s_loaded = -1;
    {   /* dialoghi comuni: richiesti dalla tastiera su alcuni firmware */
        const int32_t hc = sceKernelLoadStartModule("/system/common/lib/libSceCommonDialog.sprx", 0, NULL, 0, NULL, NULL);
        if (hc >= 0) {
            int (*cd_init)(void) = NULL;
            sceKernelDlsym(hc, "sceCommonDialogInitialize", (void **)&cd_init);
            if (cd_init)
                cd_init(); /* "gia' inizializzato" va bene */
        }
    }
    const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceImeDialog.sprx", 0, NULL, 0, NULL, NULL);
    if (h < 0) {
        s_load_err = h;
        return s_loaded;
    }
    sceKernelDlsym(h, "sceImeDialogInit", (void **)&p_init);
    sceKernelDlsym(h, "sceImeDialogGetStatus", (void **)&p_status);
    sceKernelDlsym(h, "sceImeDialogGetResult", (void **)&p_result);
    sceKernelDlsym(h, "sceImeDialogTerm", (void **)&p_term);
    if (!p_init || !p_status || !p_result || !p_term) {
        s_load_err = -2;
        return s_loaded;
    }
    s_loaded = 1;
    return s_loaded;
}
/* per i log: 0 ok, altrimenti il codice dell'ultimo errore di caricamento */
int pp_ime_load_error(void) { return s_load_err; }''')
c = rep(c, '''    if (s_open)
        return 0;
    PpImeParam p;''', '''    if (s_open)
        return 0;
    if (ime_load() != 1)
        return s_load_err ? s_load_err : -3;
    PpImeParam p;''')
c = rep(c, '    const int rc = sceImeDialogInit(&p, NULL);', '    const int rc = p_init(&p, NULL);')
c = rep(c, '    const int st = sceImeDialogGetStatus();', '    const int st = p_status();')
c = c.replace('        sceImeDialogTerm();\n', '        p_term();\n')
c = c.replace('    sceImeDialogTerm();\n', '    p_term();\n')
c = rep(c, '    sceImeDialogGetResult(&r);', '    p_result(&r);')
import re as _re
assert not _re.search(r'(?<!")\bsceImeDialog\w+\(', c), 'chiamate dirette rimaste'
save('src/ppcore/pp_ime.c', c)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            if (::stat(psplay::dp("/data/ps_play/kbd_kit.txt"), &st) == 0)
            {''', '''            // v7.28: la disattivazione automatica della v7.26/7.27 (modulo non caricato, ora
            // corretto) si toglie una volta sola
            if (::stat(psplay::dp("/data/ps_play/ime_v728.txt"), &st) != 0)
            {
                ime_wtxt(psplay::dp("/data/ps_play/ime_v728.txt"), "1\\n");
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/kbd_kit.txt"), "rb"))
                {
                    char b[8] = {0};
                    std::fread(b, 1, 7, f);
                    std::fclose(f);
                    if (std::strncmp(b, "auto", 4) == 0)
                    {
                        ::unlink(psplay::dp("/data/ps_play/kbd_kit.txt"));
                        PPL_I("ime", "tastiera di sistema riattivata (causa del crash corretta in v7.28)");
                    }
                }
            }
            if (::stat(psplay::dp("/data/ps_play/kbd_kit.txt"), &st) == 0)
            {''')
s = rep(s, '''            PPL_W("ime", "tastiera di sistema non disponibile (0x%08x): uso quella dell'app", static_cast<unsigned>(rc));''',
        '''            PPL_W("ime", "tastiera di sistema non disponibile (0x%08x, modulo 0x%08x): uso quella dell'app",
                  static_cast<unsigned>(rc), static_cast<unsigned>(pp_ime_load_error()));''')
s = rep(s, '''extern "C" int pp_ime_poll(char *out, std::size_t cap);''', '''extern "C" int pp_ime_poll(char *out, std::size_t cap);
extern "C" int pp_ime_load_error(void); // v7.28''')
save('src/concepts/psplay.cpp', s)
print('patch_v728_c_ime: ok')
