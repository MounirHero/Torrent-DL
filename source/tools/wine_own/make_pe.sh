. /home/claude/toolchain/env.sh
export PATH=/home/claude/wbuild/xbin:/home/claude/gnutools/bin:/home/claude/toolchain/llvm18/bin:$PATH
W=/home/claude/wbuild; B=$W/ps5; OUT=$W/pe
: > $W/pe.log
for arch in x86_64 i386; do
  mkdir -p $OUT/$arch-windows
  mods="ntdll win32u kernelbase gdi32 setupapi ntoskrnl.exe winebus.sys xinput1_1 xinput1_2 xinput1_3 xinput1_4 xinputuap rtworkq quartz"
  [ $arch = x86_64 ] && mods="$mods wow64 wow64win"
  for m in $mods; do [ -f $OUT/$arch-windows/$m.dll ] && continue;
    f=$m; case $m in *.*) ;; *) f=$m.dll ;; esac
    t=dlls/$m/$arch-windows/$f
    make -C $B -k -j1 "${arch}_CFLAGS=-g -O2" "$t" >> $W/pe.log 2>&1; rc=$?
    [ -f $B/$t ] && cp $B/$t $OUT/$arch-windows/
    echo "PE $arch $m RC=$rc $(df -h / | tail -1 | awk '{print $4}')" >> $W/pe.log
  done
done
echo PEDONE >> $W/pe.log
