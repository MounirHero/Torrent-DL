#!/bin/bash
# Builds libmoonlight.a for the PS5: moonlight-common-c + its own ENet fork (enet/, NOT PacBrew's libenet:
# the fork changes the API/ABI) + nanors (Reed-Solomon FEC, nanors/ and nanors/deps/obl). OpenSSL from PacBrew.
# nanors: oblas_common.h gets a one-line switch (OBLAS_NO_SIMD) - its x86 path uses AVX-512 types the
# PS5 compiler headers lack; the portable C path is enough for packet-loss recovery.
# usage: build_moonlight.sh <moonlight-common-c-dir with enet/ and nanors/ filled> <output-dir>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; OUT=$2; mkdir -p "$OUT/obj" "$OUT/include"
O=$S/nanors/deps/obl/oblas_common.h
grep -q OBLAS_NO_SIMD "$O" || sed -i 's|^#if defined(__x86_64__) \|\| defined(_M_X64) \|\| defined(__i386__) \|\| defined(_M_IX86)$|#if !defined(OBLAS_NO_SIMD) \&\& (defined(__x86_64__) \|\| defined(_M_X64) \|\| defined(__i386__) \|\| defined(_M_IX86)) /* PS5: OBLAS_NO_SIMD */|' "$O"
grep -q OBLAS_NO_SIMD "$O"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
H=$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include
FLAGS="-std=gnu11 -O2 -w -ffunction-sections -fdata-sections -DNDEBUG -D_GNU_SOURCE -DOBLAS_NO_SIMD \
 -DHAS_FCNTL=1 -DHAS_POLL=1 -DHAS_GETADDRINFO=1 -DHAS_GETNAMEINFO=1 -DHAS_INET_PTON=1 -DHAS_INET_NTOP=1 -DHAS_MSGHDR_FLAGS=1 -DHAS_SOCKLEN_T=1 \
 -include pthread.h -include pthread_np.h -Dpthread_setname_np=pthread_set_name_np \
 -I$S/src -I$S/enet/include -I$S/nanors -I$S/nanors/deps -I$S/nanors/deps/obl -I$H"
n=0
for f in "$S"/src/*.c $(ls "$S"/enet/*.c | grep -v win32.c) "$S/nanors/rs.c" "$S/nanors/deps/obl/oblas_common.c" "$S/nanors/deps/obl/oblas_lite.c"; do
    $CC $FLAGS -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1))
done
rm -f "$OUT/libmoonlight.a"; ${AR:-llvm-ar} rcs "$OUT/libmoonlight.a" "$OUT"/obj/*.o
cp "$S/src/Limelight.h" "$OUT/include/"
echo "libmoonlight.a: $n objects"
