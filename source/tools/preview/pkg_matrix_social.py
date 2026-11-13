# PKG Matrix in the style of the Social / Android Link pages (style B): tabs on top with L1/R1, a full-screen hero for the
# chosen item, pill buttons, a glass panel, the row of cards at the bottom. Output: docs/design/pkg_matrix_social.png
exec(open('/tmp/hud.py').read())
from PIL import Image, ImageFilter
import math
WH = 0xffffff
def fontx(kind, size, var=None):
    k = (kind, size, var)
    if k not in _fc:
        if kind == 'light':
            f = ImageFont.truetype('/tmp/Montserrat.ttf', int(size*S)); f.set_variation_by_name('Light')
        else: return font(kind, size)
        _fc[k] = f
    return _fc[k]
_orig_font = font
def font(kind, size):
    if kind == 'light': return fontx('light', size)
    return _orig_font(kind, size)
tiles = [('youtube', 'YouTube', 0xff3d5a, 'Media & tools', ''), ('iptv', 'IPTV', 0x3d7bff, 'Media & tools', ''),
         ('music', 'Music', 0x8e5cff, 'background service', 'completed'), ('files', 'File Manager', 0x22b8a8, 'Media & tools', ''),
         ('emulators', 'Emulators', 0xff9f1c, 'Games', 'completed'), ('android', 'Android Link', 0x2fbf71, 'Media & tools', ''),
         ('torrent', 'Torrent', 0x5c6bc0, 'background service', '')]
sel = 0
ic_dir = '/home/claude/src46/assets/sysicons/glitch/'
col = tiles[sel][2]
# ---- the hero backdrop: deep base, the tile's colour from the right, its icon huge and blurred behind
grad_v(0, 0, 1920, 1080, hexc(0x0b0d16), hexc(0x05060b))
big = Image.open(ic_dir + tiles[sel][0] + '.png').convert('RGBA').resize((1100*S, 1100*S), Image.LANCZOS).filter(ImageFilter.GaussianBlur(26*S))
# the icons have a black square behind the symbol: light = alpha, so only the glowing symbol spills into the hero
from PIL import ImageChops
r_, g_, b_, a0_ = big.split(); lum = ImageChops.lighter(ImageChops.lighter(r_, g_), b_)
big.putalpha(ImageChops.multiply(lum, a0_).point(lambda v: int(v*0.6)))
img.alpha_composite(big, (int(900*S), int(-180*S)))
shape((700, -200, 2300, 1000), lambda d, t: d.ellipse([t(1000, -150), t(2250, 950)], fill=hexc(col, 0.22)), blur=160)
grad_h(0, 0, 1300, 1080, hexc(0x06070d, 0.96), hexc(0x06070d, 0.0))
grad_v(0, 640, 1920, 440, hexc(0x06070d, 0.0), hexc(0x06070d, 0.92))
# ---- top bar: brand, the three tabs (L1/R1), the forge's state
w1 = text('semibold', 'PS PLAY', 96, 86, 30, hexc(WH), 'l', 2)
text('regular', 'PKG MATRIX', 96 + w1 + 12, 86, 30, hexc(WH, 0.9), 'l', 2)
tx = 520
for i, t in enumerate(['Storage', 'PS Play tiles', 'Completed']):
    on = i == 1
    w = text('semibold' if on else 'regular', t, tx, 80, 28, hexc(WH, 1 if on else 0.6))
    if on: rrect(tx, 94, w, 4, 2, hexc(WH))
    tx += w + 44
pill_t = 'Forge  47%'
pw_ = measure('semibold', pill_t, 22) + 64
rrect(1824 - pw_, 56, pw_, 40, 20, hexc(0x000000, 0.45)); 
rrect(1824 - pw_, 56, pw_*0.47, 40, 20, hexc(0xffb547, 0.30))
circle(1824 - pw_ + 26, 76, 6, hexc(0xffb547))
text('semibold', pill_t, 1824 - pw_ + 42, 83, 20, hexc(WH, 0.95))
# b47: the kstuff and ShadowMount that are active (hv_draw): green = active, amber = found not running, grey = not found
px_ = 1824
for t_, c_ in [('ShadowMountPlus v1.4  \u00b7  running', 0x3ddc84), ('kstuff v1.6  \u00b7  active', 0x3ddc84)]:
    w_ = measure('semibold', t_, 19) + 58
    rrect(px_ - w_, 104, w_, 36, 18, hexc(0x000000, 0.45))
    shape((px_ - w_, 104, px_, 140), lambda d, t, x0=px_ - w_, x1=px_, c_=c_: d.rounded_rectangle([t(x0, 104), t(x1, 140)], radius=18*S, outline=hexc(c_, 0.55), width=int(1.5*S)))
    circle(px_ - w_ + 22, 122, 6, hexc(c_))
    text('semibold', t_, px_ - w_ + 38, 129, 18, hexc(WH, 0.92))
    px_ -= w_ + 12
