#!/usr/bin/env bash
# Build ppcast.elf (the cast-to-PS5 bridge: AirPlay now, Chromecast later). GPL-3.0: a separate program, not linked into PS Play's eboot.
# Needs: the PS5 payload SDK, libcrypto/libssl (in the pacbrew sysroot we already use) and libplist. libplist is NOT in
# the MirrorPSX archive (it lives in its reference/ folder); fetch it once into tools/ppairplay/libplist (LGPL-2.1):
#   git clone --depth 1 https://github.com/libimobiledevice/libplist tools/ppairplay/libplist
# then run this script. It prints exactly what is missing instead of guessing.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-/tmp/ppairplay_build}"
SDK="${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK}"
PACBREW="$HERE/../../.deps/pacbrew/v0.40.2/sysroot/user/homebrew"
mkdir -p "$OUT"

need() { [ -e "$1" ] || { echo "ppairplay: missing $1 - $2"; MISS=1; }; }
MISS=0
need "$PACBREW/lib/libcrypto.a" "crypto (pacbrew)"
need "$PACBREW/lib/libssl.a" "ssl (pacbrew)"
need "$PACBREW/lib/libavcodec.a" "avcodec (pacbrew) - AirPlay audio decode"
need "$HERE/libplist/src" "clone libplist into tools/ppcastbridge/libplist (see README)"
[ "$MISS" = 1 ] && { echo "ppairplay: cannot build yet - install the items above"; exit 2; }

UX="$HERE/uxplay_lib"
CC="$SDK/bin/prospero-clang"
CFLAGS="-O2 -w -DMIRROR_PS5 -DSYS_ENDIAN_H -DPLIST_210 -DPLIST_230 -DNOHOLD -DPPCAST_CHROMECAST -DOPENSSL_API_COMPAT=0x10101000L -I$UX -I$UX/playfair -I$UX/llhttp -I$UX/mdnsd -I$HERE/libplist/include -I$PACBREW/include -I$HERE/src"
L="$PACBREW/lib"
# libavcodec as the app links it (its registry pulls every codec library it was built with)
AVLIBS="$L/libavcodec.a $L/libswresample.a $L/libavutil.a $L/libx264.a $L/liblzma.a $L/libzstd.a $L/libwebp.a $L/libwebpmux.a $L/libsharpyuv.a $L/libvpx.a $L/libopus.a $L/libtheoradec.a $L/libtheoraenc.a $L/libtheora.a $L/libogg.a $L/libvorbis.a $L/libmp3lame.a $L/libbz2.a $L/libiconv.a $L/libz.a"
# plist (LGPL-2.1): every source of src/ plus libcnary's tree (cnary.c is its test program)
PLIST_OBJ=""
PINC="-I$HERE/src -I$HERE/libplist/include -I$HERE/libplist/src -I$HERE/libplist/libcnary/include -DHAVE_CONFIG_H=1 -DPACKAGE_STRING=\"libplist\" -D_GNU_SOURCE"
for f in "$HERE"/libplist/src/*.c "$HERE"/libplist/libcnary/node.c "$HERE"/libplist/libcnary/node_list.c; do
  o="$OUT/plist_$(basename "$f" .c).o"
  "$CC" -O2 -std=gnu11 -w $PINC -c "$f" -o "$o"; PLIST_OBJ="$PLIST_OBJ $o"
done
# uxplay + our glue
OBJ=""
for f in "$UX"/*.c "$UX"/playfair/*.c "$UX"/llhttp/*.c "$UX"/mdnsd/*.c "$HERE/src/airplay.c" "$HERE/src/chromecast.c" "$HERE/src/miracast.c" "$HERE/src/main.c" "$HERE/src/numeric_address.c"; do
  o="$OUT/$(echo "$f" | md5sum | cut -c1-12).o"
  "$CC" $CFLAGS -c "$f" -o "$o"; OBJ="$OBJ $o"
done
"$CC" $OBJ $PLIST_OBJ $AVLIBS "$PACBREW/lib/libssl.a" "$PACBREW/lib/libcrypto.a" $AVLIBS -lkernel_sys -o "$OUT/ppcast.elf"
echo "ppcast.elf built: $OUT/ppcast.elf"
