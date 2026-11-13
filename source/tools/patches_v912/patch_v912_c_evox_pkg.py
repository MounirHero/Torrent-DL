# v9.12 (c): Shop - "Homebrew evoX PKG": the homebrew PKGs of evoX json/pkg.json, bundled FILTERED as
#  assets/evox/pkg.json (8 of 15). Left out: game stores/installers (FPKGi, PS5-Shop-Appkg, PS5Library) and packages
#  that carry commercial games (Paprium, Killer Instinct arcade EmuPack, God of War Betrayal port, Mario Kart 64 port).
#  PKGs download like every other Shop PKG (Downloader::kDir()); only the ZIP catalog goes to /data/homebrew.
import io, os, json
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
EXCLUDE = ('fpkgi', 'shop-appkg', 'ps5library', 'paprium', 'emupack', 'gow-betrayal', 'mk64')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
src = json.load(io.open(os.path.join(HERE, '../evox/json/pkg.json'), encoding='utf-8'))
keep = [p for p in src['packages'] if not any(x in (p['name'] + ' ' + p['url']).lower() for x in EXCLUDE)]
assert len(keep) == 8, len(keep)
os.makedirs(os.path.join(ROOT, 'assets/evox'), exist_ok=True)
io.open(os.path.join(ROOT, 'assets/evox/pkg.json'), 'w', encoding='utf-8').write(
    json.dumps({'name': 'evoX homebrew PKG', 'packages': keep}, ensure_ascii=False, indent=1))

p = load('src/concepts/psplay.cpp')
p = rep(p, '''                c.name = "evoX";
                c.url = std::string("file://") + ev;
                catalogs_.push_back(std::move(c));
            }
        }''', '''                c.name = "evoX";
                c.url = std::string("file://") + ev;
                catalogs_.push_back(std::move(c));
            }
            const char *ep = "/app0/assets/evox/pkg.json"; // v9.12: evoX homebrew PKGs (filtered)
            if (::access(ep, R_OK) == 0)
            {
                ShopCatalog c;
                c.section = "Homebrew";
                c.name = "evoX PKG";
                c.url = std::string("file://") + ep;
                catalogs_.push_back(std::move(c));
            }
        }''')
p = rep(p, '''    bool shop_is_evox() const { return shop_cur_url_.find("/assets/evox/") != std::string::npos; }''',
           '''    bool shop_is_evox() const { return shop_cur_url_.find("/assets/evox/homebrew_page.json") != std::string::npos; }''')
save('src/concepts/psplay.cpp', p)
print('patch_v912_c_evox_pkg: ok (%d PKG)' % len(keep))
