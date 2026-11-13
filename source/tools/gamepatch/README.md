# XML game patches (PS-Game-Patch format) — PS Play v1.005
- src/ppcore/pp_game_patch.c/.h: ps5upload's payload/src/game_patch.c (phantomptr/ps5upload, GPL-3.0-or-later), unchanged.
  game_patch_selftest.c is ps5upload's own self-test (70 checks on fixtures cut from the published repo): passes.
    gcc -I src/ppcore -o selftest tools/gamepatch/game_patch_selftest.c && ./selftest   (exit 0, prints only failures)
- src/ppcore/pp_game_patch_apply.c/.h: one entry -> engine writes, ps5upload's xml_apply rules; patterns searched in the
  game's eboot FILE (ELF or fake-signed SELF; encrypted -> refused), streamed in 1 MB chunks overlapping by len-1.
    gcc -I src/ppcore -o gp_test tools/gamepatch/gp_test.c src/ppcore/pp_game_patch.c src/ppcore/pp_game_patch_apply.c
    ./gp_test tools/gamepatch/PPSA99999.xml <eboot.elf|eboot.self>   == expected.txt (fixtures: see the generator in the
    v1.005 handoff); boundary-crossing patterns at 1 MB, 2 MB, 3 MB found.
- pct_merge_test.cpp: the exact pct_write code (cheats + patches sources -> one <TITLE>.pct; migration of an old table).
