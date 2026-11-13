import struct, shutil, os, subprocess, json, sys
real = bytes.fromhex(sys.argv[1])   # PS Play's own 0x60-byte process param
def make_elf(ptype, magic):
    p = bytearray(real); struct.pack_into('<I', p, 8, magic); struct.pack_into('<II', p, 0x10, 0x12090001, 0x10000040)   # SDK 10 game
    e = bytearray(0xE000)
    struct.pack_into('<4s5B7x', e, 0, b'\x7fELF', 2, 1, 1, 9, 0)
    struct.pack_into('<HHIQQQIHHHHHH', e, 16, 0xFE10, 0x3E, 1, 0x4000, 0x40, 0, 0, 64, 56, 3, 64, 0, 0)
    ph = [(1, 5, 0x4000, 0x400000, 0x400000, 0x8000, 0x8000, 0x4000),   # code
          (1, 6, 0xC000, 0x40C000, 0x40C000, 0x2000, 0x2000, 0x4000),   # data, holding the param
          (ptype, 4, 0xC100, 0x40C100, 0x40C100, 0x60, 0x60, 8)]
    for i, h in enumerate(ph): struct.pack_into('<IIQQQQQQ', e, 0x40 + 56 * i, *h)
    e[0x4000:0xC000] = os.urandom(0x8000); e[0xC000:0xE000] = os.urandom(0x2000); e[0xC100:0xC160] = p
    return bytes(e)
eboot, mod = make_elf(0x61000001, 0x4942524F), make_elf(0x61000002, 0x3C13F4BF)
open('eboot_hi.elf', 'wb').write(eboot); open('mod_hi.elf', 'wb').write(mod)
for g in ['g_elf', 'g_self', 'g_self5']:
    shutil.rmtree(g, ignore_errors=True); os.makedirs(g + '/sce_sys'); os.makedirs(g + '/sce_module')
    open(g + '/sce_module/README.txt', 'w').write('not an executable')
    open(g + '/data.pak', 'wb').write(os.urandom(300000))
    j = {"titleId": "PPSA99999", "contentId": "UP9000-PPSA99999_00-BACKPORTTEST0000", "contentVersion": "01.000.000",
         "requiredSystemSoftwareVersion": "0x1000000000000000", "sdkVersion": "0x1000004001020304",
         "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": "Backport Test"}}}
    open(g + '/sce_sys/param.json', 'w').write(json.dumps(j, indent=2))
open('g_elf/eboot.bin', 'wb').write(eboot); open('g_elf/sce_module/libgame.sprx', 'wb').write(mod)
for src, dst in [('eboot_hi.elf', 'g_self/eboot.bin'), ('mod_hi.elf', 'g_self/sce_module/libgame.sprx')]:
    r = subprocess.run(['python3', 'app/make_fself.py', '--ptype', 'fake', src, dst], capture_output=True, text=True)
    if r.returncode: print(r.stdout[-300:], r.stderr[-300:]); sys.exit(1)
for f in ['eboot.bin', 'sce_module/libgame.sprx']:
    s = bytearray(open('g_self/' + f, 'rb').read()); s[0:4] = b'\x54\x14\xF5\xEE'; open('g_self5/' + f, 'wb').write(s)
print('games: g_elf (ELF), g_self (SELFs by the SDK\'s make_fself.py), g_self5 (PS5 magic) - all SDK 0x10000040')
