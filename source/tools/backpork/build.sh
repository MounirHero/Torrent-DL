#!/bin/sh
# BackPork (BestPig, GPL-3.0, https://github.com/BestPig/BackPork) -> assets/payloads/ps5-backpork.elf
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -Wl,-s -o ../../assets/payloads/ps5-backpork.elf main.c -lkernel_sys -lSceSystemService -lSceSysCore
ls -la ../../assets/payloads/ps5-backpork.elf
