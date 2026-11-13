#!/bin/bash
# Builds libwhisper.a for the PS5: whisper.cpp + ggml (CPU backend). AVX2/FMA/F16C (Zen 2). C++ with exceptions
# (whisper.cpp, gguf.cpp and ggml-backend-reg.cpp use try/throw; the app already links the unwinder).
# Linking (not just compiling) showed what is also needed: ggml-backend-meta.cpp, ggml-cpu/tiled/*.cpp,
# src/aneforge/whisper-aneforge.cpp (empty outside Apple), and the dynamic-backend helpers - replaced by
# whisper_extra/ggml-backend-dl-none.cpp (no dlopen: only the built-in CPU backend is used).
# usage: build_whisper.sh <whisper.cpp-source-dir> <output-dir>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; OUT=$2; G=$S/ggml/src; mkdir -p "$OUT/obj" "$OUT/include" "$OUT/cfg"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
printf '#pragma once\n#define GGML_VERSION "0.0.0"\n#define GGML_COMMIT "ps-play"\n' > "$OUT/cfg/ggml-version.h"
COMMON="-O2 -w -ffunction-sections -fdata-sections -DNDEBUG -D_GNU_SOURCE -DGGML_USE_CPU -DWHISPER_VERSION=\"ps-play\" -mavx2 -mfma -mf16c \
 -I$OUT/cfg -I$S/include -I$S/ggml/include -I$G -I$G/ggml-cpu -I$S/src"
n=0
for f in $G/ggml.c $G/ggml-alloc.c $G/ggml-quants.c $G/ggml-cpu/ggml-cpu.c $G/ggml-cpu/quants.c $(ls $G/ggml-cpu/arch/x86/*.c 2>/dev/null); do
    $CC -std=gnu11 $COMMON -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1)); done
for f in $G/ggml.cpp $G/ggml-backend.cpp $G/ggml-backend-reg.cpp $G/ggml-threading.cpp $G/gguf.cpp $G/ggml-opt.cpp \
         $G/ggml-cpu/ggml-cpu.cpp $G/ggml-cpu/ops.cpp $G/ggml-cpu/vec.cpp $G/ggml-cpu/repack.cpp $G/ggml-cpu/binary-ops.cpp \
         $G/ggml-cpu/unary-ops.cpp $G/ggml-cpu/traits.cpp $(ls $G/ggml-cpu/arch/x86/*.cpp 2>/dev/null) $S/src/whisper.cpp \
         $G/ggml-backend-meta.cpp $G/ggml-cpu/tiled/tiled.cpp $G/ggml-cpu/tiled/tiled-kernel.cpp $S/src/aneforge/whisper-aneforge.cpp \
         "$(dirname "$0")/whisper_extra/ggml-backend-dl-none.cpp"; do
    $CC -std=c++20 -fexceptions $COMMON -c "$f" -o "$OUT/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"; n=$((n+1)); done
rm -f "$OUT/libwhisper.a"; ${AR:-llvm-ar} rcs "$OUT/libwhisper.a" "$OUT"/obj/*.o
cp "$S/include/whisper.h" "$S"/ggml/include/ggml.h "$S"/ggml/include/ggml-cpu.h "$S"/ggml/include/ggml-backend.h "$S"/ggml/include/ggml-alloc.h "$OUT/include/" 2>/dev/null || true
echo "libwhisper.a: $n objects"
