#!/usr/bin/env python3
# SameBoy's libretro Makefile rule (%_boot.c from %_boot.bin), without hexdump: same text, byte for byte.
# Input: src/emu/sameboy/BootROMs/prebuilt/*_boot.bin (SameBoy's own open-source boot ROMs, MIT, taken from the official
# SameBoy release of the same version as the source: sameboy_winsdl_v1.0.4.zip). Output: src/emu/sameboy/libretro/*_boot.c
import os, sys
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'emu', 'sameboy')
for name in ('agb', 'cgb', 'cgb0', 'mgb', 'dmg', 'sgb', 'sgb2'):
    data = open(os.path.join(root, 'BootROMs', 'prebuilt', f'{name}_boot.bin'), 'rb').read()
    sym = f'{name}_boot'
    text = '/* AUTO-GENERATED */\n' + f'const unsigned char {sym}[] = {{\n' + ''.join('0x%02x, ' % b for b in data) + '\n};\n' + \
           f'const unsigned {sym}_length = sizeof({sym});\n'
    open(os.path.join(root, 'libretro', f'{sym}.c'), 'w').write(text)
    print(f'{sym}.c  {len(data)} bytes')
