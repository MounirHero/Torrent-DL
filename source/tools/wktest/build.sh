#!/bin/sh
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wno-unused \
    -I"$SDK/target/include" src/wktest.c -o "$OUT/wktest.elf" -lkernel_sys 2>&1 | head -15
ls -la "$OUT/wktest.elf"