# ---- hero, left: kicker, title, facts, buttons
text('semibold', 'PS PLAY TILE  \u00b7  MEDIA & TOOLS', 98, 228, 22, hexc(0xff8fa3), 'l', 2)
text('light', 'YouTube', 90, 338, 96, hexc(WH))
fx = 98
for k, (txt, c) in enumerate([('PPTL00101', WH), ('\u25cf free', 0x3ddc84), ('Glitch icon', WH), ('~204 MB', WH)]):
    w = text('mono' if k == 0 else 'regular', txt, fx, 404, 24, hexc(c, 0.9 if c != WH else 0.75))
    fx += w + 18
    if k < 3: text('regular', '\u00b7', fx - 9, 404, 24, hexc(WH, 0.4), 'c')
text('regular', 'Becomes an app of its own with its Title ID: it opens straight into YouTube,', 98, 452, 22, hexc(WH, 0.62))
text('regular', 'with PS Play\u2019s data and accounts, and the helper for its permissions.', 98, 482, 22, hexc(WH, 0.62))
bx = 98
for k, (lbl, prim) in enumerate([('Create app (.ffpkg)', True), ('Create folder', False), ('\u00b7\u00b7\u00b7', False)]):
    w = measure('semibold', lbl, 26) + 64 if k < 2 else 108
    if prim: glow(bx, 524, w, 64, 16, hexc(WH, 0.18))
    rrect(bx, 524, w, 64, 32, hexc(WH) if prim else hexc(WH, 0.12))
    if not prim: shape((bx, 524, bx+w, 588), lambda d, t, bx=bx, w=w: d.rounded_rectangle([t(bx, 524), t(bx+w, 588)], radius=32*S, outline=hexc(WH, 0.3), width=2*S))
    text('semibold', lbl, bx + w/2, 566, 26, hexc(0x111318) if prim else hexc(WH, 0.92), 'c')
    bx += w + 16
# ---- glass panel, right: the helper guard + the forge
gx, gy, gw, gh = 1100, 156, 724, 448
rrect(gx, gy, gw, gh, 28, hexc(0x14161f, 0.62))
shape((gx, gy, gx+gw, gy+gh), lambda d, t: d.rounded_rectangle([t(gx, gy), t(gx+gw, gy+gh)], radius=28*S, outline=hexc(WH, 0.12), width=2*S))
text('semibold', 'PERMISSIONS  \u00b7  HELPER', gx + 36, gy + 52, 18, hexc(WH, 0.55), 'l', 2)
rowsg = [(0x3ddc84, 'PSPlay-Helper.elf included', 'SHA-256 9f3c\u2026e21a  \u00b7  110 KB'),
         (0x5ce1ff, 'Already running, same ELF: not sent again', 'started by PS Play  \u00b7  PID 1207'),
         (0x3ddc84, '/data, USB, network and memory', 'requested for the new app\u2019s PID')]
for k, (c, a_, b_) in enumerate(rowsg):
    y = gy + 102 + k*64
    circle(gx + 50, y - 7, 16, hexc(c, 0.18)); circle(gx + 50, y - 7, 7, hexc(c))
    text('semibold', a_, gx + 82, y, 22, hexc(WH, 0.95))
    text('regular', b_, gx + 82, y + 26, 17, hexc(WH, 0.5))
