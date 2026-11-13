# v7.18: asset di /app0 leggibili (icone fornite, cataloghi dello shop, DB cheat) e icone dei
# giochi installati.
#  - tools/build.sh: assets/manifest.txt (percorso|dimensione di ogni asset, tranne audio e
#    font che legge il kit) e --wrap di fopen/access/opendir/stat verso src/ppcore/app_paths.c
#  - avvio: copia degli asset in <root>/appassets (piccoli subito, grandi su un thread)
#  - icone dei giochi: prima /user/appmeta/<ID>/icon0.png (unica posizione per i giochi PS4
#    CUSA e per molti PS5), poi /user/app/<ID>/sce_sys/icon0.png
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('tools/build.sh', [
('''if grep -qs '__wrap_sceSystemServiceHideSplashScreen' "$root/src/runtime/runtime_shims.c"; then''',
 '''# v7.18: percorsi /app0/assets reindirizzati alla copia leggibile (src/ppcore/app_paths.c)
if grep -qs '__wrap_fopen' "$root/src/ppcore/app_paths.c"; then
    for symbol in fopen access opendir stat; do
        wrap_options+=("--wrap=$symbol")
    done
fi
if grep -qs '__wrap_sceSystemServiceHideSplashScreen' "$root/src/runtime/runtime_shims.c"; then'''),
('''# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)''',
 '''# v7.18: manifesto di tutti gli asset di PS Play (audio e font li legge il kit): l'app li copia
# all'avvio con open/read, perche' sulla console le cartelle di /app0 non si possono elencare
(cd "$app/assets" && find . -type f ! -path './audio/*' ! -path './fonts/*' ! -name manifest.txt \\
    -printf '%P|%s\\n' | LC_ALL=C sort > manifest.txt)
# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)'''),
])

p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''        psplay::plog("boot", "PS Play Native GL v7.8 avviato, root=" + psplay::data_root());'''
new = '''        psplay::plog("boot", "PS Play Native GL v7.18 avviato, root=" + psplay::data_root());
        // v7.18: asset di /app0 copiati dove tutto il codice li legge (vedi app_paths.c)
        ppapp_set_base(psplay::data_root().c_str());
        ppapp_sync(0);
        ppapp_ready();
        psplay::spawn_worker("assets_big", [](void *) -> void * { ppapp_sync(1); return nullptr; }, nullptr);'''
assert s.count(old) == 1
s = s.replace(old, new)
old = '''#include "psplay/pkg_meta.hpp"       // v7.14: metadati PKG dall'ELF'''
assert s.count(old) == 1
s = s.replace(old, old + '''
extern "C"
{
void ppapp_set_base(const char *data_root); // v7.18
int ppapp_sync(int big);
void ppapp_ready(void);
}''')
# icone dei giochi: appmeta prima di sce_sys
n_before = s.count('/sce_sys/icon0.png")')
s, n = re.subn(r'psplay::load_texture\(\s*"/user/app/" \+ ([a-zA-Z_.]+) \+ "/sce_sys/icon0.png"\)',
               r'game_icon(\1)', s)
assert n == 3, n
old = '''    // ================= v7.15: WebUI completo dell'ELF (porta 2124) ================='''
assert s.count(old) == 1
s = s.replace(old, '''    // v7.18: icona di un titolo installato. I giochi PS4 (CUSA) e molti PS5 hanno l'icona solo
    // in /user/appmeta/<ID>/icon0.png; /user/app/<ID>/sce_sys/icon0.png resta come seconda via.
    static std::uint32_t game_icon(const std::string &tid)
    {
        std::uint32_t t = psplay::load_texture("/user/appmeta/" + tid + "/icon0.png");
        if (!t)
            t = psplay::load_texture("/user/app/" + tid + "/sce_sys/icon0.png");
        return t;
    }

''' + old)
assert s.count('psplay::log::init("PS Play Native GL v7.17");') == 1
s = s.replace('psplay::log::init("PS Play Native GL v7.17");', 'psplay::log::init("PS Play Native GL v7.18");')
io.open(p, 'w', encoding='utf-8').write(s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.017"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.017"', '"contentVersion": "01.007.018"'))
print('patch_v718_b_assets_icons: ok')
