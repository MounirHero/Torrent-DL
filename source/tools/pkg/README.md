# PKG tools (PS Play v1.005) — host tests of src/ppcore/pp_pkg.c + pp_hash.c
    gcc -O2 -I src/ppcore -o /tmp/pcli tools/pkg/pcli.c src/ppcore/pp_pkg.c src/ppcore/pp_hash.c
    /tmp/pcli some.pkg [deep] [extract_dir]      # header, entries, digest checks (deep = whole PFS), plain extraction
    python3 tools/pkg/mkpkg.py                   # synthetic /tmp/pkgt/ps4.pkg (SHA-256) and ps5.pkg (FIH + SHA3-256 entries)
    gcc -O2 -I src/ppcore -o /tmp/hcli tools/pkg/hcli.c src/ppcore/pp_hash.c   # SHA-256 / SHA3-256 vs hashlib
The synthetic packages follow LibOrbisPkg's PkgReader/PkgValidator rules; the real proof is a REAL package whose
digests all check OK on the console (any layout mistake makes them fail).
