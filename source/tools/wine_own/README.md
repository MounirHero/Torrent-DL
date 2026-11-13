# PS Play's own Wine for the PS5 (v10.02)

Official Wine (WineHQ, revision 490f6d5dcbb2a5047345b8af88d114bbcaad69a8 = Wine 11.17) + the PS5 patch series
(third_party/wine-ps5/patches, 115 patches, LGPL-2.1+, from the prospero-win project - see its NOTICE/LICENSING),
built ENTIRELY in this tree. Output: the three PS5-native Unix modules as signed PRX:
  third_party/prebuilt/wine-own/{ntdll,win32u,wineserver}.prx

## Steps (all reproduced 2026-10-25)
1. Source: tar xzf wine-490f6d5....tar.gz; apply third_party/wine-ps5/patches/*.patch in numeric order (git apply):
   all 115 apply cleanly. Stage wine-ps5/ps5/time/pw_qpc_clock.h -> dlls/ntdll/, ps5/input/pw_key_shared.h -> dlls/win32u/.
   (stage_vk_batch.py needs vk.xml 1.4.357 from Khronos - not available offline: winevulkan not built yet.)
2. Host tools: configure on Linux (gcc; bison/flex from /home/claude/gnutools/bin), `make __tooldeps__`.
   Run detached (setsid nohup): a killed make leaves 0-byte .o files - delete them before resuming.
3. PS5 configure (conf_ps5.sh): --host=x86_64-unknown-freebsd11, CC=prospero-clang, --enable-archs=i386,x86_64 with the
   host clang 18 + lld-link as PE compiler (needed: prospero-clang has no -mabi=ms), FreeType from pacbrew
   (.deps/pacbrew/.../libfreetype.a 2.13 + png/bz2/z), --with-wine-tools=<host build>.
4. make_unix.sh: ntdll.so (+ pw_wine_heap, pw_wine_dmem), server/wineserver (+ heap), win32u.so; -lunwind,
   --warn-unresolved-symbols (the shims resolve the rest at the PRX link).
5. link_prx.sh: shims + PRXDESC1 descriptors (gen_prx_descriptor.py), prospero-lld --shared -Bsymbolic, then OUR
   converter: `ps5-native-tool link --module` (new in v10.02: ET_SCE_DYNAMIC 0xfe18, sceModuleParam, entry
   module_start, defined symbols exported as NID#<lib>#A with one export library named like the module, DT_SONAME)
   and `self --sign`.
   Check: our wineserver.prx has the kit's exact layout (entry 0x73ad0, 1063 symbols, 136 imports, same size);
   ntdll/win32u differ only by a few hundred bytes (build paths, ids).

## Second round (same day): 12 of the kit's 18 Unix modules are now ours
make_unix2.sh: ws2_32.so, crypt32.so, dwrite.so, winebus.so, opengl32.so + the IDL headers of mmdevapi.
link_prx2.sh: wowprospero.prx (the IA-32 translator for 32-bit programs, prospero-win src/pw_x86_*), libfreetype.prx
(pacbrew FreeType 2.13 + png/bz2/zlib, linked from the archives: extracting them clashed on compress.o),
wineps5.prx (audio), xinput1_3.prx, winebus.prx, opengl32.prx, ws2_32.prx, crypt32.prx, dwrite.prx.
Still from the kit: winevulkan (needs vk.xml 1.4.357), libvulkan (Mesa RADV), libgnutls + secur32 (TLS),
winegstreamer (media), wow64native (experimental hardware WoW64 backend; wowprospero is the default).

## Third round: the Windows-side DLLs changed by the patches (PE, clang 18 + lld-link)
make_pe.sh: for x86_64 and i386 - ntdll, win32u, kernelbase, gdi32, setupapi, ntoskrnl.exe, winebus.sys, xinput1_1..1_4,
xinputuap, rtworkq, quartz (+ wow64, wow64win on x86_64). dlltool = llvm-ar under that name (xbin/ symlinks; llvm18
has no llvm-dlltool binary). Stripped of debug info (llvm-strip --strip-debug) into wine-own/<arch>-windows/.
Not yet: winevulkan (vk.xml), wined3d (vkd3d-shader), xaudio2_0..9 + xactengine2_x/3_x.

## Use in the app
PSPLAY_WINE_OWN=third_party/prebuilt/wine-own at `make app`: tools/gen_embedded_assets.py packs our three modules
in place of the kit's lib/wine/x86_64-unix/ ones (the PE DLLs, DXVK/vkd3d, Vulkan RADV still come from the kit,
same Wine revision).

## Next
- Test on the console: does a program now pass server_init_process (in-process wineserver, patches 0110/0111)?
- winevulkan.so (needs vk.xml), ws2_32/crypt32/dwrite/winebus .so, wowprospero (IA-32 DBT) and the audio driver.
- The patched PE modules (PE_MODULES in prospero-win's build_wine_ps5.sh) with clang as PE compiler.
- Then drop the kit: own runtime only, one launcher, Windows programs as Home tiles; Steam after that.

## v10.03: trace of the in-process server start
third_party/wine-ps5/psplay_overrides/ = the patched tree's server/main.c, server/request.c, dlls/ntdll/unix/server.c with
PS Play traces (copy them over the patched tree before building): every step of start_inprocess_server (sock_init ...
init_registry, server thread created, main_loop), the server's fatal_error text, and on the client side dlopen,
connect (client fd), server_connect, the wait for the first request fd and its protocol version - appended to
/data/ps_play/logs/wine_server_trace.txt (collected with the other logs). Log #63: the program hung in
server_init_process (spinner) with wineserver.prx and the NLS found: this trace says where.
