# v9.25 (b): "Homebrew evoX PKG: icons are not fetched at all" (user). pkg.json has no pictures and its files are in
#  nexgen999's repository (no owner picture since v9.21). evoX ships icons for these PKGs in its own repository
#  (assets/icon): the 7 we need are kept in tools/evox/icons, resized to 256 px into assets/evox/icons, and the bundled
#  catalog gets an "icon" per entry. The catalog reader also accepts local pictures under /app0/.
import io, os, json
from PIL import Image
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
SRC = os.path.join(HERE, '../evox/icons')
MAP = [('avatar-changer', 'Avatar Changer PS5.png', 'avatar-changer.png'), ('homebrewloader', 'homebrew-launcher.png', 'homebrew-loader.png'),
       ('homebrew store', 'Homebrew-Store.png', 'homebrew-store.png'), ('internetbrowser', 'Internet-browser_Media.png', 'internet-browser.png'),
       ('itemzflow', 'Itemzflow Game Manager.png', 'itemzflow.png'), ('ps5-xplorer', 'PS5-Xplorer.png', 'ps5-xplorer.png'),
       ('ps5webit', 'ps5webkit-nexgen.png', 'ps5webkit.png')]
out = os.path.join(ROOT, 'assets/evox/icons')
os.makedirs(out, exist_ok=True)
for _, src, dst in MAP:
    im = Image.open(os.path.join(SRC, src)).convert('RGBA')
    im.thumbnail((256, 256), Image.LANCZOS)
    im.save(os.path.join(out, dst), optimize=True)
d = json.load(io.open(os.path.join(ROOT, 'assets/evox/pkg.json'), encoding='utf-8'))
n = 0
for it in d['packages']:
    nm = it['name'].lower()
    for key, _, dst in MAP:
        if key in nm:
            it['icon'] = '/app0/assets/evox/icons/' + dst; n += 1; break
assert n == len(d['packages']) == 8, n
io.open(os.path.join(ROOT, 'assets/evox/pkg.json'), 'w', encoding='utf-8').write(json.dumps(d, ensure_ascii=False, indent=1))
c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''            if (cJSON_IsString(c) && is_url(c->valuestring))
                return c->valuestring;
            if (cJSON_IsObject(c))
            {
                const std::string u = field(c, {"url", "src", "href", "link"});''', '''            if (cJSON_IsString(c) && (is_url(c->valuestring) || std::strncmp(c->valuestring, "/app0/", 6) == 0)) // v9.25: + bundled
                return c->valuestring;
            if (cJSON_IsObject(c))
            {
                const std::string u = field(c, {"url", "src", "href", "link"});''')
save('src/psplay/catalog_parse.hpp', c)
print('patch_v925_b_evox_pkg_icons: ok (%d icons)' % n)
