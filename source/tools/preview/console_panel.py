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
# ---------------- sample data (a console with a few payloads) ----------------
tm = 1.3
temp = 58
hist = [52+4*math.sin(i/9.0)+2*math.sin(i/3.1)+(i/90.0)*3 for i in range(90)]
cpu, mem, budget = 14, 412, 5222
ip, speed = '192.168.1.47', '1.2 MB/s'
net, loader, shadow = True, True, True
drives = [('Internal', 312*2**30, 825*2**30), ('USB 1', int(1.42*2**40), int(1.82*2**40)), ('USB 2', 18*2**30, 238*2**30)]
procs = [('elfldr.elf', 912, 1, 'loader'), ('etaHEN.bin', 915, 1, 'loader'), ('ppd', 1204, 912, 'svc'), ('bckscan', 1207, 912, 'svc'),
         ('ftpsrv.elf', 1318, 912, 'elf'), ('kstuff.elf', 1322, 915, 'elf'), ('websrv.elf', 1340, 912, 'elf')]
sel, confirm = 5, 1322
note = ('Square again: TERMINATE kstuff.elf and its children', False)
fw, ver, boot, sess = '4.03', 'v1.005 RC build 47', '2h 14m', '18m 42s'
# ---------------- cpl_draw ----------------
grad_v(0, 0, 1920, 1080, hexc(0x08162e), hexc(0x02050b))
for x in range(60, 1920, 60): rrect(x, 0, 1, 1080, 0, hexc(CY, 0.025))
for y in range(60, 1080, 60): rrect(0, y, 1920, 1, 0, hexc(CY, 0.025))
s = 0x9e3779b9
def rnd():
    global s
    s = (s*1664525+1013904223) & 0xffffffff
    return (s >> 8)/16777216.0
for i in range(140):
    x, y, r, ph = rnd()*1920, rnd()*1080, 0.6+rnd()*1.4, rnd()*6.28
    circle(x, y, r, hexc(WH, 0.18+0.22*(0.5+0.5*math.sin(tm*0.8+ph))))
chamfer(40, 40, 1840, 940, 30, (0, 0, 0, 0), 1.5, hexc(CY, 0.22))
for c in range(4):
    x = 1868 if c % 2 else 52; y = 968 if c//2 else 52; dx = -1 if c % 2 else 1; dy = -1 if c//2 else 1
    line(x+dx*22, y, x+dx*78, y, 3, hexc(CY, 0.7)); line(x, y+dy*22, x, y+dy*78, 3, hexc(CY, 0.7))
lvl = 0 if temp < 0 else 3 if temp >= 85 else 2 if temp >= 75 else 1
lc = {3: RED, 2: AMB, 1: GRN}.get(lvl, WH)
hw = text('semibold', 'PS PLAY', 84, 104, 22, hexc(CY), 'l', 4)
text('display', 'CONSOLE CONTROL', 84+hw+22, 106, 36, hexc(WH), 'l', 2)
text('regular', 'Settings  >  System  >  Console', 86, 134, 17, hexc(WH, 0.45), 'l', 1)
cw = text('mono', '21:47:09', 1836, 106, 30, hexc(WH, 0.92), 'r')
st = 'ALL SYSTEMS NOMINAL'
sw = measure('semibold', st, 15) + 2*len(st) + 66
sx, sy, sww, shh = 1836-cw-28-sw, 78, sw, 38
chamfer(sx, sy, sww, shh, 10, hexc(lc, 0.10), 1.5, hexc(lc, 0.7))
circle(sx+24, sy+shh/2, 10, hexc(lc, 0.25*0.8)); circle(sx+24, sy+shh/2, 5, hexc(lc))
text('semibold', st, sx+44, sy+shh/2+6, 15, hexc(lc), 'l', 2)
rrect(80, 150, 1760, 1, 0, hexc(CY, 0.22))
scx = 80 + (tm*260) % (1760-180) + 600
grad_h(scx, 149, 180, 3, hexc(CY, 0), hexc(CY, 0.9))
def panel(x, y, w, h, title, tag):
    chamfer(x, y, w, h, 22, hexc(0x07101f, 0.92), 1.5, hexc(CY, 0.28))
    line(x+w-22, y+1, x+w-1, y+22, 3, hexc(CY, 0.8))
    text('semibold', title, x+28, y+44, 17, hexc(CY, 0.9), 'l', 3)
    rrect(x+28, y+56, 46, 3, 1.5, hexc(CY))
    if tag: text('mono', tag, x+w-30, y+44, 15, hexc(WH, 0.45), 'r')
def segbar(x, y, w, h, frac, c, n):
    gap = 4; sw_ = (w-gap*(n-1))/n; on = round(max(0, min(1, frac))*n)
    for i in range(n):
        rrect(x+i*(sw_+gap), y, sw_, h, 1.5, hexc(c, 0.55+0.45*i/max(1, n-1)) if i < on else hexc(WH, 0.07))
def led(x, y, c, lit):
    circle(x, y, 11, hexc(c, 0.22 if lit else 0)); circle(x, y, 6, hexc(c) if lit else hexc(WH, 0.15))
