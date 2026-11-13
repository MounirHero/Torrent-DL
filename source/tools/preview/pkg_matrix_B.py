exec(open('/tmp/hud.py').read())
from PIL import Image
import math
tm = 2.1
CY, AMB, RED, GRN, WH, VIO = 0x5ce1ff, 0xffb547, 0xff4d5e, 0x3ddc84, 0xffffff, 0xb48cff
def panel(x, y, w, h, title, tag, focus=False):
    if focus: glow(x, y, w, h, 26, hexc(CY, 0.10))
    chamfer(x, y, w, h, 22, hexc(0x07101f, 0.92), 2.5 if focus else 1.5, hexc(CY, 0.9 if focus else 0.28))
    line(x+w-22, y+1, x+w-1, y+22, 3, hexc(CY, 0.8))
    text('semibold', title, x+28, y+44, 17, hexc(CY, 0.9), 'l', 3)
    rrect(x+28, y+56, 46, 3, 1.5, hexc(CY))
    if tag: text('mono', tag, x+w-30, y+44, 15, hexc(WH, 0.45), 'r')
def segbar(x, y, w, h, frac, c, n):
    gap = 4; sw_ = (w-gap*(n-1))/n; on = round(max(0, min(1, frac))*n)
    for i in range(n): rrect(x+i*(sw_+gap), y, sw_, h, 1.5, hexc(c, 0.55+0.45*i/max(1, n-1)) if i < on else hexc(WH, 0.07))
def led(x, y, c, lit=True):
    circle(x, y, 11, hexc(c, 0.22 if lit else 0)); circle(x, y, 6, hexc(c) if lit else hexc(WH, 0.15))
# ---- space, grid, stars, hull (same as the console panel)
grad_v(0, 0, 1920, 1080, hexc(0x08162e), hexc(0x02050b))
for x in range(60, 1920, 60): rrect(x, 0, 1, 1080, 0, hexc(CY, 0.025))
for y in range(60, 1080, 60): rrect(0, y, 1920, 1, 0, hexc(CY, 0.025))
s = 0x1234567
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
# ---- header
hw = text('semibold', 'PS PLAY', 84, 104, 22, hexc(CY), 'l', 4)
text('display', 'PKG MATRIX', 84+hw+22, 106, 36, hexc(WH), 'l', 2)
text('regular', 'Strumenti  >  PKG Matrix', 86, 134, 17, hexc(WH, 0.45), 'l', 1)
cw = text('mono', '22:14:37', 1836, 106, 30, hexc(WH, 0.92), 'r')
st = 'FORGIA ATTIVA  47%'
sw = measure('semibold', st, 15) + 2*len(st) + 66
sx = 1836-cw-28-sw
chamfer(sx, 78, sw, 38, 10, hexc(AMB, 0.10), 1.5, hexc(AMB, 0.7)); circle(sx+24, 97, 10, hexc(AMB, 0.25)); circle(sx+24, 97, 5, hexc(AMB))
text('semibold', st, sx+44, 103, 15, hexc(AMB), 'l', 2)
rrect(80, 150, 1760, 1, 0, hexc(CY, 0.22)); grad_h(900, 149, 180, 3, hexc(CY, 0), hexc(CY, 0.9))
iconsb = '/home/claude/src46/assets/sysicons/buttons/'
secs = ['SORGENTI', 'AZIONI', 'FORGIA']
ws_ = [measure('semibold', t, 15) + 2*len(t) + 40 for t in secs]
tot = sum(ws_) + 10*(len(secs)-1) + 2*(48+14)
mx = 960 - tot/2
for ic in ['l1']:
    im = Image.open(iconsb+ic+'.png').convert('RGBA'); h_ = 30*S; w_ = int(im.width*h_/im.height)
    img.alpha_composite(im.resize((w_, h_), Image.LANCZOS), (int(mx*S), int(82*S))); mx += w_/S + 14
for i, (t, w) in enumerate(zip(secs, ws_)):
    on = i == 0
    if on: glow(mx, 78, w, 38, 14, hexc(CY, 0.18))
    chamfer(mx, 78, w, 38, 10, hexc(CY, 0.16 if on else 0.0), 1.5, hexc(CY, 0.9 if on else 0.25))
    text('semibold', t, mx + w/2, 103, 15, hexc(CY if on else WH, 1 if on else 0.5), 'c', 2)
    mx += w + 10
