#!/bin/bash
# PS Play v1.005: host builds of the .ffpkg tools, from the SAME sources the app compiles (src/ppcore/pp_ufs2_*).
#   mkffpkg      <app_dir|image.exfat> <out.ffpkg> [--title-id LAPY47000] [--volname NAME]
#   ufs2_verify  <image> <source_dir|-> [param.json]    (fsck-style; must print "OK (0 errors)")
# UFS structures: the PS5 SDK's FreeBSD headers (-nostdinc), so struct fs/cg/ufs2_dinode/direct are the real ones.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd); W=${OUT:-/tmp/ufs}; mkdir -p "$W"
SDKI=$ROOT/.deps/native/ps5-payload-sdk/target/include; GI=$(gcc -print-file-name=include)
gcc -O2 -c -nostdinc -I"$SDKI" -I"$GI" -I"$ROOT/src/ppcore" -Wall -Wno-unused -o "$W/pp_ufs2_layout.o" "$ROOT/src/ppcore/pp_ufs2_layout.c"
gcc -O2 -c -nostdinc -I"$SDKI" -I"$GI" -I"$ROOT/src/ppcore" -Wall -Wno-unused -o "$W/pp_ufs2_read.o" "$ROOT/src/ppcore/pp_ufs2_read.c"
CSI="$ROOT/third_party/prebuilt/capstone/include"
[ -f /tmp/capstone_host/libcapstone_x86.a ] || sh "$ROOT/tools/capstone/build.sh" > /dev/null   # host capstone for the backport rules
gcc -O2 -c -Wall -I"$ROOT/src/ppcore" -I"$CSI" -o "$W/pp_ufs2_src.o" "$ROOT/src/ppcore/pp_ufs2_src.c"
gcc -O2 -c -Wall -std=gnu11 -I"$ROOT/src/ppcore" -I"$CSI" -o "$W/pp_x86flow.o" "$ROOT/src/ppcore/pp_x86flow.c"
gcc -O2 -Wall -I"$ROOT/src/ppcore" -o "$W/mkffpkg" "$ROOT/tools/ffpkg/mkffpkg_cli.c" "$W/pp_ufs2_src.o" "$W/pp_ufs2_layout.o" "$W/pp_ufs2_read.o" "$W/pp_x86flow.o" /tmp/capstone_host/libcapstone_x86.a -l:libz.so.1
gcc -O2 -nostdinc -I"$SDKI" -I"$GI" -w -o "$W/ufs2_verify" "$ROOT/tools/ffpkg/ufs2_verify.c" -lc
echo "built $W/mkffpkg and $W/ufs2_verify"
