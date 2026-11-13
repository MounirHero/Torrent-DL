#!/bin/sh
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O1 -std=gnu11 -Wall -Wno-unused \
    -I"$SDK/target/include" src/wkprobe.c -o "$OUT/wkprobe.elf" -lkernel_sys 2>&1 | head -15
ls -la "$OUT/wkprobe.elf"
