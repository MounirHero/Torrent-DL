# v7.35: emulatori - glue e core corretti (dall'ELF v101.97/v101.109)
# Il binario conteneva come emu_core_init lo stub di 3 byte del frontend PCSX ("return 0"):
# il frontend PS1 definiva int emu_core_init(void), stesso nome della funzione dell'app che
# inizializza i core; con --allow-multiple-definition vinceva lo stub, quindi NESSUN core
# veniva inizializzato (glue senza callback: schermo nero / nessun input). Inoltre:
#  - emu_core.h: Game Gear spostato in coda (spostava MD/PS1/NES/SMS/A7800 di +1)
#  - emu_core.c: Game Gear instradato al core smsplus-gx (init, ROM, frame, stati, joypad),
#    voce g_emu_info[GG] (prima tutta a zero), condizioni duplicate corrette, log [emulatori]
#  - frontend PCSX: emu_core_init -> pcsx_fe_core_init (niente piu' conflitto)
#  - psx_stubs.c: conversioni colore vere (prima stub vuoti: framebuffer PS1 mai scritto)
#  - psxmem.c: macro per la build senza lightrec
# File presi dai sorgenti dell'ELF (copie in tools/patches_v735/emu_from_elf).
import os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'emu_from_elf')
n = 0
for dp, dn, fn in os.walk(SRC):
    for f in fn:
        rel = os.path.relpath(os.path.join(dp, f), SRC)
        shutil.copyfile(os.path.join(dp, f), os.path.join(ROOT, 'src/emu', rel))
        n += 1
print('patch_v735_a_emucores: ok (%d file)' % n)
