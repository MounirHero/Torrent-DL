# PS4 fake packages (src/ppcore/pp_fpkg.c) — PS Play v1.005 b37
Reads a PS4 fPKG (passcode-derived keys) and writes its inner PFS image, which pp_tree_extract() unpacks.
EKPFS = SHA256( SHA256(BE32(1)) || SHA256(content ID padded to 48 bytes) || passcode ) — found by trying the plausible
shapes on two real fPKGs (PS2 emulator "empty" templates, UP9000-LIBR12347 / LIBR12352): exactly one decrypts the inode
table. The rest of the chain is MkPFS's (pfs.py): keys = HMAC-SHA256(EKPFS, LE32(1)||seed) -> tweak [0:16], data
[16:32]; AES-128-XTS, 0x1000 sectors from block_size/0x1000, tweak = LE64(sector); signed inodes S32 0x2C8 / S64 0x310;
the single file is PFSC.
Checks run: the C reader (self-contained AES/XTS/SHA-256/HMAC) == a Python prototype using `cryptography` (AES-XTS),
byte for byte, on both packages; PS Play's reader extracts the inner image (22 files: eboot.bin, config-emu-ps4.txt,
lua_include, ps2-emu-compiler.self, sce_module...); a wrong passcode fails with "wrong key", leaving no file; PS5
compile clean, libc only.
    gcc -I src -I src/ppcore -o t tools/fpkg/fpkg_host_test.c src/ppcore/pp_fpkg.c -lz ; ./t <pkg> inner.ffpfs
The sample packages are NOT in the project (Sony's emulator).

# PS4 fake package BUILDER (src/ppcore/pp_pkg_build.c) — PS Play v1.005 b95
C port of LibOrbisPkg (maxton, LGPL-3.0): PkgBuilder, PfsBuilder (inner unsigned PFS, outer signed + XTS PFS), entries,
ENTRY_KEYS / IMAGE_KEY (deterministic MT19937 padding, RSA-2048), fake RIF license.dat + license.info, PlayGo chunk dat /
sha / manifest, param.sfo + PUBTOOLINFO/PUBTOOLVER, keystone, digests, header signature. Keys: pp_pkg_keys.h, generated
from Util/Keys.cs. The open equivalent of "orbis-pub-cmd img_create", which PS-Classics-fPKG-Builder (SvenGDK) runs.
Addition: blocks of `extra` files with compress=1 (GP4 pfs_compression="enable") are zlib-compressed in pfs_image.dat.
Extras can come from a reader callback (CHD discs, pp_chd_read_iso / _bin), so nothing is extracted first.
Checks run (b95):
    gcc -O2 -I src/ppcore -o pkgb tools/fpkg/pkgbuild_host_test.c src/ppcore/pp_pkg_build.c -lz -lpthread
    ./pkgb <app> out.pkg <time> 1 image/disc01.iso=<iso>:z   (compat = no compression)
    LibOrbisPkg itself on .NET 8 (harness: Program.cs building the same FSDir tree, PkgBuilder.Write) -> cmp: IDENTICAL,
      twice (incl. a flat-path-table hash collision, a 130 MB file = doubly indirect signature blocks, a body > 0x7E000)
    compressed build: LibOrbisPkg PkgValidator 30/30 OK, LibOrbisPkg PfsReader/PFSCReader extract every file identical;
      PS Play's pp_fpkg reader gives the same inner image for the compressed and the LibOrbisPkg-identical packages.
Console test still to do: install (needs an fPKG-capable HEN) and run.
