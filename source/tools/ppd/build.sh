#!/bin/sh
# PS Play: builds the resident service payload -> assets/payloads/ppd.elf
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wno-unused-function -Wno-unused-variable \
    -I"$SDK/target/include" src/ppd.c -o "$OUT/ppd.elf" -lkernel_sys -lSceAudioOut -lSceUserService -lScePad -lpthread
ls -la "$OUT/ppd.elf"
