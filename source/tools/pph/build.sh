#!/bin/sh
# Builds PS Play HEN (PPH) — the resident overlay daemon.
# GPL-3.0-or-later (based on OnionHEN by LightningMods / Lightning & Team)
# Usage: sh build.sh   (or: PS5_PAYLOAD_SDK=... sh build.sh)
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-$(pwd)/../../.deps/native/ps5-payload-sdk}
CXX="$SDK/bin/prospero-clang++"
OH=/tmp/oh/onionHEN-main/source
COMMON=./common/onion
OUT=/home/claude/ps5-homebrew-ui/assets/payloads
mkdir -p build "$OUT"

INCS="-I$SDK/target/include -I/home/claude/ps5-homebrew-ui/tools/pph/common -I$COMMON -I$OH/include -I$OH/libonion_proc/include"
echo "=== 1/2  shellui module (pph_shellui.elf, injected into SceShellUI) ==="
cd build
$CXX -O2 -std=gnu++20 -Wall -Wno-unused-function -Wno-unused-variable \
    $INCS -I../shellui \
    ../shellui/pph_shellui.cpp ../shellui/pph_hooks.cpp \
    -nostartfiles -shared -fPIC -Wl,-e,pph_shellui_entry \
    -lkernel_sys -lSceUserService -lpthread \
    -o pph_shellui.elf
ls -la pph_shellui.elf
echo "=== 2/2  daemon (pph_daemon.elf, shellui embedded, ~726 KB) ==="
cat > embed_shellui.s << 'ASM'
.section .rodata
.global pph_shellui_elf_start
.global pph_shellui_elf_end
pph_shellui_elf_start:
    .incbin "pph_shellui.elf"
pph_shellui_elf_end:
ASM
"$SDK/bin/prospero-clang" -c embed_shellui.s -o embed_shellui.o
# v10.01f: the real injector (injector.c/elfldr.c/pt.c) is C and must be compiled as C, not C++.
CC="$SDK/bin/prospero-clang"
for f in injector elfldr pt; do
    $CC -O2 -std=gnu11 -w $INCS -c ../daemon/$f.c -o $f.o
done
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/proc.cpp   -o proc.o
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/ucred.cpp  -o ucred.o
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/offsets.cpp -o offsets.o
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/pph_inject.c -o pph_inject.o
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/pph_proc.c   -o pph_proc.o
$CXX -O2 -std=gnu++20 -w $INCS -c ../daemon/pph_daemon.c -o pph_daemon.o
$CC -O2 -std=gnu11 -w $INCS -c ../shellui/onion_log_impl.c -o onion_log.o
$CXX -O2 -std=gnu++20 -w \
    pph_daemon.o pph_inject.o pph_proc.o offsets.o onion_log.o \
    injector.o elfldr.o pt.o proc.o ucred.o \
    embed_shellui.o \
    -o "$OUT/pph_daemon.elf" \
    -lkernel_sys -lSceUserService -lpthread
ls -la "$OUT/pph_daemon.elf"
echo "=== PS Play HEN build complete ==="
