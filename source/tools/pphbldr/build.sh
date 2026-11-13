#!/bin/sh
# builds pphbldr.elf (GPL-3: hbldr/pt/elfldr from ps5-payload-dev/websrv)
cd "$(dirname "$0")"; SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
PS5_PAYLOAD_SDK=$SDK "$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -Wno-unused -I"$SDK/target/include" -I. main.c hbldr.c pt.c elfldr.c -o pphbldr.elf -lkernel_sys -lSceSystemService -lSceUserService && ls -la pphbldr.elf
