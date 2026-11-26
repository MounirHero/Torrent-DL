#!/usr/bin/env bash
# Torrent & DL: compiles the objects ptdld links - libtransmission, mbedTLS and ppcore (the download engine, cJSON...) -
# into build/obj, where tools/ptdld/build.sh collects them. It stands in for `make app` when the whole PS Play app
# cannot be built (its heavy prebuilt libraries are not in this tree): ptdld needs none of those, only these three sets.
# Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   tools/ptdld/build-deps.sh             compile what is missing or older than its source
#   tools/ptdld/build-deps.sh --all       compile everything again (after a header changed)
#   tools/ptdld/build-deps.sh --dry-run   only say what would be compiled
# Then: tools/ptdld/build.sh (ptdld.elf + the blob), then tools/build-ptdl.sh (the eboot that carries it).
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd)
cd "$R"
SDK=${PS5_PAYLOAD_SDK:-$R/.deps/native/ps5-payload-sdk}
PB="$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew"
OGL="$R/.deps/ps5-opengl/current/include"
B="$R/build/obj"
WRAP="$R/tooling/prospero-clang18"
mode=${1:-}
case "$mode" in ""|--all|--dry-run) ;; *) echo "usage: tools/ptdld/build-deps.sh [--all|--dry-run]" >&2; exit 2 ;; esac
for need in "$SDK/bin/prospero-clang" "$PB/include/curl/curl.h" "$WRAP"; do
    [ -e "$need" ] || { echo "missing: $need (run tools/setup-native-dependencies.sh and tools/setup-pacbrew-dependencies.sh --all)" >&2; exit 2; }
done
export PS5_PAYLOAD_SDK="$SDK" PS5_CLANG="${PS5_CLANG:-/usr/bin/clang-18}" USE_CCACHE=0

COMMON=(-O2 -w -ffunction-sections -fdata-sections -fno-omit-frame-pointer -DGL_GLEXT_PROTOTYPES=1 "-I$R/src" "-I$OGL" "-I$PB/include")
TR="$R/src/vendor/transmission"
TRF=(-std=gnu11 "-I$TR" "-I$TR/libtransmission" "-I$TR/port" "-I$R/src/psplay" -include "$TR/port/trconfig.h")
MBF=(-std=gnu11 "-I$R/src/psplay/mbedtls")
PPF=(-std=gnu11 "-I$R/src/ppcore" "-I$R/src/psplay")

done_n=0; skip_n=0; fail_n=0; failed=()
cc() { # cc <source, relative to the repository> <flags...>
    local src=$1; shift
    local obj="$B/$src.o"
    if [ "$mode" != --all ] && [ -f "$obj" ] && [ ! "$src" -nt "$obj" ]; then skip_n=$((skip_n + 1)); return; fi
    if [ "$mode" = --dry-run ]; then echo "would compile $src"; done_n=$((done_n + 1)); return; fi
    mkdir -p "$(dirname "$obj")"
    if sh "$WRAP" "${COMMON[@]}" "$@" -c "$R/$src" -o "$obj" 2>"$obj.err"; then done_n=$((done_n + 1)); rm -f "$obj.err"
    else fail_n=$((fail_n + 1)); failed+=("$src"); rm -f "$obj"; fi
}

for f in src/vendor/transmission/libtransmission/*.c src/vendor/transmission/dht/*.c src/vendor/transmission/b64/*.c src/vendor/transmission/port/*.c; do
    [ -e "$f" ] || continue
    [ "$(basename "$f")" = crypto-utils-fallback.c ] && continue   # the crypto backend is mbedTLS
    cc "$f" "${TRF[@]}"
done
# libutp (uTP for torrents) is C++: the same wrapper with clang++ (no exceptions, no RTTI)
for f in src/vendor/transmission/libutp/*.cpp; do [ -e "$f" ] && PS5_CLANG=/usr/bin/clang++-18 cc "$f" -std=gnu++11 -fno-exceptions -fno-rtti -DPOSIX "-I$TR/libutp"; done
for f in src/psplay/mbedtls/*.c; do [ -e "$f" ] && cc "$f" "${MBF[@]}"; done
for f in src/ppcore/*.c; do [ -e "$f" ] && cc "$f" "${PPF[@]}"; done

echo "ptdld dependencies: $done_n compiled, $skip_n up to date, $fail_n failed"
# Two ppcore files need libraries this tree does not carry (a disassembler, the UFS2 writer); ptdld uses neither.
# Anything else that fails is a real error: the link in tools/ptdld/build.sh would miss its symbols.
real=0
for f in "${failed[@]:-}"; do
    case "$f" in ""|src/ppcore/pp_ufs2_src.c|src/ppcore/pp_x86flow.c) ;; *) echo "FAILED: $f (see $B/$f.o.err)" >&2; real=1 ;; esac
done
exit $real
