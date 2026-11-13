# v9.06 (a): emulators - only what PS Play really runs.
#  The Emulators tile said "9 systems: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC", but the cores are NES (FCEUmm), Game
#  Boy/Color (Gambatte, fixGB), Mega Drive/Genesis (Genesis Plus GX, ClownMDEmu), Master System and Game Gear (Genesis
#  Plus GX, SMS Plus), Atari 7800 (ProSystem), PlayStation 1 (PCSX-ReARMed), PS2 through the PS5SX2 app (emu_core.h).
#  v9.02 added Game Boy Advance to the Homebrew Store trusting that text: GBA games could be downloaded but not played.
#  GBA leaves the store (back to GB, GBC, NES, MD, SMS, GG); the tile text lists the real systems.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 6)) % 7); // v8.92: six consoles; v9.02: seven (GBA)''',
           '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 5)) % 6); // v8.92: six consoles (v9.06: GBA removed - not emulated)''')
s = rep(s, '''        if (nm.find("GBA") != std::string::npos || nm.find("Advance") != std::string::npos) return 6; // v9.02\n''', '')
NEW = '"8 systems: NES, Game Boy, Mega Drive, Master System, Game Gear, Atari 7800, PS1, PS2"'
s = rep(s, '''tg.tiles.push_back({"Emulators", "9 sistemi: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC",''', 'tg.tiles.push_back({"Emulators", ' + NEW + ', // v9.06: the real systems')
s = rep(s, '''{"9 sistemi: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC", "9 systems: PS1, PS2, PSP, NES, SNES, MD, GBA, N64, DC"},''', '{' + NEW + ', ' + NEW + '}, // v9.06')
save('src/concepts/psplay.cpp', s)
h = load('src/psplay/hhub.hpp')
h = rep(h, '''|| lower(plat) == "gba"; // v8.92 (v9.02: + GBA)''', '''; // v8.92 (v9.06: GBA removed - PS Play has no GBA core)''')
save('src/psplay/hhub.hpp', h)
print('patch_v906_a_emu_truth: ok')
