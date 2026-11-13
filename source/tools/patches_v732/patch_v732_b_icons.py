# v7.32: icone al posto giusto + varianti monocromatiche per il tema icone
# Segnalazione: tile IPTV con l'icona dello streaming, tile Streaming con il logo di Nuvio,
# file payload .elf con il logo di Xtream Codes, icona IPTV inutilizzata.
#  - iptv.jpg = nuova icona (TV con play) fornita dall'utente
#  - streaming.jpg = triangolo rosso (prima in iptv.jpg)
#  - svc_nuvio.jpg = logo Nuvio (prima in streaming.jpg); svc_xtream.jpg = logo Xtream (prima in
#    payloadfile.jpg); svc_stremio.jpg = icona dello streaming (non e' il logo di Stremio)
#  - payloadfile.jpg = chip dei payload
#  - assets/icons/mono/*.jpg: tratti bianchi su nero di ogni icona, colorati dall'app secondo il
#    tema icone scelto in Personalizzazione
#  - gen_embedded_assets.py include anche assets/icons/mono
import io, os
from PIL import Image
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'icons_src')
ICONS = os.path.join(ROOT, 'assets/icons')

def square(im, size=256):
    im = im.convert('RGB')
    w, h = im.size
    s = min(w, h)
    im = im.crop(((w - s) // 2, (h - s) // 2, (w - s) // 2 + s, (h - s) // 2 + s))
    return im.resize((size, size), Image.LANCZOS)

def put(name, im):
    square(im).save(os.path.join(ICONS, name + '.jpg'), 'JPEG', quality=90, optimize=True)

put('iptv', Image.open(os.path.join(SRC, 'iptv_tv.jpg')))
put('streaming', Image.open(os.path.join(SRC, 'red_play.jpg')))
put('svc_stremio', Image.open(os.path.join(SRC, 'red_play.jpg')))
put('svc_nuvio', Image.open(os.path.join(SRC, 'nuvio.jpg')))
put('svc_xtream', Image.open(os.path.join(SRC, 'xtream.jpg')))
put('payloadfile', Image.open(os.path.join(SRC, 'chip.jpg')))

# varianti monocromatiche: luminosita' del tratto (canale massimo), sfondo nero, tratti bianchi
mono = os.path.join(ICONS, 'mono')
os.makedirs(mono, exist_ok=True)
for fn in sorted(os.listdir(ICONS)):
    if not fn.endswith('.jpg'):
        continue
    im = Image.open(os.path.join(ICONS, fn)).convert('RGB')
    px = im.load()
    w, h = im.size
    # sfondo = colore degli angoli (alcune icone hanno fondo bianco)
    corners = [px[2, 2], px[w - 3, 2], px[2, h - 3], px[w - 3, h - 3]]
    bg = tuple(sorted(c[k] for c in corners)[1] for k in range(3))
    vals = []
    out = Image.new('L', (w, h))
    op = out.load()
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            d = max(abs(r - bg[0]), abs(g - bg[1]), abs(b - bg[2]))
            op[x, y] = d
            vals.append(d)
    vals.sort()
    hi = max(vals[int(len(vals) * 0.98)], 40)
    lo = max(12, int(hi * 0.2))  # fondi quasi neri (riquadri scuri) -> nero
    out = out.point(lambda v: 0 if v <= lo else min(255, int((v - lo) * 255 / (hi - lo))))
    out.convert('RGB').save(os.path.join(mono, fn), 'JPEG', quality=90, optimize=True)

g = io.open(os.path.join(ROOT, 'tools/gen_embedded_assets.py'), encoding='utf-8').read()
old = "files = sorted(glob.glob(os.path.join(root, 'assets/icons/*.jpg'))) + \\\n"
if 'assets/icons/mono/' not in g:
    assert g.count(old) == 1
    g = g.replace(old, old + "        sorted(glob.glob(os.path.join(root, 'assets/icons/mono/*.jpg'))) + \\\n")
    io.open(os.path.join(ROOT, 'tools/gen_embedded_assets.py'), 'w', encoding='utf-8').write(g)
print('patch_v732_b_icons: ok')

# asset incorporati nell'eseguibile (icone nuove + varianti mono)
import subprocess, sys
subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT])
