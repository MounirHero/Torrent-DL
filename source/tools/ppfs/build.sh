#!/bin/sh
# PS Play: builds the resident file service payload (background copy + extraction) -> assets/payloads/ppfs.elf
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
PACBREW=${PACBREW_SYSROOT:-/home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wno-unused-function \
    -I"$SDK/target/include" -I"$PACBREW/include" \
    src/ppfs.c -o "$OUT/ppfs.elf" \
    -L"$PACBREW/lib" -larchive -lz -lbz2 -llzma -lzstd -lxml2 -lcrypto -lkernel_sys -lSceUserService -lpthread
ls -la "$OUT/ppfs.elf"
