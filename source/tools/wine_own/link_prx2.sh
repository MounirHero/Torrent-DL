. /home/claude/toolchain/env.sh
export LD_LIBRARY_PATH=/home/claude/toolchain/compat
R=/home/claude/pw/src/prospero-win-ed9b76677fdd11c072246a23c1924379c19cfc0f
T=/home/claude/wsrc/wine-490f6d5dcbb2a5047345b8af88d114bbcaad69a8
SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
TOOL=/home/claude/ps5-homebrew-ui/build/host/ps5-native-tool
PIE=/home/claude/ps5-homebrew-ui/tooling/native/ps5-pie.ld
PB=/home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/lib
W=/home/claude/wbuild; B=$W/ps5; PRX=$W/prx
FREETYPE_EXPORTS="FT_Activate_Size FT_Done_Face FT_Done_FreeType FT_Done_Glyph FT_Done_Size  FT_Get_Glyph FT_Get_Kerning FT_Glyph_Copy FT_Glyph_Get_CBox FT_Glyph_Transform FT_New_Size  FT_Outline_Copy FT_Outline_Decompose FT_Outline_Done FT_Outline_EmboldenXY FT_Outline_New  FT_Get_Char_Index FT_Get_First_Char FT_Get_Next_Char  FT_Get_Sfnt_Name FT_Get_Sfnt_Name_Count FT_Get_Sfnt_Table FT_Get_TrueType_Engine_Type  FT_Get_WinFNT_Header FT_Init_FreeType FT_Library_SetLcdFilter FT_Library_Version  FT_Load_Glyph FT_Load_Sfnt_Table FT_Matrix_Multiply FT_MulDiv FT_MulFix FT_New_Face  FT_New_Memory_Face FT_Outline_Embolden FT_Outline_Get_Bitmap FT_Outline_Get_CBox  FT_Outline_Transform FT_Outline_Translate FT_Property_Set FT_Render_Glyph FT_Set_Charmap  FT_Set_Pixel_Sizes FT_Vector_Length FT_Vector_Transform FT_Vector_Unit"
G() { python3 $R/tools/gen_prx_descriptor.py "$@"; }
for m in ws2_32 crypt32 dwrite winebus opengl32 wowprospero wineps5 xinput; do G $PRX/obj/${m}_desc.c __wine_unix_call_funcs __wine_unix_call_wow64_funcs; done
G $PRX/obj/wowprospero_desc.c __wine_unix_call_funcs
G $PRX/obj/libfreetype_desc.c $FREETYPE_EXPORTS
for m in ws2_32 crypt32 dwrite winebus opengl32 wowprospero wineps5 xinput libfreetype; do $SDK/bin/prospero-clang -std=c11 -O2 -Wall -Wextra -Werror -fPIC -I$R/wine/ps5 -c $PRX/obj/${m}_desc.c -o $PRX/obj/${m}_desc.o || echo DESCFAIL $m; done
(cd $PRX/obj && $SDK/bin/llvm-ar x $SDK/target/lib/libc.a emutls.o) || echo NOEMUTLS
$SDK/bin/prospero-clang -std=c11 -O2 -Wall -Wextra -Werror -fPIC -c $R/wine/ps5/pw_ws2_32_libc.c -o $PRX/obj/pw_ws2_32_libc.o || echo WSFAIL
link_objects() { python3 - "$W/make.log" "$1" << 'PY'
import shlex, sys
text = open(sys.argv[1], errors="replace").read().replace("\\\n", " ")
lines = [l for l in text.splitlines() if f"-o {sys.argv[2]} " in l]
if lines: print(" ".join(a for a in shlex.split(lines[-1]) if a.endswith(".o") and not a.startswith("/")))
PY
}
link_prx() { name=$1; objects=; [ "$2" = - ] || objects=$(link_objects $2); log=$PRX/$name.link.log; stubs=""; for m in ${4:-}; do stubs="$stubs --stub $m"; done
  (cd $B && $SDK/bin/prospero-lld --shared -Bsymbolic -T $PIE -T $R/wine/ps5/prx_eh_frame.ld --eh-frame-hdr -soname $name.prx -z defs --warn-unresolved-symbols -L$W/ps5lib -o $PRX/$name.shared.elf $objects $3 ${4:-} $SDK/target/lib/libunwind.a --as-needed $SDK/target/lib/*.so) > $log 2>&1 && \
  $TOOL link --module --in $PRX/$name.shared.elf --out $PRX/$name.elf --stub-dir $SDK/target/lib $stubs --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name $name.prx >> $log 2>&1 && \
  $TOOL self --sign --in $PRX/$name.elf --out $PRX/sce_module/$name.prx >> $log 2>&1 && echo "PRX $name OK" || echo "PRX $name FAIL: $(grep -m2 -E 'error|require|no public|lacks' $log)"
}
N=$PRX/ntdll.shared.elf; U=$PRX/win32u.shared.elf
# wowprospero: the IA-32 DBT for 32-bit programs
wow=""
for u in wine/wowprospero/unix.c src/pw_x86_engine.c src/pw_x86_block.c src/pw_x86_cache.c src/pw_x86_hostexec.c src/pw_x86_reencode.c src/pw_x87.c src/pw_guest_fp.c src/pw_vm.c src/pw_vm_posix.c; do
  o=$PRX/obj/wow_$(basename $u .c).o
  $SDK/bin/prospero-clang -std=gnu11 -O2 -fPIC -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT -I$R/wine/wowprospero -I$B/include -I$T/include -I$R/src -I$R/include -c $R/$u -o $o || echo "WOWFAIL $u"
  wow="$wow $o"
done
link_prx wowprospero - "$wow $PRX/obj/emutls.o $PRX/obj/wowprospero_desc.o" "$N"
# libfreetype.prx from the PS5 FreeType 2.13 (pacbrew) and its png/bz2/zlib
mkdir -p $PRX/ft && (cd $PRX/ft && for a in libfreetype libpng16 libbz2 libz; do $SDK/bin/llvm-ar x $PB/$a.a; done)
link_prx libfreetype - "$PRX/obj/libfreetype_desc.o --whole-archive /home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/lib/libfreetype.a --no-whole-archive /home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/lib/libpng16.a /home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/lib/libbz2.a /home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/lib/libz.a"
# audio driver
audio=""
for u in wine/wineps5/unix.c src/pw_audio_mix.c; do o=$PRX/obj/wineps5_$(basename $u .c).o
  $SDK/bin/prospero-clang -std=gnu11 -O2 -fPIC -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT -I$B/include -I$T/include -I$T/dlls/mmdevapi -I$R/wine/ps5 -I$R/src -I$R/include -c $R/$u -o $o || echo "AUDFAIL $u"; audio="$audio $o"; done
link_prx wineps5 - "$audio $PRX/obj/wineps5_desc.o" "$N"
$SDK/bin/prospero-clang -std=gnu11 -O2 -Wall -Werror -fPIC -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT -I$T/dlls/xinput1_3 -I$B/include -I$T/include -c $T/dlls/xinput1_3/unixlib.c -o $PRX/obj/xinput_unixlib.o || echo XIFAIL
link_prx xinput1_3 - "$PRX/obj/xinput_unixlib.o $PRX/obj/xinput_desc.o" "$N"
link_prx winebus dlls/winebus.sys/winebus.so "$PRX/obj/winebus_desc.o" "$N"
link_prx opengl32 dlls/opengl32/opengl32.so "$PRX/obj/opengl32_desc.o" "$N $U"
link_prx ws2_32 dlls/ws2_32/ws2_32.so "$PRX/obj/ws2_32_desc.o $PRX/obj/pw_ws2_32_libc.o $PRX/obj/emutls.o" "$N"
link_prx crypt32 dlls/crypt32/crypt32.so "$PRX/obj/crypt32_desc.o" "$N"
link_prx dwrite dlls/dwrite/dwrite.so "$PRX/obj/dwrite_desc.o" "$N"
