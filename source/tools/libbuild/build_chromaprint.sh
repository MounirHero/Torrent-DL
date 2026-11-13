#!/bin/bash
# Builds libchromaprint.a for the PS5 (kissfft, internal avresample, no exceptions).
# usage: build_chromaprint.sh <chromaprint-source-dir> <output-dir>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1/src; OUT=$2; mkdir -p "$OUT/obj"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
printf '#define HAVE_ROUND 1\n#define HAVE_LRINTF 1\n#define USE_INTERNAL_AVRESAMPLE 1\n#define USE_KISSFFT 1\n' > "$OUT/config.h"
FLAGS="-O2 -w -ffunction-sections -fdata-sections -DNDEBUG -DHAVE_CONFIG_H -I$OUT -I$S -I$S/3rdparty/kissfft"
for f in $(ls $S/*.cpp $S/utils/*.cpp $S/audio/*.cpp 2>/dev/null | grep -vE 'fft_lib_(avfft|avtx|fftw3|vdsp)|_test[.]cpp|ffmpeg'); do $CC -std=c++20 -fno-exceptions -fno-rtti $FLAGS -c $f -o "$OUT/obj/$(basename $f).o"; done
for f in $S/avresample/resample2.c $S/3rdparty/kissfft/kiss_fft.c $S/3rdparty/kissfft/kiss_fftr.c; do $CC -std=gnu11 $FLAGS -c $f -o "$OUT/obj/$(basename $f).o"; done
rm -f "$OUT/libchromaprint.a"
${AR:-llvm-ar} rcs "$OUT/libchromaprint.a" "$OUT"/obj/*.o
cp "$S/chromaprint.h" "$OUT/chromaprint.h"
echo "libchromaprint.a: $(ls "$OUT"/obj/*.o | wc -l) objects"
