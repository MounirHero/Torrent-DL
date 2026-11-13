# v7.23: porting del motore di cattura dell'ELF nel progetto nativo + diagnosi.
# L'ELF ha gia' l'approccio giusto (quello chiesto dall'utente): nanoDNS in-process
# devia i domini file-host su 127.0.0.1, un relay :443 annusa l'SNI dal ClientHello e
# lascia il TLS end-to-end al browser di sistema (niente loop Cloudflare), un relay :80
# cattura le GET verso i file. Cosi' si ottiene l'URL COMPLETO post-captcha, coi token.
#
# Questa patch:
#  - adatta pp_capture.c al nativo: log in /data/ps_play/logs/capture.log (non /mnt/usb0),
#    sysctl guardato da __ORBIS__, e DIAGNOSI: ogni host contattato (da SNI e da Host:)
#    viene annotato con nome, se e' stato deviato, e se la GET sembra un file.
#  - NON tocca pp_nanodns.c (gia' ok).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:70], s.count(old))
    return s.replace(old, new)

# --- pp_capture.h: log su /data/ps_play/logs ---
h = load('src/ppcore/pp_capture.h')
h = rep(h, '#define PP_CAPTURE_LOG           "/mnt/usb0/psplay/capture.log"',
        '#define PP_CAPTURE_LOG           "/data/ps_play/logs/capture.log"')
save('src/ppcore/pp_capture.h', h)

c = load('src/ppcore/pp_capture.c')

# --- sysctl.h solo su Orbis (PC test: stub) ---
# sysctl: su PS5/BSD serve <sys/sysctl.h>; sul PC di test lo escludiamo con -DPP_PC_TEST
c = rep(c, '#include <sys/sysctl.h>',
        '#ifndef PP_PC_TEST\n#include <sys/sysctl.h>\n#endif')

# --- DIAGNOSI nel relay :443 (SNI) ---
c = rep(c, '''    cap_log("443: relay %s ok", sni);''',
        '''    cap_log("diag: 443 host=%s -> relay ok (TLS end-to-end dal browser)", sni);''')
c = rep(c, '''    if (sni_from_clienthello(hello, (size_t)n, sni, sizeof sni) != 0) {
        cap_log("443: ClientHello senza SNI, chiuso");
        close(c); return;
    }''',
        '''    if (sni_from_clienthello(hello, (size_t)n, sni, sizeof sni) != 0) {
        cap_log("diag: 443 ClientHello senza SNI (%d byte), chiuso", (int)n);
        close(c); return;
    }''')

# --- DIAGNOSI nel relay :80: logga OGNI richiesta, non solo i file catturati ---
c = rep(c, '''    if (!strcasecmp(method, "GET") && path_is_file(path)) {
        char url[PP_CAPTURE_URL_MAX];
        snprintf(url, sizeof url, "http://%s%s", host, path);
        log_capture(host, path);
        on_captured(url);''',
        '''    /* v7.23 diagnosi: annota ogni richiesta che passa dal relay :80 */
    {
        char pshort[120];
        snprintf(pshort, sizeof pshort, "%.119s", path);
        cap_log("diag: 80 %s http://%s%s%s", method, host, pshort,
                (!strcasecmp(method, "GET") && path_is_file(path)) ? "  <== FILE" : "");
    }
    if (!strcasecmp(method, "GET") && path_is_file(path)) {
        char url[PP_CAPTURE_URL_MAX];
        snprintf(url, sizeof url, "http://%s%s", host, path);
        log_capture(host, path);
        on_captured(url);''')

# --- crea la cartella logs prima di aprire capture.log ---
c = rep(c, '''static void log_capture(const char *host, const char *path)
{
    FILE *f = fopen(PP_CAPTURE_LOG, "a");''',
        '''static void log_capture(const char *host, const char *path)
{
    extern int pp_mkdirs_for(const char *); pp_mkdirs_for(PP_CAPTURE_LOG);
    FILE *f = fopen(PP_CAPTURE_LOG, "a");''')

# --- cap_log duplica anche su capture.log (file dedicato, cosi' l'utente lo trova subito) ---
c = rep(c, '''    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("capture", "capture", "%s", msg);
}''',
        '''    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("capture", "capture", "%s", msg);
    extern int pp_mkdirs_for(const char *); pp_mkdirs_for(PP_CAPTURE_LOG);
    FILE *lf = fopen(PP_CAPTURE_LOG, "a");
    if (lf) { fprintf(lf, "%llu %s\\n", (unsigned long long)time(NULL), msg); fclose(lf); }
}''')
save('src/ppcore/pp_capture.c', c)
print('patch_v723_a_capture_port: ok')

# --- esporta pp_mkdirs_for da app_paths.c (riusa mkdirs_for) ---
ap = load('src/ppcore/app_paths.c')
if 'int pp_mkdirs_for' not in ap:
    ap = rep(ap, '''static void mkdirs_for(const char *file)
{
    char d[1024];''', '''int pp_mkdirs_for(const char *file)
{
    char d[1024];''')
    ap = rep(ap, '''            mkdir(d, 0777);
            *p = '/';
        }
}

/* copia con le chiamate di sistema''', '''            mkdir(d, 0777);
            *p = '/';
        }
    return 0;
}
static void mkdirs_for(const char *file) { pp_mkdirs_for(file); }

/* copia con le chiamate di sistema''')
    save('src/ppcore/app_paths.c', ap)
    print('export pp_mkdirs_for: ok')
