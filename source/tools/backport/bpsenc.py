# a small BPS encoder that deliberately uses all four actions (byuu's format)
import zlib, struct, os, random, sys
def num(v):
    out = bytearray()
    while True:
        x = v & 0x7f; v >>= 7
        if v == 0: out.append(0x80 | x); break
        out.append(x); v -= 1
    return bytes(out)
def encode(src, tgt, meta=b'test'):
    p = bytearray(b'BPS1') + num(len(src)) + num(len(tgt)) + num(len(meta)) + meta
    o = 0; srel = 0; trel = 0
    while o < len(tgt):
        # 1) SourceRead when the same bytes sit at the same offset
        n = 0
        while o + n < len(tgt) and o + n < len(src) and src[o + n] == tgt[o + n]: n += 1
        if n >= 4: p += num(((n - 1) << 2) | 0); o += n; continue
        # 2) TargetCopy: a run repeating the previous byte (overlapping copy)
        n = 0
        while o > 0 and o + n < len(tgt) and tgt[o + n] == tgt[o - 1]: n += 1
        if n >= 4:
            d = (o - 1) - trel; p += num(((n - 1) << 2) | 3) + num((abs(d) << 1) | (d < 0)); trel = o - 1 + n; o += n; continue
        # 3) SourceCopy: the next 16 bytes found anywhere in the source
        if o + 16 <= len(tgt):
            k = src.find(tgt[o:o + 16])
            if k >= 0:
                n = 16
                while o + n < len(tgt) and k + n < len(src) and src[k + n] == tgt[o + n]: n += 1
                d = k - srel; p += num(((n - 1) << 2) | 2) + num((abs(d) << 1) | (d < 0)); srel = k + n; o += n; continue
        # 4) TargetRead: literal bytes
        n = 1
        while o + n < len(tgt) and n < 8: n += 1
        p += num(((n - 1) << 2) | 1) + tgt[o:o + n]; o += n
    p += struct.pack('<II', zlib.crc32(src), zlib.crc32(tgt))
    p += struct.pack('<I', zlib.crc32(bytes(p)))
    return bytes(p)
random.seed(int(sys.argv[1]))
src = bytearray(os.urandom(random.randint(5000, 200000)))
tgt = bytearray(src)
for _ in range(random.randint(1, 40)):     # edits: replaced bytes, runs, blocks moved backwards / forwards, growth
    a = random.randrange(len(tgt)); kind = random.randrange(4)
    if kind == 0: tgt[a:a + 7] = os.urandom(7)
    elif kind == 1: tgt[a:a] = bytes([random.randrange(256)]) * random.randint(5, 300)
    elif kind == 2: b = random.randrange(len(src) - 600); tgt[a:a] = src[b:b + random.randint(20, 500)]
    else: del tgt[a:a + random.randint(1, 200)]
open('s.bin', 'wb').write(src); open('t.bin', 'wb').write(tgt); open('p.bps', 'wb').write(encode(bytes(src), bytes(tgt)))
