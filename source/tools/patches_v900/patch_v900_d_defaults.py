# v9.00 (d): first-run defaults (user, for beta1). Only where nothing was saved: every one of these is read from its
#  own file when it exists, so people who changed them keep their choice.
#  - Home order (no config/home_order.txt): Games = Emulators, then the console's games; Media & tools = Jailbreak News,
#    Shop, PKG Install, Payload, File Manager, Download, Torrent, Streaming, IPTV, DLNA, Gallery, Music, PC, Ladybird,
#    Settings (Shop, PKG Install and Payload move there through the v8.44 "listed in another section's order" rule).
#  - "Recenti" is not in the list: hidden on first run (no config/home_hidden.txt), it can be shown again.
#  - Accent Blue, Clock at the top ON, animated background Music, tile icons White (icon theme 1: the only "white"
#    tile option there is).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_hidden.txt"), "rb"))
        {
            char ln[300];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\\r\\n")] = 0; if (ln[0]) home_hidden_.insert(ln); }
            std::fclose(f);
        }''', '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_hidden.txt"), "rb"))
        {
            char ln[300];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\\r\\n")] = 0; if (ln[0]) home_hidden_.insert(ln); }
            std::fclose(f);
        }
        else
            home_hidden_.insert("Recenti"); // v9.00: first run - not in the default home (can be shown again)''')
s = rep(s, '''                if (bar) home_order_[std::atoi(ln)].push_back(bar + 1);
            }
            std::fclose(f);
        }''', '''                if (bar) home_order_[std::atoi(ln)].push_back(bar + 1);
            }
            std::fclose(f);
        }
        else // v9.00: first run - the default order (Shop, PKG Install and Payload move to Media & tools)
        {
            home_order_[0] = {"Emulators"};
            home_order_[1] = {"Jailbreak News", "Shop", "PKG Install", "Payload", "File Manager", "Download", "Torrent", "Streaming",
                              "IPTV", "DLNA", "Gallery", "Music", "PC", "Ladybird", "Settings"};
        }''')
s = rep(s, '''    int accent_idx_ = 0; // 0=Auto''', '''    int accent_idx_ = 2; // v9.00: Blue by default (was Auto); 0=Auto''')
s = rep(s, '''    int start_last_ = 0, nextep_auto_ = 1, confirm_del_ = 1, show_clock_ = 0;''', '''    int start_last_ = 0, nextep_auto_ = 1, confirm_del_ = 1, show_clock_ = 1; // v9.00: clock on by default''')
s = rep(s, '''    int anim_bg_ = 0; // v7.90:''', '''    int anim_bg_ = 12; // v9.00: Music by default (was Aurora); v7.90:''')
s = rep(s, '''    int icon_theme_ = 0, tile_color_mode_ = 0,''', '''    int icon_theme_ = 1 /* v9.00: white tile icons by default */, tile_color_mode_ = 0,''')
save('src/concepts/psplay.cpp', s)
print('patch_v900_d_defaults: ok')
