#!/bin/sh
# PS Play's own Wine: official WineHQ 11.17 (490f6d5d) + the PS5 patch series (third_party/wine-ps5/patches,
# from prospero-win, LGPL) - step 2: the native PS5 side (ntdll.so, win32u.so, wineserver) as ELF objects.
# Step 1 (once): tools/wine_own/README.md (patch the tree, host tools, configure).
. /home/claude/toolchain/env.sh; export LD_LIBRARY_PATH=/home/claude/toolchain/compat; export PATH=/home/claude/gnutools/bin:$PATH
SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
PS5=/home/claude/ps5-homebrew-ui/third_party/wine-ps5/ps5
B=/home/claude/wbuild/ps5
W=/home/claude/wbuild/work; mkdir -p $W/ps5lib $W/heap
for l in libm libpthread; do [ -f $W/ps5lib/$l.a ] || $SDK/bin/llvm-ar rcs $W/ps5lib/$l.a; done
heap=""; for u in pw_wine_heap pw_wine_heap_libc; do $SDK/bin/prospero-clang -std=c11 -O2 -fPIC -c $PS5/$u.c -o $W/heap/$u.o || exit 1; heap="$heap $W/heap/$u.o"; done
dmem=""; for u in pw_wine_dmem pw_wine_dmem_ps5; do $SDK/bin/prospero-clang -std=c11 -O2 -fPIC -c $PS5/$u.c -o $W/heap/$u.o || exit 1; dmem="$dmem $W/heap/$u.o"; done
base="-L$W/ps5lib -lunwind -Wl,--warn-unresolved-symbols"
: > $W/make.log
cd $B && rm -f dlls/ntdll/ntdll.so dlls/win32u/win32u.so server/wineserver
for step in "dlls/ntdll/ntdll.so|$heap $dmem" "dlls/win32u/win32u.so|" "server/wineserver|$heap"; do
  t=${step%%|*}; o=${step#*|}
  make -C $B -k -j1 LDFLAGS="$o $base" "$t" >> $W/make.log 2>&1; echo "$t rc=$?" >> $W/make.log
done
echo BUILD_DONE >> $W/make.log
