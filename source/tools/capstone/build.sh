#!/bin/sh
# capstone 5.0.9 (BSD-3, https://www.capstone-engine.org; the version ps5bp pins), x86 only, static:
#   third_party/prebuilt/capstone/lib/libcapstone_x86.a       PS5 (prospero-clang, the app's C flags)
#   /tmp/capstone_host/libcapstone_x86.a                       host (gcc) - for tools/backport tests
set -e
cd "$(dirname "$0")/../.."
SRC=third_party/src/capstone-5.0.9
FILES="cs.c Mapping.c MCInst.c MCInstrDesc.c MCRegisterInfo.c SStream.c utils.c arch/X86/X86Disassembler.c arch/X86/X86DisassemblerDecoder.c arch/X86/X86InstPrinterCommon.c arch/X86/X86IntelInstPrinter.c arch/X86/X86Mapping.c arch/X86/X86Module.c"
DEFS="-DCAPSTONE_HAS_X86 -DCAPSTONE_USE_SYS_DYN_MEM -DCAPSTONE_X86_ATT_DISABLE"
build() {   # $1 compiler command (may be several words), $2 output dir, $3.. extra flags
    cc=$1; out=$2; shift 2
    mkdir -p "$out/obj"; rm -f "$out"/obj/*.o
    for f in $FILES; do $cc -O2 -std=gnu11 $DEFS -I$SRC/include -I$SRC "$@" -c $SRC/$f -o "$out/obj/$(basename $f .c).o"; done
}
build gcc /tmp/capstone_host -fPIC -w
ar rcs /tmp/capstone_host/libcapstone_x86.a /tmp/capstone_host/obj/*.o
PS5CC=$(cat tools/capstone/ps5_cc.txt)        # the app's own compiler command (tooling/prospero-clang18 wrapper)
PS5FLAGS=$(cat tools/capstone/ps5_cflags.txt)  # the app's C flags (target, sysroot, codegen)
build "$PS5CC" /tmp/capstone_ps5 $PS5FLAGS -w
llvm-ar rcs third_party/prebuilt/capstone/lib/libcapstone_x86.a /tmp/capstone_ps5/obj/*.o
ls -la third_party/prebuilt/capstone/lib/libcapstone_x86.a /tmp/capstone_host/libcapstone_x86.a
