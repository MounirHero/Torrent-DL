# a structurally complete libc-like module: PLT, GOT, PT_DYNAMIC, dynstr/dynsym/hash, JMPREL, exports, module param
import struct, sys
B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"
def build(variant):
    e = bytearray(0x10000)
    TEXT, DATA = 0x4000, 0x8000           # file offsets == vaddrs
    imports = ["4h6F1LLbTiw#A#B", "qBS714-Jr3g#A#B", "Xx0Yy1Zz2W3#A#B"]
    exports = [("BKSCW2bCACA#C#A", 0x4400), ("tsvEmnenz48#C#A", 0x4500)]
    names = b"\0libc\0" + b"".join(n.encode() + b"\0" for n in imports + [x[0] for x in exports]) + b"4h6F1LLbTiw#A#B\0"   # 2nd copy
    def stroff(n): return names.index(b"\0" + n.encode() + b"\0") + 1
    strva, symva, hashva, relva, gotva, dynva, prmva = DATA + 0x100, DATA + 0x400, DATA + 0x300, DATA + 0x700, DATA + 0x900, DATA + 0x20, DATA + 0xA00
    e[strva:strva + len(names)] = names
    syms = [(0, 0, 0, 0, 0, 0)] + [(stroff(n), 0x12, 0, 0, 0, 0) for n in imports] + [(stroff(n), 0x12, 0, 1, va, 16) for n, va in exports]
    for k, s in enumerate(syms): struct.pack_into('<IBBHQQ', e, symva + 24 * k, *s)
    struct.pack_into('<II', e, hashva, 1, len(syms))
    plt = TEXT + 0x100
    for k, n in enumerate(imports):        # PLT entry k: ff 25 -> GOT slot k ; 68 k ; e9 ...
        ent = plt + 16 * k; got = gotva + 8 * k
        struct.pack_into('<BBi', e, ent, 0xFF, 0x25, got - (ent + 6)); struct.pack_into('<BI', e, ent + 6, 0x68, k); struct.pack_into('<Bi', e, ent + 11, 0xE9, 0)
        struct.pack_into('<QQq', e, relva + 24 * k, got, ((1 + k) << 32) | 7, 0)
    w = 0x4400; local = 0x4500
    tgt = {'patch': plt + 16 * 1, 'done': local, 'unknown': plt + 16 * 2}[variant]
    e[w:w + 5] = bytes.fromhex('554889e5e8'); struct.pack_into('<i', e, w + 5, tgt - (w + 9)); e[w + 9:w + 11] = b'\x5d\xc3'
    e[local:local + 4] = b'\x31\xc0\xc3\x90'
    dyn = [(5, strva), (0xA, len(names)), (6, symva), (0xB, 24), (4, hashva), (0x17, relva), (2, 24 * len(imports)),
           (0x61000047, (2 << 48) | (1 << 32) | 1), (0x61000049, (0 << 48) | (1 << 32) | 1), (0, 0)]
    for k, (t, v) in enumerate(dyn): struct.pack_into('<qQ', e, dynva + 16 * k, t, v)
    struct.pack_into('<I4xI4xII', e, prmva, 0x40, 0x3C13F4BF, 0x12090001, 0x10000040)   # module param, SDK 10
    struct.pack_into('<4s5B7x', e, 0, b'\x7fELF', 2, 1, 1, 9, 0)
    ph = [(1, 5, TEXT, TEXT, TEXT, 0x4000, 0x4000, 0x4000), (1, 6, DATA, DATA, DATA, 0x4000, 0x4000, 0x4000),
          (2, 6, dynva, dynva, dynva, 16 * len(dyn), 16 * len(dyn), 8), (0x61000002, 4, prmva, prmva, prmva, 0x40, 0x40, 8)]
    struct.pack_into('<HHIQQQIHHHHHH', e, 16, 0xFE18, 0x3E, 1, 0, 0x40, 0, 0, 64, 56, len(ph), 64, 0, 0)
    for k, p in enumerate(ph): struct.pack_into('<IIQQQQQQ', e, 0x40 + 56 * k, *p)
    return bytes(e[:0xC000])
open(sys.argv[2], 'wb').write(build(sys.argv[1]))