im = Image.open(iconsb+'r1.png').convert('RGBA'); h_ = 30*S; w_ = int(im.width*h_/im.height)
img.alpha_composite(im.resize((w_, h_), Image.LANCZOS), (int((mx+4)*S), int(82*S)))
# ---- left: SOURCES with three tabs
panel(80, 172, 560, 778, 'SORGENTI', 'SRC-01', True)
tabs = ['MEMORIE', 'TILE PS PLAY', 'CREATE']
text('semibold', '\u25c0', 104, 277, 16, hexc(CY, 0.8), 'c')
tx = 122
for i, t in enumerate(tabs):
    w = measure('semibold', t, 15) + 2*len(t) + 36
    on = i == 1
    chamfer(tx, 252, w, 36, 9, hexc(CY, 0.16 if on else 0.0), 1.5, hexc(CY, 0.9 if on else 0.25))
    text('semibold', t, tx+18, 276, 15, hexc(CY if on else WH, 1 if on else 0.55), 'l', 2)
    tx += w + 10
text('semibold', '\u25b6', tx + 6, 277, 16, hexc(CY, 0.8), 'c')
icons = '/home/claude/src46/assets/sysicons/glitch/'
srcs = [('youtube', 'YouTube', 'Tile  \u00b7  Media & tools', '', None), ('iptv', 'IPTV', 'Tile  \u00b7  Media & tools', '', None),
        ('music', 'Music', 'Tile  \u00b7  servizio in background', 'APP CREATA', GRN), ('files', 'File Manager', 'Tile  \u00b7  Media & tools', '', None),
        ('emulators', 'Emulators', 'Tile  \u00b7  Giochi', 'APP CREATA', GRN), ('android', 'Android Link', 'Tile  \u00b7  Media & tools', '', None),
        ('torrent', 'Torrent', 'Tile  \u00b7  servizio in background', '', None), ('dlna', 'DLNA', 'Tile  \u00b7  Media & tools', '', None)]
sel = 0
for i, (ic, nm, sub, badge, bc) in enumerate(srcs):
    y = 306 + i*78; rx, rw, rh = 100, 520, 68
    on = i == sel
    if on: glow(rx, y, rw, rh, 18, hexc(CY, 0.18)); chamfer(rx, y, rw, rh, 14, hexc(CY, 0.12), 2, hexc(CY))
    else: chamfer(rx, y, rw, rh, 14, hexc(WH, 0.035), 1, hexc(WH, 0.08))
    im = Image.open(icons+ic+'.png').convert('RGBA').resize((52*S, 52*S), Image.LANCZOS)
    img.alpha_composite(im, (int((rx+10)*S), int((y+8)*S)))
    text('semibold', nm, rx+78, y+30, 23, hexc(WH))
    text('regular', sub, rx+78, y+54, 15, hexc(WH, 0.5))
    if badge:
        bw = measure('semibold', badge, 12) + 2*len(badge) + 24
        chamfer(rx+rw-bw-16, y+19, bw, 30, 8, hexc(bc, 0.10), 1, hexc(bc, 0.7))
        text('semibold', badge, rx+rw-bw/2-16, y+39, 12, hexc(bc), 'c', 2)
text('mono', '8 / 21', 612, 940-18, 14, hexc(WH, 0.4), 'r')
# ---- centre: ANALYSIS - the hologram of the chosen tile
panel(660, 172, 640, 470, 'ANALISI', 'SCN-02')
hx, hy, hr = 820, 400, 118
for k, (rr, sp, a) in enumerate([(hr+34, 0.5, 0.35), (hr+20, -0.8, 0.5), (hr+6, 0.3, 0.25)]):
    for i in range(12): arc(hx, hy, rr, 2 if k != 1 else 3, i*0.5236+tm*sp, 0.33, hexc(CY, a))
circle(hx, hy, hr, hexc(0x040a15)); ring(hx, hy, hr, 1.5, hexc(CY, 0.4))
im = Image.open(icons+'youtube.png').convert('RGBA').resize((170*S, 170*S), Image.LANCZOS)
img.alpha_composite(im, (int((hx-85)*S), int((hy-85)*S)))
grad_v(hx-hr+14, hy+18, 2*hr-28, 3, hexc(CY, 0.0), hexc(CY, 0.8))   # the scan line
for k in range(5): rrect(hx-hr+20, hy-hr+30+k*48, 2*hr-40, 1, 0, hexc(CY, 0.07))
x0 = 980
text('display', 'YouTube', x0, 308, 42, hexc(WH))
text('regular', 'Tile di PS Play  \u2192  app indipendente', x0, 340, 18, hexc(WH, 0.55))
rows = [('TITLE ID', 'PPTL00101', GRN, 'libero'), ('CONTENT ID', 'UP9000-PPTL00101_00-PSPLAYTILE000101', None, ''),
        ('ICONA', 'Glitch  \u00b7  dal pacchetto scelto', None, ''), ('AVVIO', 'direttamente nella tile', None, ''),
        ('DATI', 'condivisi con PS Play (account, cache)', None, '')]
for i, (k, v, c, t) in enumerate(rows):
    y = 394 + i*44
    text('semibold', k, x0, y, 13, hexc(WH, 0.45), 'l', 3)
    text('mono' if i < 2 else 'regular', fit('mono' if i < 2 else 'regular', v, 17, 280), x0, y+22, 17, hexc(WH, 0.9))
    if c: led(1268, y+14, c); text('semibold', t.upper(), 1250, y+20, 12, hexc(c), 'r', 2)
