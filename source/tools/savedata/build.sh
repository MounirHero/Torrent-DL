#!/bin/sh
# pp-savedata payload (PS5 save data export / import), built with the PS5 Payload SDK like the cheat engine.
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wextra \
    -I"$SDK/target/include" src/pp_savedata.c -o "$OUT/pp-savedata.elf" -lkernel_sys -lSceFsInternalForVsh
ls -la "$OUT/pp-savedata.elf"
