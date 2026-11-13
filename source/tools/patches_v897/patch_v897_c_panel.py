# v8.97 (c): the web panel - PS Play logo, the new Shop (every catalog, catalog management, link actions) and a new
#  Streaming page (Stremio addons of the console: browse catalogs, search, details, seasons/episodes, sources from every
#  addon, play/download/torrent on the PS5, copy; add/remove/reorder/activate addons). Code: files/panel_v897.js.
#  - Logo: the PS Play icon (icon0.png, /icon-512.png) in the side bar, in the phone header and as the favicon.
#  - Navigation: "Streaming" after IPTV; the separator stays before Library.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
j = load('webui/app.js')
a = j.index("const CATS = ['PS5', 'PS4', 'PS3', 'PS2', 'PS1'];")
b = j.index('/* ---------- v8.96: JavaScript on the PS5', a)
j = j[:a] + io.open(os.path.join(HERE, 'files', 'panel_v897.js'), encoding='utf-8').read() + j[b:]
j = rep(j, "const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'cast', 'library', 'shop', 'settings', 'js', 'logs'];",
           "const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'stream', 'cast', 'library', 'shop', 'settings', 'js', 'logs']; // v8.97: + Streaming")
j = rep(j, "NAV.map((n, i) => (i === 6 ? '<div class=\"sep\"></div>' : '')", "NAV.map((n, i) => (n === 'library' ? '<div class=\"sep\"></div>' : '')")
j = rep(j, "function sheet(html) { $('#sheet-box').innerHTML = html;", "function sheet(html) { $('#sheet-box').onclick = null; $('#sheet-box').innerHTML = html; /* v8.97: a new sheet never keeps the old one's click handler */")
save('webui/app.js', j)
h = load('webui/index.html')
h = rep(h, '<link rel="manifest" href="/manifest.webmanifest">', '<link rel="manifest" href="/manifest.webmanifest">\n<link rel="icon" type="image/png" href="/icon-512.png"><link rel="apple-touch-icon" href="/icon-512.png"><!-- v8.97: the PS Play logo -->')
h = rep(h, '<span class="logo">P</span>', '<img class="logo" src="/icon-512.png" alt="PS Play">')
h = rep(h, '<header id="top"><h1 id="title">PS Play</h1>', '<header id="top"><img class="tlogo" src="/icon-512.png" alt=""><h1 id="title">PS Play</h1>')
save('webui/index.html', h)
css = load('webui/app.css')
css += '''
/* v8.97: logo, scrolling section tabs, shop/streaming bits */
img.logo{object-fit:cover;padding:0;background:#000}
.tlogo{width:30px;height:30px;border-radius:9px;object-fit:cover;margin-right:10px;flex:none}
#top{display:flex;align-items:center}
.seg.tabs{flex-wrap:nowrap;overflow-x:auto;max-width:100%;padding-bottom:4px;scrollbar-width:thin}
.seg.tabs .btn{white-space:nowrap;flex:none}
.item.lk .st{word-break:break-all}
.lk-res:empty{display:none}
.empty-card{text-align:left}
'''
save('webui/app.css', css)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
print('patch_v897_c_panel: ok')
