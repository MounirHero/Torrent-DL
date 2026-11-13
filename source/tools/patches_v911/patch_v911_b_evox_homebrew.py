# v9.11 (b): Shop - "Homebrew evoX": the 84 homebrew apps/games/tools of the evoX catalog (json/homebrew_page.json,
#  bundled as assets/evox/homebrew_page.json). Each is a ZIP of an app folder (titleid): the Shop downloads it into
#  /data/homebrew (created if missing); the user extracts it from Files (Extract here / Extract to folder).
#  The catalog parser also shows "author" with publisher/developer/studio (evoX has an author for every app).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
os.makedirs(os.path.join(ROOT, 'assets/evox'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, '../evox/json/homebrew_page.json'), os.path.join(ROOT, 'assets/evox/homebrew_page.json'))

c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''add(field(e, {"publisher", "developer", "studio"}));''',
           '''add(field(e, {"publisher", "developer", "studio", "author"})); // v9.11: author (evoX)''')
save('src/psplay/catalog_parse.hpp', c)

p = load('src/concepts/psplay.cpp')
p = rep(p, '''        shop_section_ = 0;
        shop_cat_ = 0;
        shop_build_order();''', '''        { // v9.11: evoX homebrew apps (ZIPs of app folders), bundled with PS Play
            const char *ev = "/app0/assets/evox/homebrew_page.json";
            if (::access(ev, R_OK) == 0)
            {
                ShopCatalog c;
                c.section = "Homebrew";
                c.name = "evoX";
                c.url = std::string("file://") + ev;
                catalogs_.push_back(std::move(c));
            }
        }
        shop_section_ = 0;
        shop_cat_ = 0;
        shop_build_order();''')
p = rep(p, '''    bool shop_is_settings() const { return shop_cur_url_ == "set:"; }''', '''    bool shop_is_settings() const { return shop_cur_url_ == "set:"; }
    // v9.11: the evoX homebrew catalog - its ZIPs go to /data/homebrew, to extract from Files
    bool shop_is_evox() const { return shop_cur_url_.find("/assets/evox/") != std::string::npos; }
    std::string shop_dl_dir() const
    {
        if (!shop_is_evox())
            return psplay::Downloader::kDir();
        ::mkdir("/data/homebrew", 0777);
        return "/data/homebrew";
    }''')
p = rep(p, '''                            start_download(item.name, pick, psplay::Downloader::kDir());''',
           '''                            start_download(item.name, pick, shop_dl_dir());''')
p = rep(p, '''                        mirror_probe_start(item.name, psplay::Downloader::kDir(), urls);''',
           '''                        mirror_probe_start(item.name, shop_dl_dir(), urls);''')
p = rep(p, '''                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''',
           '''                    const int sr = start_download(item.name, url, shop_dl_dir()); // v7.80, v9.11''')
p = rep(p, '''                        : T("Added to queue: ", "Aggiunto alla coda: ") + item.name;
                    feedback.play(audio::Cue::open, 0.9f);
                }
            }
            break;
        case Page::settings:''', '''                        : T("Added to queue: ", "Aggiunto alla coda: ") + item.name;
                    if (shop_is_evox() && sr >= 0 && sr != 1 && sr != 2) // v9.11
                        store_note_ = T("Downloading the ZIP to /data/homebrew - then extract it from Files: ",
                                        "Scarico lo ZIP in /data/homebrew - poi estrailo da File: ") + item.name;
                    feedback.play(audio::Cue::open, 0.9f);
                }
            }
            break;
        case Page::settings:''')
save('src/concepts/psplay.cpp', p)
print('patch_v911_b_evox_homebrew: ok')
