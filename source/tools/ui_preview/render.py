# Draws the primitives recorded by ./preview (the real Social C drawing code) at 2x, then scales to 1920x1080.
import json, glob, os, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

K = 2
W, H = 1920 * K, 1080 * K
FONT_FILES = {
    'regular': ('/usr/share/fonts/opentype/inter/Inter-Regular.otf', None),
    'semibold': ('/usr/share/fonts/opentype/inter/Inter-SemiBold.otf', None),
    'display': ('/root/.fonts/Montserrat.ttf', b'Medium'),
    'title': ('/root/.fonts/BebasNeue-Regular.ttf', None),
}
_fcache = {}
HUI = {}
for _ln in open('metrics_hui.txt'):
    _n, _cp, _a = _ln.split(); HUI.setdefault(_n, {})[int(_cp)] = float(_a)
def hui_adv(name, ch, size):   # the console's own advance for ch
    return HUI.get(name, HUI['regular']).get(ord(ch), 0.0) * size / 100.0
def font(name, size):
    key = (name, round(size * K))
    if key not in _fcache:
        path, var = FONT_FILES.get(name, FONT_FILES['regular'])
        f = ImageFont.truetype(path, max(1, round(size * K)))
        if var:
            try: f.set_variation_by_name(var)
            except Exception: pass
        _fcache[key] = f
    return _fcache[key]

def rgba(c):
    return tuple(int(round(max(0, min(1, v)) * 255)) for v in c)

def put(base, layer, x0, y0, clip):
    """alpha-composite layer (top-left at x0,y0 in canvas px), limited to clip (canvas px) and the canvas"""
    lx0, ly0, lx1, ly1 = x0, y0, x0 + layer.width, y0 + layer.height
    cx0, cy0, cx1, cy1 = (0, 0, W, H)
    if clip is not None:
        cx0, cy0, cx1, cy1 = clip[0] * K, clip[1] * K, (clip[0] + clip[2]) * K, (clip[1] + clip[3]) * K
    ix0, iy0, ix1, iy1 = max(lx0, cx0, 0), max(ly0, cy0, 0), min(lx1, cx1, W), min(ly1, cy1, H)
    if ix1 <= ix0 or iy1 <= iy0:
        return
    crop = layer.crop((int(ix0 - lx0), int(iy0 - ly0), int(ix1 - lx0), int(iy1 - ly0)))
    base.alpha_composite(crop, (int(ix0), int(iy0)))

def rr_layer(w, h, r, fill=None, outline=None, width=0):
    w, h = max(1, int(round(w))), max(1, int(round(h)))
    lay = Image.new('RGBA', (w + 2, h + 2), (0, 0, 0, 0))
    d = ImageDraw.Draw(lay)
    r = max(0, min(r, w / 2, h / 2))
    d.rounded_rectangle((0, 0, w - 1, h - 1), radius=r, fill=fill, outline=outline, width=int(round(width)))
    return lay

