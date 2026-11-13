. /home/claude/toolchain/env.sh
export LD_LIBRARY_PATH=/home/claude/toolchain/compat
R=/home/claude/pw/src/prospero-win-ed9b76677fdd11c072246a23c1924379c19cfc0f
SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
TOOL=/home/claude/ps5-homebrew-ui/build/host/ps5-native-tool
PIE=/home/claude/ps5-homebrew-ui/tooling/native/ps5-pie.ld
W=/home/claude/wbuild; B=$W/ps5; PRX=$W/prx
rm -rf $PRX; mkdir -p $PRX/obj $PRX/sce_module
heap="$W/heap/pw_wine_heap.o $W/heap/pw_wine_heap_libc.o"; dmem="$W/heap/pw_wine_dmem.o $W/heap/pw_wine_dmem_ps5.o"
for u in pw_wine_prx pw_wine_dl pw_wine_dl_libc pw_wine_compat pw_wine_compat_libc pw_wine_threads pw_wine_threads_libc pw_wine_sink pw_wine_cwd pw_wine_cwd_libc; do
  $SDK/bin/prospero-clang -std=gnu11 -O2 -Wall -Wextra -Werror -fPIC -c $R/wine/ps5/$u.c -o $PRX/obj/$u.o || echo "SHIMFAIL $u"
done
shims=""; for u in pw_wine_prx pw_wine_dl pw_wine_dl_libc pw_wine_compat pw_wine_compat_libc pw_wine_sink pw_wine_cwd pw_wine_cwd_libc; do shims="$shims $PRX/obj/$u.o"; done
cwd_wraps=""; for n in $(grep -o '__wrap_[a-z_]*' $R/wine/ps5/pw_wine_cwd_libc.c | sed 's/^__wrap_//' | LC_ALL=C sort -u); do cwd_wraps="$cwd_wraps --wrap=$n"; done
python3 $R/tools/gen_prx_descriptor.py $PRX/obj/ntdll_desc.c __wine_main pw_wine_dl_adopt dlopen dlsym dlerror pw_wine_heap_stats pw_wine_heap_malloc pw_wine_heap_free pw_wine_set_present_sink pw_wine_post_input pw_wine_sink_stats pw_wine_present pw_wine_next_input pw_wine_input_fd pw_wine_set_pad pw_wine_rumble pw_wine_pad pw_wine_set_rumble pw_wine_set_audio_sink pw_wine_audio_available pw_wine_audio_output __wine_virtual_stats __wine_virtual_fault_top __wine_ps5_set_output_sink __wine_ps5_memory_stats pw_cwd_set __wine_ps5_set_segv_hook __wine_ps5_set_segv_unresolved_hook pw_wine_set_display_release pw_wine_release_display --optional-from $B/dlls/ntdll/ntdll.so --nm $SDK/bin/prospero-nm --optional-export __wine_prospero_native_wow64_caps
python3 $R/tools/gen_prx_descriptor.py $PRX/obj/win32u_desc.c __wine_unix_lib_init
python3 $R/tools/gen_prx_descriptor.py $PRX/obj/wineserver_desc.c pw_wineserver_connect pw_wine_thread_register pw_wine_thread_unregister pw_wineserver_call_direct pw_wineserver_try_fast_mutex pw_wineserver_mutex_backend pw_wineserver_sync_backend pw_cwd_share_changes
for u in ntdll_desc win32u_desc wineserver_desc; do $SDK/bin/prospero-clang -std=c11 -O2 -Wall -Wextra -Werror -fPIC -I$R/wine/ps5 -c $PRX/obj/$u.c -o $PRX/obj/$u.o || echo "DESCFAIL $u"; done
link_objects() { python3 - "$W/make.log" "$1" << 'PY'
import shlex, sys
text = open(sys.argv[1], errors="replace").read().replace("\\\n", " ")
lines = [l for l in text.splitlines() if f"-o {sys.argv[2]} " in l]
if lines: print(" ".join(a for a in shlex.split(lines[-1]) if a.endswith(".o") and not a.startswith("/")))
PY
}
link_prx() { name=$1; objects=$(link_objects $2); log=$PRX/$name.link.log; stubs=""; for m in ${4:-}; do stubs="$stubs --stub $m"; done
  (cd $B && $SDK/bin/prospero-lld --shared -Bsymbolic -T $PIE -T $R/wine/ps5/prx_eh_frame.ld --eh-frame-hdr -soname $name.prx -z defs --warn-unresolved-symbols -L$W/ps5lib -o $PRX/$name.shared.elf $objects $3 ${4:-} $SDK/target/lib/libunwind.a --as-needed $SDK/target/lib/*.so) > $log 2>&1 && \
  $TOOL link --module --in $PRX/$name.shared.elf --out $PRX/$name.elf --stub-dir $SDK/target/lib $stubs --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name $name.prx >> $log 2>&1 && \
  $TOOL self --sign --in $PRX/$name.elf --out $PRX/sce_module/$name.prx >> $log 2>&1 && echo "PRX $name OK" || echo "PRX $name FAIL (see $log)"
}
link_prx ntdll dlls/ntdll/ntdll.so "$heap $dmem $shims $PRX/obj/ntdll_desc.o $cwd_wraps"
link_prx wineserver server/wineserver "$heap $PRX/obj/pw_wine_compat.o $PRX/obj/pw_wine_compat_libc.o $PRX/obj/pw_wine_threads.o $PRX/obj/pw_wine_threads_libc.o $PRX/obj/wineserver_desc.o $PRX/obj/pw_wine_cwd.o $PRX/obj/pw_wine_cwd_libc.o $cwd_wraps"
link_prx win32u dlls/win32u/win32u.so "$PRX/obj/win32u_desc.o" "$PRX/ntdll.shared.elf"
