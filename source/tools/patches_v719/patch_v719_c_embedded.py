# v7.19: asset essenziali dentro l'eboot e ricerca della cartella reale dell'app.
# Log v7.18: open("/app0/assets/manifest.txt") -> errno 2 (file inesistente): sulla console
# /app0 mostra il contenuto dell'installazione originale, non i file aggiornati.
#  - icone, cataloghi dello shop, logo, payload_store (src/ppcore/embedded_assets.c, generato
#    da tools/gen_embedded_assets.py) estratti all'avvio in <root>/appassets se mancano o sono
#    cambiati; catalogs/index.txt scritto per la lettura dello shop
#  - asset grandi (cheats_db.zip, ps5sx2/): manifest cercato in /app0/assets, nella cartella
#    dell'eseguibile (sysctl KERN_PROC_PATHNAME) e nelle posizioni d'installazione comuni
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/app_paths.c')
s = io.open(p, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:60], s.count(old))
    s = s.replace(old, new)

rep('''#include <unistd.h>
''', '''#include <unistd.h>
#include <sys/sysctl.h>
#include "psplay/zlib/zlib.h"

typedef struct
{
    const char *name;
    const unsigned char *data;
    unsigned int csize;
    unsigned int size;
} ppemb_entry;
extern const ppemb_entry g_ppemb[];
extern const int g_ppemb_count;
''')

rep('''void ppapp_ready(void)
{''', '''/* v7.19: asset incorporati nell'eboot -> <root>/appassets (solo se mancano o sono cambiati) */
int ppapp_extract_embedded(void)
{
    int written = 0, failed = 0;
    char index[4096];
    size_t ilen = 0;
    index[0] = 0;
    for (int i = 0; i < g_ppemb_count; ++i)
    {
        const ppemb_entry *e = &g_ppemb[i];
        char dst[1100];
        snprintf(dst, sizeof(dst), "%s/%s", g_base, e->name);
        if (strncmp(e->name, "catalogs/", 9) == 0 && ilen + strlen(e->name) + 2 < sizeof(index))
            ilen += (size_t)snprintf(index + ilen, sizeof(index) - ilen, "%s\\n", e->name + 9);
        struct stat st;
        if (__real_stat(dst, &st) == 0 && (unsigned long long)st.st_size == e->size)
            continue;
        unsigned char *buf = (unsigned char *)malloc(e->size ? e->size : 1);
        if (!buf)
        {
            ++failed;
            continue;
        }
        uLongf out_len = e->size;
        int ok;
        if (e->csize == e->size)
        {
            memcpy(buf, e->data, e->size);
            ok = 1;
        }
        else
            ok = uncompress(buf, &out_len, e->data, e->csize) == Z_OK && out_len == e->size;
        if (ok)
        {
            char tmp[1110];
            snprintf(tmp, sizeof(tmp), "%s.part", dst);
            mkdirs_for(dst);
            const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            ok = fd >= 0 && write(fd, buf, e->size) == (ssize_t)e->size;
            if (fd >= 0)
                close(fd);
            ok = ok && rename(tmp, dst) == 0;
            if (!ok)
                unlink(tmp);
        }
        free(buf);
        ok ? ++written : ++failed;
    }
    /* indice dei cataloghi (sulla console le cartelle non si possono elencare) */
    char ipath[1100];
    snprintf(ipath, sizeof(ipath), "%s/catalogs/index.txt", g_base);
    mkdirs_for(ipath);
    const int fd = open(ipath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        write(fd, index, ilen);
        close(fd);
    }
    pp_log_write("assets", __func__, "asset incorporati: %d, scritti %d, falliti %d -> %s", g_ppemb_count, written,
                 failed, g_base);
    return written;
}

/* cartella degli asset dell'installazione: /app0/assets, cartella dell'eseguibile, posizioni comuni */
static char g_src[512] = "/app0/assets";
static void find_asset_source(void)
{
    char exe[512] = "", cand[8][512];
    int n = 0;
    snprintf(cand[n++], sizeof(cand[0]), "/app0/assets");
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t len = sizeof(exe) - 1;
    if (sysctl(mib, 4, exe, &len, NULL, 0) == 0 && len > 0)
    {
        exe[len < sizeof(exe) ? len : sizeof(exe) - 1] = 0;
        char *sl = strrchr(exe, '/');
        if (sl)
        {
            *sl = 0;
            snprintf(cand[n++], sizeof(cand[0]), "%s/assets", exe);
            *sl = '/';
        }
    }
    static const char *kCommon[] = {"/data/homebrew/PPSA01475/assets", "/mnt/usb0/homebrew/PPSA01475/assets",
                                    "/mnt/usb0/PPSA01475/assets", "/data/PPSA01475/assets",
                                    "/mnt/ext0/homebrew/PPSA01475/assets"};
    for (unsigned i = 0; i < sizeof(kCommon) / sizeof(kCommon[0]) && n < 8; ++i)
        snprintf(cand[n++], sizeof(cand[0]), "%s", kCommon[i]);
    for (int i = 0; i < n; ++i)
    {
        char m[600];
        snprintf(m, sizeof(m), "%s/manifest.txt", cand[i]);
        const int fd = open(m, O_RDONLY);
        if (fd >= 0)
        {
            close(fd);
            snprintf(g_src, sizeof(g_src), "%s", cand[i]);
            pp_log_write("assets", __func__, "asset dell'installazione in %s (eseguibile: %s)", g_src,
                         exe[0] ? exe : "?");
            return;
        }
    }
    pp_log_write("assets", __func__, "nessun manifest.txt trovato (eseguibile: %s): restano gli asset incorporati",
                 exe[0] ? exe : "?");
}

void ppapp_ready(void)
{''')

