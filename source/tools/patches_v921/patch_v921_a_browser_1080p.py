# v9.21 (a): browser "looks like the 90s" (user, v9.19 - it starts now: probe 1-5 all ok, Messages read from /data).
#  NetSurf drew the page at 1280x720 and PS Play stretched it to 1920x1080 with linear filtering: ~17 px text blown up.
#  Now NetSurf draws at 1920x1080 (no stretching) and Choices asks for 150% zoom: the page is as wide as before (1280
#  CSS px) with ~25 px crisp text for a TV; toolbar and scroll bars scaled to match; anti-aliased fonts explicit.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''    static constexpr int kNsW = 1280, kNsH = 720; // drawn at 720p, scaled to the screen''',
           '''    static constexpr int kNsW = 1920, kNsH = 1080; // v9.21: drawn at the screen size (720p stretched looked blurry)''')
p = rep(p, '''a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720";''', '''a3[] = "-w", a4[] = "1920", a5[] = "-h", a6[] = "1080"; // v9.21''')
p = rep(p, '''                                 "fb_toolbar_size:36\\n"
                                 "fb_furniture_size:20\\n", f);''', '''                                 "fb_toolbar_size:54\\n"
                                 "fb_furniture_size:30\\n"
                                 "fb_font_monochrome:0\\n"
                                 "scale:150\\n", f); // v9.21: 1080p page, 150% zoom for a TV''')
save('src/concepts/psplay.cpp', p)
CH = ('homepage_url:https://html.duckduckgo.com/html/\nenable_javascript:0\ncookie_file:/data/ps_play/browser/Cookies\n'
      'cookie_jar:/data/ps_play/browser/Cookies\nfb_toolbar_size:54\nfb_furniture_size:30\nfb_font_monochrome:0\nscale:150\n')
for rel in (os.path.join(HERE, '../netsurf/browser_assets/res/Choices'), os.path.join(ROOT, 'assets/browser/res/Choices')):
    if os.path.isdir(os.path.dirname(rel)):
        io.open(rel, 'w', encoding='utf-8', newline='\n').write(CH)
print('patch_v921_a_browser_1080p: ok')
