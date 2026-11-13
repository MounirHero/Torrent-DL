#!/bin/bash
# Builds libvncclient.a for the PS5 (the client half of LibVNCServer: RFB protocol, auth incl. VNC
# password (d3des), encodings raw/copyrect/rre/corre/hextile/zlib/tight/zrle/ultra/trle, no TLS/SASL).
# zlib and jpeg come from the PacBrew sysroot (already linked by the app).
# usage: build_libvncclient.sh <libvncserver-source-dir> <output-dir>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; OUT=$2; mkdir -p "$OUT/obj" "$OUT/include/rfb"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
# rfbconfig.h: features on, and the "type already defined by the system" checks ON (size_t, pid_t ...)
sed -E 's/#cmakedefine (LIBVNCSERVER_(HAVE_(DIRENT_H|FCNTL_H|GETTIMEOFDAY|GETHOSTBYNAME|GETHOSTNAME|INET_NTOA|MEMMOVE|MEMSET|SELECT|SOCKET|STRCHR|STRCSPN|STRDUP|STRERROR|STRSTR|LIBJPEG|LIBPNG|LIBPTHREAD|LIBZ|NETINET_IN_H|SYS_ENDIAN_H|SYS_SOCKET_H|SYS_STAT_H|SYS_TIME_H|SYS_TYPES_H|SYS_UIO_H|UNISTD_H|VPRINTF)|ALLOW24BPP))/#define \1 1/; s/#cmakedefine ([A-Z_0-9]+).*/\/* #undef \1 *\//; s/@[A-Za-z_]+@/0/g' \
    "$S/include/rfb/rfbconfig.h.cmakein" > "$OUT/include/rfb/rfbconfig.h"
sed -i -E 's#/\* \#undef (HAVE_LIBVNCSERVER_[A-Z_]+) \*/#\#define \1 1#' "$OUT/include/rfb/rfbconfig.h"
FLAGS="-std=gnu11 -O2 -w -ffunction-sections -fdata-sections -DNDEBUG -I$OUT/include -I$S/include -I$S/src -I$S/src/common -I$S/src/libvncclient -I$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include"
C=$S/src/libvncclient; M=$S/src/common
n=0
for f in $C/cursor.c $C/listen.c $C/rfbclient.c $C/sockets.c $C/tls_none.c $C/vncviewer.c \
         $M/minilzo.c $M/d3des.c $M/vncauth.c $M/crypto_included.c $M/sha1.c $M/sockets.c $M/turbojpeg.c; do
    $CC $FLAGS -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1))
done
rm -f "$OUT/libvncclient.a"; ${AR:-llvm-ar} rcs "$OUT/libvncclient.a" "$OUT"/obj/*.o
cp "$S"/include/rfb/rfbclient.h "$S"/include/rfb/rfbproto.h "$S"/include/rfb/keysym.h "$S"/include/rfb/threading.h "$OUT/include/rfb/" 2>/dev/null || true
cp "$S"/include/rfb/*.h "$OUT/include/rfb/" 2>/dev/null || true
echo "libvncclient.a: $n objects"
