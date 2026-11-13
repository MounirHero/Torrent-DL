#!/bin/sh
# PS Play: builds assets/wine/pstest.exe (64-bit Windows, no C runtime) with clang + lld-link and generated import libs
set -e
cd "$(dirname "$0")"
L=${LLVM:-/home/claude/toolchain/llvm18/bin}
for d in kernel32 user32 gdi32; do "$L/lld-link" /lib /def:$d.def /machine:x64 /out:$d.lib; done
"$L/clang" --target=x86_64-pc-windows-msvc -O2 -ffreestanding -fno-stack-protector -fno-builtin -c wintest.c -o wintest.obj
mkdir -p ../../assets/wine
"$L/lld-link" /subsystem:windows /entry:start /nodefaultlib /machine:x64 /out:../../assets/wine/pstest.exe \
    wintest.obj kernel32.lib user32.lib gdi32.lib
ls -la ../../assets/wine/pstest.exe
