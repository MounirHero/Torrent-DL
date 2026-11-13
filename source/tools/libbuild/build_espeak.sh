#!/bin/bash
# Builds libespeak-ng.a for the PS5 (synthesis + Klatt; no async, sonic, pcaudio, mbrola, speechplayer).
# ctype: FreeBSD's ctype/wctype macros (isspace, iswalpha, towlower...) read the rune-locale tables
# (___runetype, __getCurrentRuneLocale) that the PS5 does not provide. A header forced into every file
# includes ctype.h and wctype.h and #undefs the macros, so the code calls the libc functions (all exported
# by libSceLibcInternal). (_DONT_USE_CTYPE_INLINE_ does not work: it breaks xlocale/_ctype.h.)
# usage: build_espeak.sh <espeak-ng-source-dir> <output-dir>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; OUT=$2; mkdir -p "$OUT/obj" "$OUT/include/espeak-ng" "$OUT/cfg"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
printf '#define PACKAGE_VERSION "1.52"\n#define USE_ASYNC 0\n#define USE_LIBSONIC 0\n#define USE_LIBPCAUDIO 0\n#define USE_MBROLA 0\n#define USE_KLATT 1\n#define USE_SPEECHPLAYER 0\n#define HAVE_MKSTEMP 1\n' > "$OUT/cfg/config.h"
printf '#pragma once\n#include <sys/endian.h> /* PS5/FreeBSD keeps endian.h in sys/ */\n' > "$OUT/cfg/endian.h"
{ printf '#pragma once\n#include <ctype.h>\n#include <wctype.h>\n'
  for f in isalnum isalpha isblank iscntrl isdigit isgraph islower isprint ispunct isspace isupper isxdigit tolower toupper \
           iswalnum iswalpha iswblank iswcntrl iswdigit iswgraph iswlower iswprint iswpunct iswspace iswupper iswxdigit towlower towupper; do
      printf '#undef %s\n' $f; done; } > "$OUT/cfg/ctype_calls.h"
FLAGS="-std=gnu11 -O2 -w -ffunction-sections -fdata-sections -DNDEBUG -DHAVE_CONFIG_H -include $OUT/cfg/ctype_calls.h -I$OUT/cfg -I$S/src/include -I$S/src/libespeak-ng -I$S/src/ucd-tools/src/include"
n=0
for f in $(ls "$S"/src/libespeak-ng/*.c | grep -vE 'mbrowrap|synth_mbrola|sPlayer|compilembrola') "$S"/src/ucd-tools/src/*.c; do
    $CC $FLAGS -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1))
done
rm -f "$OUT/libespeak-ng.a"; ${AR:-llvm-ar} rcs "$OUT/libespeak-ng.a" "$OUT"/obj/*.o
cp "$S"/src/include/espeak-ng/*.h "$OUT/include/espeak-ng/"
echo "libespeak-ng.a: $n objects"