rrect(gx + 36, gy + 300, gw - 72, 1, 0, hexc(WH, 0.10))
text('semibold', 'FORGE', gx + 36, gy + 340, 18, hexc(WH, 0.55), 'l', 2)
text('mono', '47%  \u00b7  38 MB/s  \u00b7  0:03', gx + gw - 36, gy + 340, 17, hexc(WH, 0.6), 'r')
text('regular', 'Emulators  \u2192  PPTL00105.ffpkg   (96 / 204 MB)', gx + 36, gy + 372, 20, hexc(WH, 0.9))
rrect(gx + 36, gy + 388, gw - 72, 8, 4, hexc(WH, 0.12)); rrect(gx + 36, gy + 388, (gw - 72)*0.47, 8, 4, hexc(0xffb547))
text('regular', 'Copy \u2713   \u00b7   UFS2 \u2026   \u00b7   Verify   \u00b7   Mount', gx + 36, gy + 420, 16, hexc(WH, 0.5))
# ---- the row of tiles
text('semibold', 'PS Play tiles', 96, 798, 26, hexc(WH, 0.9))
text('regular', '21 tiles  \u00b7  2 apps completed', 286, 798, 20, hexc(WH, 0.45))
# hints over the row, right (the app's glyphs)
ib = '/home/claude/src46/assets/sysicons/buttons/'
hx = 1836
hint = [('cross', 'Create'), ('square', 'Search'), ('options', 'Options'), ('circle', 'Exit')]
items = []
for ic, lb in hint:
    im = Image.open(ib + ic + '.png').convert('RGBA'); h_ = 32*S; w_ = int(im.width*h_/im.height)
    items.append((im.resize((w_, h_), Image.LANCZOS), lb, w_/S + 10 + measure('regular', lb, 22)))
tot = sum(w for _, _, w in items) + 36*(len(items)-1)
x = hx - tot
for im, lb, w in items:
    img.alpha_composite(im, (int(x*S), int(774*S)))
    text('regular', lb, x + im.width/S + 10, 798, 22, hexc(WH, 0.65))
    x += w + 36
cw, ch, gap = 300, 190, 26
x = 96
for i, (ic, nm, c, sub, badge) in enumerate(tiles):
    on = i == sel
    sc = 1.1 if on else 1.0
    w, h = cw*sc, ch*sc
    y = 830 - (h - ch)/2 if on else 830
    if on: glow(x, y, w, h, 22, hexc(WH, 0.14))
    grad_v(x, y, w, h, hexc(c, 0.95), hexc(c, 0.55)) if False else None
    shape((x, y, x+w, y+h), lambda d, t, x=x, y=y, w=w, h=h, c=c: d.rounded_rectangle([t(x, y), t(x+w, y+h)], radius=22*S, fill=hexc(c, 0.85)))
    shape((x, y, x+w, y+h), lambda d, t, x=x, y=y, w=w, h=h: d.rounded_rectangle([t(x, y+h*0.45), t(x+w, y+h)], radius=22*S, fill=hexc(0x000000, 0.28)))
    im = Image.open(ic_dir + ic + '.png').convert('RGBA').resize((int(92*sc*S), int(92*sc*S)), Image.LANCZOS)
    m = Image.new('L', im.size, 0); ImageDraw.Draw(m).rounded_rectangle([0, 0, im.size[0], im.size[1]], radius=int(18*S), fill=255)
    im.putalpha(Image.composite(im.split()[3], m, m))
    img.alpha_composite(im, (int((x + 22*sc)*S), int((y + 20*sc)*S)))
    text('semibold', nm, x + 22*sc, y + h - 46*sc, 24*sc, hexc(WH))
    text('regular', sub, x + 22*sc, y + h - 20*sc, 15*sc, hexc(WH, 0.75))
    if badge:
        bw = measure('semibold', badge, 15) + 26
        rrect(x + w - bw - 14, y + 14, bw, 30, 15, hexc(0x000000, 0.45))
        text('semibold', badge, x + w - bw/2 - 14, y + 35, 15, hexc(WH), 'c')
    if on: shape((x-4, y-4, x+w+4, y+h+4), lambda d, t, x=x, y=y, w=w, h=h: d.rounded_rectangle([t(x-4, y-4), t(x+w+4, y+h+4)], radius=26*S, outline=hexc(WH), width=4*S))
    x += w + gap
img.resize((W, H), Image.LANCZOS).convert('RGB').save('/home/claude/src46/docs/design/pkg_matrix_social.png')
print('ok')
