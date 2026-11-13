#!/bin/bash
# Builds librcheevos.a for the PS5 (rc_client with hashing, rhash, rapi, rc_libretro).
# usage: build_rcheevos.sh <rcheevos-source-dir> <output-dir> <dir containing libretro.h>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; OUT=$2; LR=$3; mkdir -p "$OUT/obj" "$OUT/include"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
FLAGS="-std=gnu11 -O2 -w -ffunction-sections -fdata-sections -DRC_CLIENT_SUPPORTS_HASH -DNDEBUG -I$S/include -I$S/src -I$LR"
n=0
for f in $(find "$S/src" -name '*.c'); do $CC $FLAGS -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1)); done
rm -f "$OUT/librcheevos.a"; ${AR:-llvm-ar} rcs "$OUT/librcheevos.a" "$OUT"/obj/*.o
cp "$S"/include/*.h "$OUT/include/"; cp "$S/src/rc_libretro.h" "$OUT/include/"
echo "librcheevos.a: $n objects"