# thermal core
panel(80, 172, 540, 548, 'THERMAL CORE  \u00b7  APU', 'TEMP-01')
cx, cy, R, a0, sweep = 350, 432, 168, 3.92699, 4.71239
frac = max(0, min(1, (temp-20)/80))
arc(cx, cy, R+24, 2, a0, sweep, hexc(CY, 0.25))
for k in range(9):
    a = a0+sweep*k/8; sx_, sy_ = math.sin(a), -math.cos(a)
    line(cx+sx_*(R+6), cy+sy_*(R+6), cx+sx_*(R+18), cy+sy_*(R+18), 2, hexc(CY, 0.55))
    text('mono', str(20+k*10), cx+sx_*(R+40), cy+sy_*(R+40)+6, 15, hexc(WH, 0.45), 'c')
nseg = 48; seg = sweep/nseg; on = round(frac*nseg)
vc = RED if frac > 0.8 else AMB if frac > 0.6 else CY
if on: arc(cx, cy, R+8, 42, a0, seg*on, hexc(vc, 0.10))
for i in range(nseg):
    p = i/(nseg-1); c = RED if p > 0.8 else AMB if p > 0.6 else CY
    arc(cx, cy, R, 26, a0+i*seg+seg*0.12, seg*0.76, hexc(c) if i < on else hexc(WH, 0.07))
circle(cx, cy, R-44, hexc(0x040a15)); ring(cx, cy, R-44, 1.5, hexc(CY, 0.3))
for i in range(24): arc(cx, cy, R-54, 2, i*0.2618+tm*0.3, 0.13, hexc(CY, 0.35))
vw = text('display', str(temp), cx-8, cy+26, 92, hexc(WH), 'c')
text('semibold', '\u00b0C', cx-8+vw/2+4, cy-12, 30, hexc(vc))
text('semibold', 'APU', cx, cy+66, 15, hexc(WH, 0.55), 'c', 6)
gx, gy, gw, gh = 112, 618, 476, 78
rrect(gx, gy, gw, gh, 6, hexc(0x02060d, 0.9))
for k in range(1, 4): rrect(gx, gy+gh*k/4, gw, 1, 0, hexc(WH, 0.05))
text('mono', '90 s', gx+8, gy-8, 14, hexc(WH, 0.4))
lo, hi = min(hist)-2, max(hist)+2
pts = [(gx+gw-(89-i)*(gw/89), gy+gh-(hist[i]-lo)/(hi-lo)*gh) for i in range(90)]
for a, b in zip(pts, pts[1:]): line(a[0], a[1], b[0], b[1], 2, hexc(CY))
circle(pts[-1][0], pts[-1][1], 4, hexc(CY))
text('mono', 'min %.0f  max %.0f' % (lo+2, hi-2), gx+gw-8, gy-8, 14, hexc(WH, 0.4), 'r')
# system
panel(80, 740, 540, 210, 'SYSTEM', 'SYS-02')
for i, (k, v) in enumerate([('Firmware', fw), ('PS Play', ver), ('Console on for', boot), ('PS Play session', sess)]):
    y = 740+98+i*30
    text('regular', k, 112, y, 19, hexc(WH, 0.55)); text('mono', v, 588, y, 19, hexc(WH, 0.92), 'r')
# modules
panel(650, 172, 620, 778, 'ACTIVE MODULES', '%d RUNNING' % len(procs))
for i, (nm, pid, ppid, kind) in enumerate(procs[:7]):
    y = 172+82+i*84; rx, rw, rh = 674, 572, 72
    on_ = i == sel; conf = pid == confirm
    tc = AMB if kind == 'loader' else CY if kind == 'svc' else GRN
    if conf: glow(rx, y, rw, rh, 18, hexc(RED, 0.25)); chamfer(rx, y, rw, rh, 14, hexc(RED, 0.14), 2, hexc(RED))
    elif on_: glow(rx, y, rw, rh, 18, hexc(CY, 0.18)); chamfer(rx, y, rw, rh, 14, hexc(CY, 0.12), 2, hexc(CY))
    else: chamfer(rx, y, rw, rh, 14, hexc(WH, 0.035), 1, hexc(WH, 0.08))
    pulse = 0.6+0.4*math.sin(tm*3+i)
    circle(rx+32, y+rh/2, 16, hexc(tc, 0.2*pulse)); circle(rx+32, y+rh/2, 8, hexc(tc))
    text('semibold', fit('semibold', nm, 25, 300), rx+62, y+32, 25, hexc(WH))
    text('mono', 'PID %d  \u00b7  PPID %d' % (pid, ppid), rx+62, y+58, 16, hexc(WH, 0.5))
    tag = 'SQUARE = KILL' if conf else 'LOADER' if kind == 'loader' else 'PS PLAY' if kind == 'svc' else 'PAYLOAD'
    gc = RED if conf else tc
    tx, ty = rx+rw-198, y+20
    chamfer(tx, ty, 176, 32, 8, hexc(gc, 0.10), 1, hexc(gc, 0.7))
    text('semibold', tag, tx+88, ty+16+6, 14, hexc(gc), 'c', 2)
