#!/bin/sh
set -e; cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -w -I"$SDK/target/include" src/musictest.c -o ../../assets/payloads/musictest.elf -lkernel_sys 2>&1 | head -10
ls -la ../../assets/payloads/musictest.elf
