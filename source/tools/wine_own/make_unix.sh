. /home/claude/toolchain/env.sh
export PATH=/home/claude/gnutools/bin:/home/claude/toolchain/llvm18/bin:$PATH
R=/home/claude/pw/src/prospero-win-ed9b76677fdd11c072246a23c1924379c19cfc0f
SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
W=/home/claude/wbuild
B=$W/ps5
mkdir -p $W/ps5lib $W/heap
for l in libm libpthread; do [ -f $W/ps5lib/$l.a ] || $SDK/bin/llvm-ar rcs $W/ps5lib/$l.a; done
heap=""; dmem=""
for u in pw_wine_heap pw_wine_heap_libc; do $SDK/bin/prospero-clang -std=c11 -O2 -Wall -Wextra -Werror -fPIC -c $R/wine/ps5/$u.c -o $W/heap/$u.o && heap="$heap $W/heap/$u.o"; done
for u in pw_wine_dmem pw_wine_dmem_ps5; do $SDK/bin/prospero-clang -std=c11 -O2 -Wall -Wextra -Werror -fPIC -c $R/wine/ps5/$u.c -o $W/heap/$u.o && dmem="$dmem $W/heap/$u.o"; done
base="-L$W/ps5lib -lunwind -Wl,--warn-unresolved-symbols"
: > $W/make.log
for step in "dlls/ntdll/ntdll.so|$heap $dmem" "server/wineserver|$heap" "dlls/win32u/win32u.so|"; do
  t=${step%%|*}; o=${step#*|}
  rm -f $B/$t
  make -C $B -k -j1 LDFLAGS="$o $base" "$t" >> $W/make.log 2>&1
  echo "TARGET $t RC=$?" >> $W/make.log
done
echo ALLDONE >> $W/make.log
