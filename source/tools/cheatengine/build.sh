#!/bin/sh
# PS Play: builds the cheat engine helper payload -> assets/payloads/psplay-cheats.elf
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wextra \
    -I"$SDK/target/include" src/cheat_engine.c -o "$OUT/psplay-cheats.elf" -lkernel_sys -lSceSystemService
ls -la "$OUT/psplay-cheats.elf"
