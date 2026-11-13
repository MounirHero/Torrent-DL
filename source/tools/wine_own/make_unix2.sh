. /home/claude/toolchain/env.sh
export PATH=/home/claude/gnutools/bin:/home/claude/toolchain/llvm18/bin:$PATH
W=/home/claude/wbuild; B=$W/ps5
base="-L$W/ps5lib -lunwind -Wl,--warn-unresolved-symbols"
for t in dlls/ws2_32/ws2_32.so dlls/crypt32/crypt32.so dlls/dwrite/dwrite.so dlls/winebus.sys/winebus.so dlls/opengl32/opengl32.so; do
  rm -f $B/$t
  make -C $B -k -j1 LDFLAGS="$base" "$t" >> $W/make.log 2>&1
  echo "TARGET $t RC=$?" >> $W/make.log
done
make -C $B include/audioclient.h include/mmdeviceapi.h include/devicetopology.h include/propsys.h include/propidl.h include/objidl.h include/objidlbase.h include/unknwn.h include/wtypes.h include/oaidl.h >> $W/make.log 2>&1
echo "HEADERS RC=$?" >> $W/make.log
echo ALLDONE2 >> $W/make.log
