# .ffpfsc packer (src/ppcore/pp_pfs_pack.c) vs MkPFS — PS Play v1.005
MkPFS (PSBrew/MkPFS, GPL-3.0, Python) is the oracle. oracle.py runs MkPFS's own `pack file` with the clock fixed and
`--compression-backend zlib --cpu-count 1` (zlib-ng/isal are not installable offline; MkPFS falls back to stdlib zlib,
the same library PS Play links), and prints the parameters MkPFS resolved (64 KiB blocks, PFS v2, case-insensitive,
zlib 7, threshold 0, min file gain 0, min compress size 64 KiB, inner name = MkPFS's rename rule).
    gcc -I src/ppcore -o pfspack_test tools/pfspack/pfspack_test.c src/ppcore/pp_pfs_pack.c -lz
    python3 tools/pfspack/oracle.py IN ref.img 1700000123 --no-adjust-output-file-extension ; ./pfspack_test IN c.img 1700000123
Results: 7/7 inputs byte-identical (compressible .ffpkg, incompressible, < 1 block, zeros, PFSC refused after a try with
the leftover bytes MkPFS keeps, title-ID and messy names) + a 540 MB input (extended PFSC offset table, header 0x20000).
PS Play's own reader extracts both MkPFS's and our .ffpfsc back to the original game folder.
