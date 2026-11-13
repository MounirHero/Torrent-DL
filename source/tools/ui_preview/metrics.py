# the advances and the glyph list of the app's own fonts (.huifont), at size 100, for the preview's measures
import struct, sys, os
src, out = sys.argv[1], sys.argv[2]
files = {'regular': 'inter-regular.huifont', 'semibold': 'inter-semibold.huifont', 'display': 'montserrat-medium.huifont', 'title': 'bebas.huifont'}
lines = []
for name, fn in files.items():
    d = open(os.path.join(src, fn), 'rb').read()
    magic, ver, aw, ah, px, sdf, asc, desc, gap, gc, kc = struct.unpack_from('<IIHHfffffII', d, 0)
    for i in range(gc):
        cp, x, y, w, h, ox, oy, adv = struct.unpack_from('<IHHHHfff', d, 40 + i * 24)
        lines.append(f"{name} {cp} {adv / px * 100.0:.2f}")
open(out, 'w').write('\n'.join(lines) + '\n')