def gradient_layer(w, h, r, c1, c2, horizontal):
    w, h = max(1, int(round(w))), max(1, int(round(h)))
    a, b = rgba(c1), rgba(c2)
    grad = Image.new('RGBA', (w, h))
    px = grad.load()
    n = w if horizontal else h
    cols = []
    for i in range(n):
        t = i / max(1, n - 1)
        cols.append(tuple(int(a[k] + (b[k] - a[k]) * t) for k in range(4)))
    if horizontal:
        line = Image.new('RGBA', (w, 1)); line.putdata(cols); grad = line.resize((w, h))
    else:
        line = Image.new('RGBA', (1, h)); line.putdata(cols); grad = line.resize((w, h))
    mask = Image.new('L', (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=max(0, min(r, w / 2, h / 2)), fill=255)
    out = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    out.paste(grad, (0, 0), mask)
    return out

def draw_button(base, b, x, cy, s, clip):
    """a PS button glyph like the app's: left edge at x, centred on cy"""
    names = {1: 'cross', 2: 'circle', 3: 'square', 4: 'triangle', 5: 'L1', 6: 'R1', 7: 'L2', 8: 'R2', 9: 'options', 12: 'dpad'}
    kind = names.get(b, '?')
    S = s * K
    if kind in ('L1', 'R1', 'L2', 'R2', 'options'):
        mult = {'L1': 1.45, 'R1': 1.45, 'L2': 1.3, 'R2': 1.3, 'options': 1.05}[kind]   # glyphs.cpp button_width
        w = S * mult
        lay = rr_layer(w, S * 0.78, S * 0.22, fill=(255, 255, 255, 40))
        d = ImageDraw.Draw(lay)
        if kind == 'options':
            for k in range(3):
                yy = S * (0.25 + 0.14 * k)
                d.line((w * 0.28, yy, w * 0.72, yy), fill=(235, 238, 255, 255), width=max(2, int(S * 0.06)))
        else:
            f = font('semibold', s * 0.42)
            d.text((w / 2, S * 0.39), kind, font=f, fill=(235, 238, 255, 255), anchor='mm')
        put(base, lay, x * K, cy * K - S * 0.39, clip)
        return w / K
    lay = Image.new('RGBA', (int(S) + 2, int(S) + 2), (0, 0, 0, 0))
    d = ImageDraw.Draw(lay)
    d.ellipse((0, 0, S, S), fill=(255, 255, 255, 34))
    c = S / 2
    lw = max(2, int(S * 0.085))
    if kind == 'cross':
        d.line((S * .33, S * .33, S * .67, S * .67), fill=(159, 180, 255, 255), width=lw)
        d.line((S * .67, S * .33, S * .33, S * .67), fill=(159, 180, 255, 255), width=lw)
    elif kind == 'circle':
        d.ellipse((c - S * .2, c - S * .2, c + S * .2, c + S * .2), outline=(255, 123, 140, 255), width=lw)
    elif kind == 'square':
        d.rectangle((S * .32, S * .32, S * .68, S * .68), outline=(232, 139, 216, 255), width=lw)
    elif kind == 'triangle':
        d.polygon([(c, S * .28), (S * .72, S * .67), (S * .28, S * .67)], outline=(95, 224, 192, 255), width=lw)
    elif kind == 'dpad':
        t = S * .14
        d.rectangle((c - t, S * .22, c + t, S * .78), fill=(230, 230, 240, 255))
        d.rectangle((S * .22, c - t, S * .78, c + t), fill=(230, 230, 240, 255))
    put(base, lay, x * K, cy * K - S / 2, clip)
    return s

def render(path, out):
    base = Image.new('RGBA', (W, H), (0, 0, 0, 255))
    for ln in open(path):
        p = json.loads(ln)
        t = p['t']
        clip = p.get('clip')
        if t == 'bg':
            base.alpha_composite(Image.open(p['img']).convert('RGBA').resize((W, H)))
            continue
        if t in ('rr', 'br', 'gv', 'gh'):
            x, y, w, h, r = p['x'] * K, p['y'] * K, p['w'] * K, p['h'] * K, p['r'] * K
            if w <= 0 or h <= 0: continue
            if t == 'rr':
                lay = rr_layer(w, h, r, fill=rgba(p['c']))
            elif t == 'br':
                fill = rgba(p['c']) if p['c'][3] > 0 else None
                lay = rr_layer(w, h, r, fill=fill, outline=rgba(p['bc']), width=max(1, p['bw'] * K))
            else:
                lay = gradient_layer(w, h, r, p['c'], p['c2'], t == 'gh')
            put(base, lay, x, y, clip)
        elif t in ('glow', 'shadow'):
            x, y, w, h, r, sp = p['x'] * K, p['y'] * K, p['w'] * K, p['h'] * K, p['r'] * K, p['sp'] * K
            pad = int(sp * 1.2) + 4
            lay = Image.new('RGBA', (int(w) + 2 * pad, int(h) + 2 * pad), (0, 0, 0, 0))
            d = ImageDraw.Draw(lay)
            c = rgba(p['c'])
            off = sp * 0.25 if t == 'shadow' else 0
            d.rounded_rectangle((pad, pad + off, pad + w, pad + h + off), radius=max(0, min(r, w / 2, h / 2)), fill=c)
            lay = lay.filter(ImageFilter.GaussianBlur(max(1, sp / 2.2)))
            put(base, lay, x - pad, y - pad, clip)
        elif t == 'circle':
            cx, cy, rad = p['cx'] * K, p['cy'] * K, p['rad'] * K
            sz = int(rad * 2) + 3
            lay = Image.new('RGBA', (sz, sz), (0, 0, 0, 0))
            ImageDraw.Draw(lay).ellipse((1, 1, 1 + rad * 2, 1 + rad * 2), fill=rgba(p['c']))
            put(base, lay, cx - rad - 1, cy - rad - 1, clip)
        elif t == 'poly':
            pts = [v * K for v in p['p']]
            xs, ys = pts[0::2], pts[1::2]
            x0, y0 = min(xs) - 2, min(ys) - 2
            lay = Image.new('RGBA', (int(max(xs) - x0) + 4, int(max(ys) - y0) + 4), (0, 0, 0, 0))
            ImageDraw.Draw(lay).polygon([(xs[i] - x0, ys[i] - y0) for i in range(len(xs))], fill=rgba(p['c']))
            put(base, lay, x0, y0, clip)
        elif t == 'line':
            x1, y1, x2, y2 = [v * K for v in p['p']]
            lw = max(1, p['lw'] * K)
            x0, y0 = min(x1, x2) - lw, min(y1, y2) - lw
            lay = Image.new('RGBA', (int(abs(x2 - x1) + 2 * lw) + 2, int(abs(y2 - y1) + 2 * lw) + 2), (0, 0, 0, 0))
            ImageDraw.Draw(lay).line((x1 - x0, y1 - y0, x2 - x0, y2 - y0), fill=rgba(p['c']), width=int(round(lw)))
            put(base, lay, x0, y0, clip)
        elif t == 'text':
            s = p['str']
            if not s: continue
            f = font(p['f'], p['s'])
            anchor = {0: 'ls', 1: 'ms', 2: 'rs'}[p['al']]
            x, y = p['x'] * K, p['y'] * K
            tr = p['tr'] * K
            # every letter where the CONSOLE puts it (its .huifont advances), the shapes from the TTF
            advs = [hui_adv(p['f'], ch, p['s']) * K for ch in s]
            total = sum(advs) + tr * (len(s) - 1)
            pen = x if p['al'] == 0 else x - total / 2 if p['al'] == 1 else x - total
            for ch, a in zip(s, advs):
                if ch != ' ':
                    l, tp, r_, b_ = f.getbbox(ch, anchor='ls', features=['-kern'])
                    lay = Image.new('RGBA', (int(r_ - l) + 4, int(b_ - tp) + 4), (0, 0, 0, 0))
                    ImageDraw.Draw(lay).text((2 - l, 2 - tp), ch, font=f, fill=rgba(p['c']), anchor='ls', features=['-kern'])
                    put(base, lay, pen + l - 2, y + tp - 2, clip)
                pen += a + tr
        elif t == 'miss':
            # a character the console's font lacks ('?' on screen): marked red
            x, y, sz = p['x'] * K, p['y'] * K, p['s'] * K
            ImageDraw.Draw(base).rectangle((x - 4, y - sz * 0.9, x + sz * 0.6, y + 6), outline=(255, 40, 40, 255), width=6)
        elif t == 'btn':
            draw_button(base, p['b'], p['x'], p['cy'], p['s'], clip)
        elif t == 'hints':
            # the app's hint bar: glyphs and labels along the bottom
            x = 96
            for b, second, label in p['items']:
                w = draw_button(base, b, x, 1036, 34, None)
                x += w + 6
                if second:
                    w = draw_button(base, second, x, 1036, 34, None)
                    x += w + 6
                f = font('regular', 22)
                ImageDraw.Draw(base).text((x * K + 6, 1036 * K), label, font=f, fill=(255, 255, 255, 190), anchor='lm')
                x += f.getlength(label) / K + 44
    base.convert('RGB').resize((1920, 1080), Image.LANCZOS).save(out)

if __name__ == '__main__':
    os.makedirs('png', exist_ok=True)
    for path in sorted(glob.glob('scenes/*.jsonl')):
        name = os.path.basename(path)[:-6]
        render(path, f'png/{name}.png')
        print('rendered', name)
