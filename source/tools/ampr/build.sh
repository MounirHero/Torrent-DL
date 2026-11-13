#!/bin/sh
# PS Play: builds the AMPR LZ4 compression helper payload -> assets/payloads/ppampr.elf
# (the LZ4 Game Compressor backend in its own process, as the original runs it; see ppampr.cpp)
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
LZ=../../third_party/src/lz4gc
OUT=../../assets/payloads
OBJ=${TMPDIR:-/tmp}/ppampr-obj
INC="-I$LZ/ampr-ps5/src -I$LZ/ampr-native/reference/external/ampr_emu/include -I$LZ/ampr-native/reference/external/ampr_emu/third_party/lz4/lib -I$LZ/ampr-native/third_party/lz4"
mkdir -p "$OUT" "$OBJ"
export PS5_PAYLOAD_SDK=$SDK
"$SDK/bin/prospero-clang++" -O2 -std=c++17 -fexceptions -w $INC -c "$LZ/ampr-ps5/src/ampr_backend.cpp" -o "$OBJ/ampr_backend.o"
"$SDK/bin/prospero-clang++" -O2 -std=c++17 -fexceptions -Wall -Wextra $INC -c ppampr.cpp -o "$OBJ/ppampr.o"
"$SDK/bin/prospero-clang" -O2 -w $INC -c "$LZ/ampr-native/reference/external/ampr_emu/third_party/lz4/lib/lz4.c" -o "$OBJ/lz4.o"
"$SDK/bin/prospero-clang" -O2 -w $INC -c "$LZ/ampr-native/third_party/lz4/lz4hc.c" -o "$OBJ/lz4hc.o"
"$SDK/bin/prospero-clang++" "$OBJ/ppampr.o" "$OBJ/ampr_backend.o" "$OBJ/lz4.o" "$OBJ/lz4hc.o" -o "$OUT/ppampr.elf" -lkernel_sys
ls -la "$OUT/ppampr.elf"
