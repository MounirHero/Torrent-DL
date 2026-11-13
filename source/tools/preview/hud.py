# Preview of Settings > System > Console control panel (b47): the same coordinates, colours and order as cpl_draw()
import math
from PIL import Image, ImageDraw, ImageFont, ImageFilter
S = 2
W, H = 1920, 1080
img = Image.new('RGBA', (W*S, H*S), (0, 0, 0, 255))
def hexc(h, a=1.0): return ((h >> 16) & 255, (h >> 8) & 255, h & 255, int(255*max(0, min(1, a))))
CY, AMB, RED, GRN, WH = 0x5ce1ff, 0xffb547, 0xff4d5e, 0x3ddc84, 0xffffff
def comp(layer, x0, y0):
    img.alpha_composite(layer, (int(x0), int(y0)))
def shape(bbox, fn, blur=0):
    x0, y0, x1, y1 = [int(v*S) for v in bbox]
    pad = int(blur*S*2)+2
    x0 -= pad; y0 -= pad; x1 += pad; y1 += pad
    x0c, y0c = max(0, x0), max(0, y0)
    w, h = max(1, x1-x0), max(1, y1-y0)
    L = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(L)
    fn(d, lambda x, y: ((x*S)-x0, (y*S)-y0))
    if blur: L = L.filter(ImageFilter.GaussianBlur(blur*S))
    img.alpha_composite(L.crop((x0c-x0, y0c-y0, w, h)), (x0c, y0c))
def rrect(x, y, w, h, r, c):
    shape((x, y, x+w, y+h), lambda d, t: d.rounded_rectangle([t(x, y), t(x+w, y+h)], radius=r*S, fill=c))
def grad_v(x, y, w, h, c0, c1):
    L = Image.new('RGBA', (int(w*S), int(h*S)))
    d = ImageDraw.Draw(L)
    for i in range(int(h*S)):
        f = i/max(1, h*S-1)
        d.line([(0, i), (w*S, i)], fill=tuple(int(c0[k]+(c1[k]-c0[k])*f) for k in range(4)))
    img.alpha_composite(L, (int(x*S), int(y*S)))
def grad_h(x, y, w, h, c0, c1):
    L = Image.new('RGBA', (int(w*S), max(1, int(h*S))))
    d = ImageDraw.Draw(L)
    for i in range(int(w*S)):
        f = i/max(1, w*S-1)
        d.line([(i, 0), (i, h*S)], fill=tuple(int(c0[k]+(c1[k]-c0[k])*f) for k in range(4)))
    img.alpha_composite(L, (int(x*S), int(y*S)))
def chamfer_pts(x, y, w, h, c):
    return [(x+c, y), (x+w-c, y), (x+w, y+c), (x+w, y+h-c), (x+w-c, y+h), (x+c, y+h), (x, y+h-c), (x, y+c)]
def chamfer(x, y, w, h, cut, fill, border=0, bc=None):
    def f(d, t):
        d.polygon([t(*p) for p in chamfer_pts(x, y, w, h, cut)], fill=fill)
        if border and bc:
            pts = [t(*p) for p in chamfer_pts(x+border/2, y+border/2, w-border, h-border, cut)]
            d.line(pts+[pts[0]], fill=bc, width=max(1, int(border*S)), joint='curve')
    shape((x, y, x+w, y+h), f)
def glow(x, y, w, h, spread, c):
    shape((x-spread, y-spread, x+w+spread, y+h+spread), lambda d, t: d.rectangle([t(x, y), t(x+w, y+h)], fill=c), blur=spread/2)
def circle(cx, cy, r, c):
    shape((cx-r, cy-r, cx+r, cy+r), lambda d, t: d.ellipse([t(cx-r, cy-r), t(cx+r, cy+r)], fill=c))
def ring(cx, cy, r, th, c):
    shape((cx-r-th, cy-r-th, cx+r+th, cy+r+th), lambda d, t: d.ellipse([t(cx-r-th/2, cy-r-th/2), t(cx+r+th/2, cy+r+th/2)], outline=c, width=max(1, int(th*S))))
def arc(cx, cy, r, th, start, sweep, c):
    a0 = math.degrees(start)-90; a1 = math.degrees(start+sweep)-90
    shape((cx-r, cy-r, cx+r, cy+r), lambda d, t: d.arc([t(cx-r, cy-r), t(cx+r, cy+r)], a0, a1, fill=c, width=max(1, int(th*S))))
def line(x1, y1, x2, y2, th, c):
    shape((min(x1, x2)-th, min(y1, y2)-th, max(x1, x2)+th, max(y1, y2)+th), lambda d, t: d.line([t(x1, y1), t(x2, y2)], fill=c, width=max(1, int(th*S))))
FD = '/usr/share/fonts/opentype/inter/'
_fc = {}
def font(kind, size):
    k = (kind, size)
    if k not in _fc:
        if kind == 'display':
            f = ImageFont.truetype('/tmp/Montserrat.ttf', int(size*S))
            try: f.set_variation_by_name('Medium')
            except Exception: pass
        elif kind == 'semibold': f = ImageFont.truetype(FD+'Inter-SemiBold.otf', int(size*S))
        elif kind == 'mono': f = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf', int(size*S))
        else: f = ImageFont.truetype(FD+'Inter-Regular.otf', int(size*S))
        _fc[k] = f
    return _fc[k]
D = ImageDraw.Draw(img)
def measure(kind, s, size, track=0):
    f = font(kind, size)
    return (sum(f.getlength(ch) for ch in s)/S + track*len(s)) if track else f.getlength(s)/S
def text(kind, s, x, y, size, c, align='l', track=0):
    w = measure(kind, s, size, track)
    sx = x if align == 'l' else x-w/2 if align == 'c' else x-w
    f = font(kind, size)
    L = Image.new('RGBA', img.size, (0, 0, 0, 0)) if False else None
    d = ImageDraw.Draw(img)
    if track:
        cx = sx
        for ch in s:
            tmp(f, ch, cx, y, c); cx += f.getlength(ch)/S + track
    else: tmp(f, s, sx, y, c)
    return w
def tmp(f, s, x, y, c):
    bb = f.getbbox(s, anchor='ls')
    w, h = bb[2]-bb[0]+4, bb[3]-bb[1]+4
    if w <= 0 or h <= 0: return
    L = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(L).text((-bb[0]+2, -bb[1]+2), s, font=f, fill=c, anchor='ls')
    X, Y = int(x*S)+bb[0]-2, int(y*S)+bb[1]-2
    if X < 0 or Y < 0: return
    img.alpha_composite(L, (X, Y))
def fit(kind, s, size, w):
    if measure(kind, s, size) <= w: return s
    while s and measure(kind, s+'\u2026', size) > w: s = s[:-1]
    return s+'\u2026'
