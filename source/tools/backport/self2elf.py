# SELF -> ELF (as described by pkg-to-anyps5's wiki): each blocked entry = one program header's bytes (index in bits 20+)
import struct, sys
d = open(sys.argv[1], 'rb').read()
ne, = struct.unpack_from('<H', d, 0x18); eo = 0x20 + 32 * ne
phoff, = struct.unpack_from('<Q', d, eo + 0x20); phnum, = struct.unpack_from('<H', d, eo + 0x38)
ph = [struct.unpack_from('<IIQQQQQQ', d, eo + phoff + 0x38 * i) for i in range(phnum)]
size = max([eo and (phoff + 0x38 * phnum)] + [p[2] + p[5] for p in ph if p[5]])
out = bytearray(size)
out[0:phoff + 0x38 * phnum] = d[eo:eo + phoff + 0x38 * phnum]
struct.pack_into('<QHH', out, 0x28, 0, 0, 0)  # shoff / shentsize... cleared below precisely
struct.pack_into('<Q', out, 0x28, 0); struct.pack_into('<H', out, 0x3A, 0); struct.pack_into('<H', out, 0x3C, 0)
for k in range(ne):
    props, off, fsz, msz = struct.unpack_from('<QQQQ', d, 0x20 + 32 * k)
    if not props & 0x800: continue
    i = (props >> 20) & 0xFFF
    out[ph[i][2]:ph[i][2] + fsz] = d[off:off + fsz]
open(sys.argv[2], 'wb').write(out)
