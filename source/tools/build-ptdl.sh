#!/usr/bin/env bash
# Torrent & DL (PTDL00000) - standalone lean eboot build.
# Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds an AUTONOMOUS Torrent & DL eboot that does NOT contain PS Play:
# only the UI kit + the torrentdl page are compiled. PS Play's UI/services
# (concepts/psplay.cpp, emu, streaming, WebKit, DLNA...) are never compiled,
# so --gc-sections drops the heavy libraries (FFmpeg, x264, WebKit, whisper,
# moonlight...) from the eboot. The WebKit entry points are stubbed
# (ptdl_standalone/ptdl_stubs.cpp); everything else PS Play that main.cpp
# touches is header-only (paths.hpp, hen.hpp, jailbreak.hpp, display_rate.hpp,
# version.hpp) except plog.cpp (logging + data_root), which is light.
#
# The background service ptdld is embedded as a committed blob
# (src/ppcore/ptdld_blob.c -> g_ptdld_elf); torrentdl.cpp sends it to the ELF
# loader. We compile ONLY that blob from ppcore, not the rest of ppcore.
#
# Non-invasive: it drives tools/build.sh through PTDL_SOURCES_FILE (a guarded
# override). Without that variable the normal PS Play build is unchanged.
#
# Usage (run from repo root, build only when asked):
#   tools/build-ptdl.sh [Folder|Ffpkg|Ffpfsc|All]     # default: Ffpkg
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd)
cd "$R"
fmt=${1:-Ffpkg}

list=$(mktemp)
{
  echo src/main.cpp
  # the reusable kit (AGENTS.md / ADOPTING.md): graphics, ui, core, audio,
  # app shell, the PS5 platform layer, and demo/catalog (Context needs it - empty for PTDL)
  find src/app src/core src/gfx src/ui src/audio src/platform src/demo src/runtime \
       src/psplay/sdkcrt src/psplay/zlib \
       -type f \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' \)
  # ONLY the Torrent & DL page + the concept framework header consumers
  echo src/concepts/torrentdl.cpp
  # PS Play core runtime the eboot genuinely needs (kernel/CRT + zlib via the find
  # above; plus these single light files). NOT the heavy features (WebKit, FFmpeg,
  # net/curl, IPTV, emulators, streaming, the giant concepts/psplay.cpp).
  echo src/psplay/compat.c          # dladdr / libc compat
  echo src/ppcore/app_paths.c       # __wrap_fopen (/app0/assets redirect)
  echo src/ppcore/pp_user.c         # pp_user_id()
  echo src/ppcore/embedded_assets.c # g_ppemb: the baked asset pack
  echo src/third_party/stb/vorbis.c # stb_vorbis implementation (music.cpp decodes .ogg)
  # the LZMA decoder (CHDR_LzmaDecode) that app_paths.c uses to unpack the baked
  # asset pack; libchdr's LzmaDec.h renames LzmaDecode -> CHDR_LzmaDecode.
  echo src/emu/psx2/deps/libchdr/deps/lzma-26.02/src/LzmaDec.c
  # the one psplay .cpp main.cpp needs (logging, crash handler, data_root);
  # qr is header-only, WebPanel::local_ip is shimmed, the rest is inline headers.
  echo src/psplay/plog.cpp
  # the embedded background service (g_ptdld_elf): ONLY the blob from ppcore,
  # so torrentdl.cpp can hand ptdld.elf to the ELF loader. The rest of ppcore
  # (WebKit/FFmpeg/net) stays out and --gc-sections drops it.
  echo src/ppcore/ptdld_blob.c
  # standalone-only translation units (kept OUT of src/ so the PS Play build never sees them):
  #   registry_ptdl -> concept_registry() returns ONLY make_torrentdl (no PS Play, no PYMS)
  #   ptdl_shim     -> psplay::WebPanel::local_ip() without the heavy webpanel.cpp
  #   ptdl_stubs    -> wk_engine_* stubs so WebKit/ppcore stays out of the eboot
  echo ptdl_standalone/registry_ptdl.cpp
  echo ptdl_standalone/ptdl_shim.cpp
  echo ptdl_standalone/ptdl_stubs.cpp
  #   ptdl_net_shims -> getaddrinfo/freeaddrinfo/statvfs (i stub Sony crashano)
  echo ptdl_standalone/ptdl_net_shims.c
} | sort -u > "$list"
echo "==> [ptdl] lean source set: $(wc -l < "$list") files"

# Identity = Torrent & DL (PTDL00000). tools/build.sh's validator accepts PTDL.
if [ -d apps/ptdl/sce_sys ]; then
    cp -f apps/ptdl/sce_sys/param.json sce_sys/param.json
    cp -f apps/ptdl/sce_sys/icon0.png  sce_sys/icon0.png 2>/dev/null || true
    cp -f apps/ptdl/sce_sys/pic0.dds   sce_sys/pic0.dds  2>/dev/null || true
    cp -f apps/ptdl/sce_sys/pic1.dds   sce_sys/pic1.dds  2>/dev/null || true
fi

# Minimal build environment for the LEAN eboot (the Makefile's full env pulls in
# PS Play's whole prebuilt set - FFmpeg, netsurf, webrtc, whisper... - which the
# standalone app does not use). The kit only needs OpenGL (GL/EGL) + the AGC GPU
# stubs; fonts are baked, images use stb, ogg uses stb_vorbis (all header-only).
export APP_DEFINITIONS="GL_GLEXT_PROTOTYPES=1"
export APP_INCLUDE_PATHS="src .deps/ps5-opengl/current/include"
export APP_STATIC_ARCHIVES=".deps/ps5-opengl/libps5opengl-group.a"
export APP_IMPORT_STUBS=".deps/ps5-opengl/current/lib/libSceAgc.so .deps/ps5-opengl/current/lib/libSceAgcDriver.so"
export PS5_OPENGL_PREFIX=".deps/ps5-opengl/current"

# Build the lean eboot through the existing compile/link/sign/assemble pipeline.
PTDL_SOURCES_FILE="$list" bash tools/build.sh "$fmt"
rm -f "$list"

echo "==> [ptdl] done. Autonomous eboot in dist/ (ptdld embedded as committed blob)"
