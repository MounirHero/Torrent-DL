import struct, os
def both16(v): return struct.pack('<H', v) + struct.pack('>H', v)
def both32(v): return struct.pack('<I', v) + struct.pack('>I', v)
def rec(name, lba, size, is_dir):
    n = name.encode(); ln = 33 + len(n) + (1 - len(n) % 2)
    return bytes([ln, 0]) + both32(lba) + both32(size) + b'\0' * 7 + bytes([2 if is_dir else 0, 0, 0]) + both16(1) + bytes([len(n)]) + n + (b'\0' if len(n) % 2 == 0 else b'')
def build(tree):  # tree: {name: bytes | dict}
    secs = {}; nxt = [18]
    def alloc(n): s = nxt[0]; nxt[0] += max(1, (n + 2047) // 2048); return s
    def place(node, parent_lba=None):
        lba = alloc(2048); entries = []
        for name, v in sorted(node.items()):
            if isinstance(v, dict): entries.append((name, *place(v, lba), True))
            else: fl = alloc(len(v)); secs[fl] = v; entries.append((name + ';1', fl, len(v), False))
        d = rec('\0', lba, 2048, True) + rec('\1', parent_lba or lba, 2048, True)
        for name, l, sz, isd in entries: d += rec(name, l, sz, isd)
        secs[lba] = d; return lba, 2048
    rl, rs = place(tree)
    img = bytearray(nxt[0] * 2048)
    pvd = bytearray(2048); pvd[0] = 1; pvd[1:6] = b'CD001'; pvd[6] = 1; pvd[156:156 + 34] = rec('\0', rl, rs, True)
    img[16 * 2048:17 * 2048] = pvd
    img[17 * 2048:17 * 2048 + 7] = b'\xffCD001\x01'
    for lba, data in secs.items(): img[lba * 2048:lba * 2048 + len(data)] = data
    return bytes(img)
def raw2352(iso):
    out = bytearray()
    for i in range(len(iso) // 2048):
        out += b'\x00' + b'\xff' * 10 + b'\x00' + bytes([0, 2, 0, 2]) + b'\0' * 8 + iso[i * 2048:(i + 1) * 2048] + b'\0' * 280
    return bytes(out)
def sfo(entries):  # PSP PARAM.SFO (utf8 values)
    keys = sorted(entries); kt = 20 + 16 * len(keys); ks = sum(len(k) + 1 for k in keys); dt = kt + ks + (-(kt + ks) % 4)
    idx = b''; ktab = b''; dtab = b''
    for k in keys:
        v = entries[k].encode() + b'\0'; mx = len(v) + (-len(v) % 4)
        idx += struct.pack('<HHIII', len(ktab), 0x0204, len(v), mx, len(dtab)); ktab += k.encode() + b'\0'; dtab += v + b'\0' * (mx - len(v))
    return b'\0PSF' + struct.pack('<IIII', 0x101, kt, dt, len(keys)) + idx + ktab + b'\0' * (dt - kt - len(ktab)) + dtab
open('ps2.iso', 'wb').write(build({'SYSTEM.CNF': b'BOOT2 = cdrom0:\\SLUS_215.89;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n', 'SLUS_215.89': os.urandom(300000)}))
open('ps1.bin', 'wb').write(raw2352(build({'SYSTEM.CNF': b'BOOT = cdrom:\\SCUS_944.26;1\r\nTCB = 4\r\n', 'SCUS_944.26': os.urandom(100000)})))
open('ps1.cue', 'w').write('FILE "ps1.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
icon = b'\x89PNG\r\n\x1a\n' + os.urandom(3000); open('icon_ref.png', 'wb').write(icon)
open('psp.iso', 'wb').write(build({'UMD_DATA.BIN': b'ULUS-10041|0000|0001', 'PSP_GAME': {'PARAM.SFO': sfo({'TITLE': 'Synthetic PSP Game', 'DISC_ID': 'ULUS10041', 'CATEGORY': 'UG'}), 'ICON0.PNG': icon, 'SYSDIR': {'EBOOT.BIN': b'~PSP' + os.urandom(5000)}}}))
print('ps2.iso', os.path.getsize('ps2.iso'), ' ps1.bin', os.path.getsize('ps1.bin'), ' psp.iso', os.path.getsize('psp.iso'))