rep('''    static const char kManifest[] = "/app0/assets/manifest.txt";
    if (!big)
    {''', '''    if (!big)
        find_asset_source();
    char kManifest[600];
    snprintf(kManifest, sizeof(kManifest), "%s/manifest.txt", g_src);
    if (!big)
    {''')
rep('''        pp_log_write("assets", __func__, "/app0: open %s (errno %d), fopen %s (errno %d)", fd >= 0 ? "ok" : "FALLITA",''',
    '''        pp_log_write("assets", __func__, "%s: open %s (errno %d), fopen %s (errno %d)", g_src, fd >= 0 ? "ok" : "FALLITA",''')
rep('''                         "manifest.txt assente in /app0/assets: la cartella dell'app sulla console non e' "
                         "quella di questa versione (va copiata per intero)");''',
    '''                         "manifest.txt assente in %s: uso gli asset incorporati nell'eboot", g_src);''')
rep('''        snprintf(src, sizeof(src), "/app0/assets/%s", line);''', '''        snprintf(src, sizeof(src), "%s/%s", g_src, line);''')
io.open(p, 'w', encoding='utf-8').write(s)

c = os.path.join(ROOT, 'src/concepts/psplay.cpp')
cs = io.open(c, encoding='utf-8').read()
old = '''        ppapp_sync(0);
        ppapp_ready();'''
assert cs.count(old) == 1
cs = cs.replace(old, '''        ppapp_extract_embedded(); // v7.19: icone e cataloghi dentro l'eboot
        ppapp_sync(0);
        ppapp_ready();''')
old = '''int ppapp_sync(int big);'''
assert cs.count(old) == 1
cs = cs.replace(old, old + '''
int ppapp_extract_embedded(void);''')
assert cs.count('psplay::log::init("PS Play Native GL v7.18");') == 1
cs = cs.replace('psplay::log::init("PS Play Native GL v7.18");', 'psplay::log::init("PS Play Native GL v7.19");')
cs = cs.replace('"PS Play Native GL v7.18 avviato, root="', '"PS Play Native GL v7.19 avviato, root="')
io.open(c, 'w', encoding='utf-8').write(cs)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.018"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.018"', '"contentVersion": "01.007.019"'))
print('patch_v719_c_embedded: ok')
