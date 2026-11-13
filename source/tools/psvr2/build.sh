#!/bin/sh
# PS Play: builds PSVR2 enabler payloads -> assets/payloads/psvr2_*.elf
# Fix: usa ld.bfd come backend lld e ripara la catena ldscripts.
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk}
OUT=../../assets/payloads
mkdir -p "$OUT"

# Ripara la catena lld -> ld.bfd se necessario
LLVM_BIN=$("$SDK/bin/prospero-llvm-config" --bindir 2>/dev/null || echo "")
if [ -n "$LLVM_BIN" ]; then
    # prospero-llvm-config accanto a clang:
    [ -f "$LLVM_BIN/prospero-llvm-config" ] || cp "$SDK/bin/prospero-llvm-config" "$LLVM_BIN/prospero-llvm-config" 2>/dev/null || true
    # ldscripts nella dir padre di llvm_bin:
    LLVM_PARENT=$(dirname "$LLVM_BIN")
    mkdir -p "$LLVM_PARENT/ldscripts" 2>/dev/null || true
    [ -f "$LLVM_PARENT/ldscripts/elf_x86_64.x" ] || ln -sf "$SDK/ldscripts/elf_x86_64.x" "$LLVM_PARENT/ldscripts/elf_x86_64.x" 2>/dev/null || true
    # Se lld e' uno script (<100B), sostituiscilo con il wrapper ld.bfd
    LLD="$LLVM_BIN/lld"
    LLD_SIZE=$(wc -c < "$LLD" 2>/dev/null || echo 999999)
    if [ "$LLD_SIZE" -lt 100 ] && [ -x /usr/bin/ld.bfd ]; then
        cat > /tmp/_lld_src.c << 'CSRC'
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
int main(int argc,char**argv){
    char**a=malloc((argc+2)*sizeof(char*));int j=0;
    a[j++]="/usr/bin/ld.bfd";
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"-mllvm")&&i+1<argc){i++;continue;}
        a[j++]=argv[i];
    }
    a[j]=NULL;execv("/usr/bin/ld.bfd",a);return 1;
}
CSRC
        gcc -O0 -o "$LLD" /tmp/_lld_src.c 2>/dev/null || true
    fi
fi

CC="$SDK/bin/prospero-clang"
FLAGS="-O2 -std=gnu11 -Wno-unused-variable -I$SDK/target/include -I$SDK/target/include/ps5 -lkernel_sys -lSceSystemService"
$CC $FLAGS psvr2_probe.c  -o "$OUT/psvr2_probe.elf"  && echo "psvr2_probe.elf OK"
$CC $FLAGS psvr2_enable.c -o "$OUT/psvr2_enable.elf" && echo "psvr2_enable.elf OK"
ls -la "$OUT"/psvr2_*.elf
