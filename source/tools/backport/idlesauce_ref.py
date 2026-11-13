# idlesauce's ps5_elf_sdk_downgrade.py patch_file(), verbatim logic (ELF only), as the reference
import struct, sys
def rd(f, o, n): f.seek(o); return struct.unpack({2: '<H', 4: '<I', 8: '<Q'}[n], f.read(n))[0]
def wr(f, o, n, v): f.seek(o); f.write(struct.pack({4: '<I'}[n], v))
def patch_file(f, ps5, ps4):
    cnt = rd(f, 0x38, 2); pht = rd(f, 0x20, 8)
    for i in range(cnt):
        t = rd(f, pht + i * 0x38, 4)
        if t not in (0x61000001, 0x61000002): continue
        so = rd(f, pht + i * 0x38 + 8, 8); sz = rd(f, so, 4)
        if sz == 0 and t == 0x61000002: return True
        if sz < 0x18: return False
        m = rd(f, so + 8, 4)
        if (t == 0x61000001 and m != 0x4942524F) or (t == 0x61000002 and m != 0x3C13F4BF): return False
        wr(f, so + 0x14, 4, ps5); wr(f, so + 0x10, 4, ps4); return True
    return False
with open(sys.argv[1], 'r+b') as f: print('reference patch:', patch_file(f, int(sys.argv[2], 16), int(sys.argv[3], 16)))