nc = RED if note[1] else CY
chamfer(674, 860, 572, 40, 10, hexc(nc, 0.10), 1, hexc(nc, 0.5))
text('regular', note[0], 674+286, 880+6, 18, hexc(WH, 0.92), 'c')
lx = 678
for c, l in [(GRN, 'Payload'), (CY, 'PS Play service'), (AMB, 'Loader (protected)')]:
    circle(lx+6, 926, 6, hexc(c)); lx += 20 + text('regular', l, lx+20, 932, 16, hexc(WH, 0.5)) + 28
# resources (the whole console)
P = (1300, 172, 540, 368)
panel(*P, 'CONSOLE RESOURCES', 'PWR-03')
def meter(y, lbl, val, frac, known):
    text('semibold', lbl, 1330, y, 16, hexc(WH, 0.6), 'l', 3)
    text('mono', val, 1810, y, 21, hexc(WH, 0.92 if known else 0.4), 'r')
    segbar(1330, y+13, 480, 16, frac if known else 0, RED if frac > 0.85 else AMB if frac > 0.7 else CY, 32)
ccpu = 37; cores = [62, 18, 44, 9, 71, 25, 33, 12, 58, 20, 47, 6, 88, 15, 39, 28]
meter(172+96, 'APU  \u00b7  CPU', '%d%%' % ccpu, ccpu/100, True)
gw = (480-15*6)/16
for c, v in enumerate(cores):
    f = v/100; x = 1330+c*(gw+6)
    rrect(x, 172+134, gw, 24, 2, hexc(WH, 0.07))
    rrect(x, 172+134+24*(1-f), gw, 24*f, 2, hexc(RED if f > 0.85 else AMB if f > 0.7 else CY, 0.85))
meter(172+196, 'APU  \u00b7  GPU', 'not exposed', 0, False)
meter(172+256, 'RAM', '9.4 / 12.5 GB', 9.4/12.5, True)
rrect(1330, 172+300, 480, 1, 0, hexc(WH, 0.08))
text('semibold', 'PS PLAY', 1330, 172+334, 15, hexc(CY, 0.85), 'l', 3)
text('mono', 'CPU  %d%%   RAM  %d MB / %.1f GB' % (cpu, mem, budget/1024), 1810, 172+334, 17, hexc(WH, 0.7), 'r')
# communications
panel(1300, 560, 540, 170, 'COMMUNICATIONS', 'COM-04')
text('mono', ip, 1330, 660, 32, hexc(WH)); text('semibold', 'IP ADDRESS', 1332, 682, 13, hexc(WH, 0.45), 'l', 3)
text('mono', speed, 1810, 660, 24, hexc(CY), 'r'); text('semibold', 'DOWNLINK', 1810, 682, 13, hexc(WH, 0.45), 'r', 3)
lx = 1340
for ok, l in [(net, 'NETWORK'), (loader, 'LOADER :9021'), (shadow, 'SHADOWMOUNT')]:
    led(lx, 708, GRN if ok else RED, ok); lx += 20 + text('semibold', l, lx+18, 714, 14, hexc(WH, 0.85 if ok else 0.45), 'l', 2) + 26
# storage
panel(1300, 750, 540, 200, 'CARGO HOLD  \u00b7  STORAGE', 'STO-05')
def gb(b): return '%.2f TB' % (b/2**40) if b >= 2**40 else '%.0f GB' % (b/2**30)
for i, (lb, fr, tot) in enumerate(drives):
    y = 750+94+i*40; used = 1-fr/tot; c = RED if used > 0.9 else AMB if used > 0.75 else CY
    text('semibold', lb, 1330, y, 18, hexc(WH, 0.9)); text('mono', gb(fr)+' free / '+gb(tot), 1810, y, 15, hexc(WH, 0.6), 'r')
    rrect(1330, y+9, 480, 9, 4.5, hexc(WH, 0.07)); rrect(1330, y+9, max(9, 480*used), 9, 4.5, hexc(c))
# the app's hint row (draw_hints), drawn by PS Play under the page: icons from sysicons/buttons
icons = '/home/claude/src46/assets/sysicons/buttons/'
hx = 1836
hints = [('dpad', 'Module'), ('cross', 'Stop'), ('square', 'Confirm kill' if confirm >= 0 else 'Kill (with children)'), ('triangle', 'Scan'), ('circle', 'Back')]
ws = []
for ic, lb in hints:
    im = Image.open(icons+ic+'.png').convert('RGBA'); h_ = 34*S; w_ = int(im.width*h_/im.height)
    ws.append((im.resize((w_, h_), Image.LANCZOS), lb, w_/S + 12 + measure('regular', lb, 22)))
total = sum(w for _, _, w in ws) + 44*(len(ws)-1)
x = hx - total
for im, lb, w in ws:
    img.alpha_composite(im, (int(x*S), int((1022-17)*S)))
    text('regular', lb, x + im.width/S + 12, 1022+8, 22, hexc(0xf5f3ff, 0.86))
    x += w + 44
out = img.resize((W, H), Image.LANCZOS).convert('RGB')
out.save('/home/claude/src46/docs/design/console_panel.png')
print('ok')
