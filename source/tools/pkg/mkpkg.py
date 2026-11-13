# Synthetic packages following LibOrbisPkg's PkgReader/PkgValidator rules (PS4) and the PS5 write-up (FIH + CNT).
import hashlib, struct, os, sys
def be32(v): return struct.pack('>I', v)
def be64(v): return struct.pack('>Q', v)
def build_cnt(ps5=False, sha=hashlib.sha256):
    ents = [(0x0001, None), (0x0010, os.urandom(2048)), (0x0020, os.urandom(256)), (0x0080, os.urandom(384)), (0x0100, None),
            (0x0200, None), (0x0400, os.urandom(1024)), (0x2000 if ps5 else 0x1000, b'{"titleId":"PPSA01234","titleName":"Synth"}' if ps5 else b'\0PSF' + os.urandom(300)),
            (0x1200, b'\x89PNG' + os.urandom(5000)), (0x1220, b'\x89PNG' + os.urandom(9000))]
    n = len(ents); names_blob = b'\0' + b'icon0.png\0pic0.png\0'
    name_off = {0x1200: 1, 0x1220: 11}
    table_off = 0x2000; data_off = table_off + n * 32
    datas = {}
    datas[0x0200] = names_blob
    datas[0x0001] = b'\0' * (32 * n)          # filled later
    datas[0x0100] = b'\0' * (32 * n)          # metas = the entry table copy (filled later)
    for i, d in ents:
        if d is not None: datas[i] = d
    layout = []; off = data_off
    for i, _ in ents:
        sz = len(datas[i]); layout.append((i, off, sz)); off += (sz + 15) & ~15
    body_end = off
    def table():
        t = b''
        for i, o, s in layout:
            flags1 = 0x80000000 if i in (0x0010, 0x0020, 0x0400) else 0
            t += be32(i) + be32(name_off.get(i, 0)) + be32(flags1) + be32(0x3000 if flags1 else 0) + be32(o) + be32(s) + b'\0' * 8
        return t
    datas[0x0100] = table()
    dig = b''.join((b'\0' * 32) if k == 0 else sha(datas[layout[k][0]]).digest() for k in range(n))
    datas[0x0001] = dig
    pfs_off = (body_end + 0xFFFF) & ~0xFFFF; pfs = os.urandom(0x30000)
    img = bytearray(pfs_off + len(pfs))
    img[pfs_off:] = pfs
    for i, o, s in layout: img[o:o + s] = datas[i]
    img[table_off:table_off + n * 32] = table()
    h = bytearray(0x1000)
    h[0:4] = b'\x7FCNT'; h[0x10:0x14] = be32(n); h[0x14:0x16] = struct.pack('>H', 4); h[0x18:0x1C] = be32(table_off)
    h[0x20:0x28] = be64(table_off); h[0x28:0x30] = be64(body_end - table_off)
    cid = b'UP9000-PPSA01234_00-SYNTHETIC0000000' if ps5 else b'UP9000-CUSA01234_00-SYNTHETIC0000000'
    h[0x40:0x40 + len(cid)] = cid; h[0x70:0x74] = be32(0xF); h[0x74:0x78] = be32(0x1A)
    h[0x410:0x418] = be64(pfs_off); h[0x418:0x420] = be64(len(pfs))
    get = lambda i: datas[i]
    h[0x100:0x120] = hashlib.sha256(get(0x0010) + get(0x0020) + get(0x0080) + get(0x0100) + get(0x0001)).digest()
    h[0x120:0x140] = hashlib.sha256(get(0x0010) + get(0x0020) + get(0x0080) + get(0x0100)[:4 * 32]).digest()
    h[0x140:0x160] = hashlib.sha256(get(0x0001)).digest()
    img[0:0x1000] = h
    h[0x160:0x180] = hashlib.sha256(bytes(img[table_off:body_end])).digest()
    h[0x440:0x460] = hashlib.sha256(pfs).digest(); h[0x460:0x480] = hashlib.sha256(pfs[:0x10000]).digest()
    h[0xFE0:0x1000] = hashlib.sha256(bytes(h[:0xFE0])).digest()
    img[0:0x1000] = h
    return bytes(img)
ps4 = build_cnt(); open('/tmp/pkgt/ps4.pkg', 'wb').write(ps4)
cnt5 = build_cnt(ps5=True, sha=hashlib.sha3_256)
fih = bytearray(0x10000); pfs = os.urandom(0x40000)
sc_off = 0x10000 + len(pfs)
fih[0:4] = b'\x7FFIH'; fih[5] = 0
struct.pack_into('<Q', fih, 0x10, 0x10000); struct.pack_into('<Q', fih, 0x18, len(pfs))
struct.pack_into('<Q', fih, 0x58, sc_off); struct.pack_into('<Q', fih, 0xA0, len(cnt5))
open('/tmp/pkgt/ps5.pkg', 'wb').write(bytes(fih) + pfs + cnt5)
print('synthetic ps4.pkg', len(ps4), ' ps5.pkg', 0x10000 + len(pfs) + len(cnt5))