# ---- centre, below: HELPER & GUARD
panel(660, 662, 640, 288, 'ELEVAZIONE  \u00b7  HELPER', 'SEC-03')
steps = [(GRN, 'PSPlay-Helper.elf incorporato', 'SHA-256  9f3c\u2026e21a  \u00b7  110 KB'),
         (CY, 'Guard: helper gi\u00e0 attivo, stesso ELF', 'avviato da PS Play (PID 1207)  \u2192  nessun secondo invio'),
         (GRN, 'Accesso: /data, rete, memoria estesa', 'richiesta al broker per il PID della nuova app')]
for i, (c, a, b) in enumerate(steps):
    y = 752 + i*62
    led(694, y-6, c)
    text('semibold', a, 718, y, 20, hexc(WH, 0.92))
    text('mono', b, 718, y+24, 14, hexc(WH, 0.5))
    if i < 2: rrect(693, y+8, 2, 40, 1, hexc(CY, 0.25))
# ---- right: ACTIONS
panel(1320, 172, 520, 470, 'AZIONI', 'ACT-04')
acts = [('Crea app indipendente (.ffpkg)', 'immagine UFS2, montabile con ShadowMountPlus', True),
        ('Crea cartella app', 'in /data/homebrew/PPTL00101', False),
        ('Cambia Title ID', 'PPTL00101', False),
        ('Icona e sfondo', 'pacchetto Glitch, colore della tile', False),
        ('Aggiorna le app create', '2 app con il PS Play di oggi', False)]
for i, (a, b, on) in enumerate(acts):
    y = 252 + i*74; rx, rw, rh = 1340, 480, 64
    if on: chamfer(rx, y, rw, rh, 12, hexc(CY, 0.05), 1.5, hexc(CY, 0.45))   # remembered choice of a section without focus
    else: chamfer(rx, y, rw, rh, 12, hexc(WH, 0.035), 1, hexc(WH, 0.08))
    text('semibold', a, rx+22, y+28, 20, hexc(WH))
    text('regular', b, rx+22, y+50, 15, hexc(WH, 0.5))
    text('semibold', '\u203a', rx+rw-26, y+40, 30, hexc(CY if on else WH, 0.9 if on else 0.35), 'c')
# ---- right, below: the FORGE (the job)
panel(1320, 662, 520, 288, 'FORGIA', 'JOB-05')
text('semibold', 'Emulators  \u2192  PPTL00105.ffpkg', 1348, 750, 20, hexc(AMB))
text('mono', '/data/homebrew/PPTL00105.ffpkg', 1348, 776, 14, hexc(WH, 0.5))
segbar(1348, 794, 464, 20, 0.47, AMB, 30)
text('mono', '47%   96 / 204 MB   38.2 MB/s   0:03', 1348, 842, 16, hexc(WH, 0.75))
ph = [('COPIA', 2), ('UFS2', 1), ('VERIFICA', 0), ('MONTA', 0)]
px_ = 1348
for i, (n, state) in enumerate(ph):
    c = GRN if state == 2 else AMB if state == 1 else WH
    led(px_+6, 900, c, state > 0)
    px_ += 22 + text('semibold', n, px_+22, 906, 13, hexc(c, 0.9 if state else 0.35), 'l', 2) + 22
    if i < 3: rrect(px_-14, 899, 10, 2, 1, hexc(WH, 0.2))
# ---- hints
iconsb = '/home/claude/src46/assets/sysicons/buttons/'
hints = [('l1', ''), ('r1', 'Sezioni'), ('dpad', '\u2191\u2193 muovi  \u00b7  \u2190\u2192 schede'), ('cross', 'Esegui'), ('square', 'Annulla lavoro'), ('circle', 'Indietro')]
ws = []
for ic, lb in hints:
    im = Image.open(iconsb+ic+'.png').convert('RGBA'); h_ = 34*S; w_ = int(im.width*h_/im.height)
    ws.append((im.resize((w_, h_), Image.LANCZOS), lb, w_/S + (12 + measure('regular', lb, 22) if lb else 0)))
total = sum(w for _, _, w in ws) + 44*(len(ws)-1) - 38
x = 1836 - total
for k, (im, lb, w) in enumerate(ws):
    img.alpha_composite(im, (int(x*S), int((1022-17)*S)))
    if lb: text('regular', lb, x + im.width/S + 12, 1030, 22, hexc(0xf5f3ff, 0.86))
    x += w + (6 if k == 0 else 44)
img.resize((W, H), Image.LANCZOS).convert('RGB').save('/home/claude/src46/docs/design/pkg_matrix_B.png')
print('ok')
