# PS Classics tools (PS Play v1.005, PKG Matrix) — host tests of src/ppcore/pp_classics.c, pp_chd.c, src/psplay/cover_*.hpp
    python3 tools/classics/mkiso.py         # synthetic ps2.iso (BOOT2), ps1.bin (raw 2352 + .cue), psp.iso (PARAM.SFO, ICON0, ~PSP EBOOT)
    gcc -I src/ppcore -o ccli tools/classics/ccli.c src/ppcore/pp_classics.c src/ppcore/pp_chd.c <libchdr objs> -lz && ./ccli ps2.iso
    gcc -I src/ppcore -o bcli tools/classics/bcli.c src/ppcore/pp_classics.c ...                                   # app folder build
    g++ -std=c++20 -I src -o ct tools/classics/cover_test.cpp src/gfx/font.cpp -lz                                    # icon/pic/generated art
Layout and process = PS-Classics-fPKG-Builder (SvenGDK): app folder staged WITHOUT the disc, the disc added as a GP4
orig_path file with pfs_compression, then "img_create" -> here pp_pkg_build (LibOrbisPkg port) -> <CONTENT_ID>-A0100-V0100.pkg
(PS2 content ID tail: disc ID + "0000001", as the original). The emulator templates are Sony's and come from the user's own
Classics. CHD (b95, pp_chd.c over the eboot's libchdr): chdman createcd / createdvd; checked with chdman-made CHDs:
PS1 MODE2_RAW -> BIN identical, PS2 DVD and PS2 CD (MODE1/2048) -> ISO identical, PS1 data + audio (pregap) -> data
track identical, audio tracks counted, not exported. Still missing (as before): PS1 CDDA .toc (cue2toc), LibCrypt patch,
PS2 per-game configs / widescreen patches from the original's databases, PSP EBOOT decryption.
