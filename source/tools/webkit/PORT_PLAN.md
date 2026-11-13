# WebKit (Sony PlayStation port) inside PS Play - analysis and plan (17 Oct 2026)

Source analysed: neonmodder123/PS5-WebKit-11.x (Sony OSS WebKit, FW 11.00-11.60), uploaded by the user:
3.6 GB / 414,956 files unpacked, mostly tests (LayoutTests ~250k files, JSTests). Only Source/ is needed.

## What the PlayStation port needs (Source/cmake/OptionsPlayStation.cmake)
- JIT and FTL OFF by default (ENABLE_JIT/ENABLE_FTL_JIT PRIVATE OFF) -> JavaScriptCore runs as an interpreter (no
  executable memory needed). WebGL OFF. WebKitLegacy OFF (WebKit2 only). Graphics: USE_CAIRO ON (TextureMapper).
- Libraries: ICU >= 61.2 (data, i18n, uc), Threads, CURL >= 7.85, Cairo, EGL, OpenGLES2, Fontconfig, Freetype,
  HarfBuzz (+ICU), OpenSSL, PNG, JPEG >= 1.5.2, LibPSL >= 0.20.2, LibXml2 >= 2.9.7, SQLite3 >= 3.23.1, WebP (demux),
  ZLIB >= 1.2.11, Brotli (optional), libwpe >= 1.14.0.
- Already in PS Play's pacbrew sysroot: curl, freetype, fontconfig, harfbuzz, openssl, libpng, libjpeg(-turbo),
  libpsl, libwebp(+demux), libxml2, zlib. MISSING: ICU, Cairo (+pixman), SQLite3, libwpe; EGL/GLES2 from the
  ps5-opengl SDK to be checked.
- Sony-only pieces (not in the OSS drop): include(PlayStationModule) (CMake module of Sony's SDK: links libraries as
  PRX modules) -> replace with a small module that links static libs; libmat (only with ENABLE_MAT) and MemoryExtra
  (find_library, optional) -> off; SCE_LIBC_* defines are harmless.
- The platform C++ code (93 files under */playstation/*) includes no Sony headers: it is POSIX + libwpe.
- Process model: UIProcess/Launcher/playstation/ProcessProviderPlayStation.cpp starts the Web/Network/GPU processes
  through libwpe: wpe_process_launch(provider, type, {fd = child socket, user_id}). The provider (WPEBackend-PlayStation)
  is Sony's and closed. PLAN: our own libwpe process provider that runs WebProcessMain / NetworkProcessMain in THREADS
  of PS Play with the socketpair fd -> WebKit2's IPC stays unchanged, no process spawning on the PS5.

## Phases (each one testable on the console)
1. JavaScriptCore alone (PORT=JSCOnly, C_LOOP, static) + ICU cross-built: run a script from PS Play.
   -> tools/webkit/jsc-ps5.yml (GitHub Actions) + ps5-toolchain.cmake. Expected 1-2 h on a 4-core runner.
2. Missing libraries cross-built (ICU done in 1, pixman+Cairo, SQLite, libwpe) as static archives, same workflow style.
3. WebCore + WebKit (PORT=PlayStation) with a replacement PlayStationModule.cmake and our thread process provider;
   MiniBrowser-like embedding: WebKit draws into a buffer/texture shown by PS Play (like NetSurf today), input from the
   pad/keyboard. NetSurf stays as the light fallback until WebKit is usable.

## Why not in this chat sandbox
1 CPU, 3 GB RAM, no network: WebKit needs many CPU-hours. Builds run on GitHub Actions (public repo: free minutes,
4 cores, 16 GB RAM, 14 GB disk, 6 h per job); logs/artifacts come back here for fixes.
