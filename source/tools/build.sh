#!/usr/bin/env bash
# ps5-native-app-boilerplate - Native Linux/WSL application build.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Compiles, links, signs, validates, and assembles the root skeleton app.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
format=${1:-Folder}
format=${format,,}
case "$format" in folder|ffpkg|ffpfsc|all) ;; *)
    echo "usage: tools/build.sh [Folder|Ffpkg|Ffpfsc|All]" >&2
    exit 2
esac

for command in python3 sha256sum; do
    command -v "$command" >/dev/null || {
        echo "missing required command: $command" >&2
        exit 2
    }
done
bash "$root/tools/setup-native-dependencies.sh" >/dev/null

param="$root/sce_sys/param.json"
title_id=$(python3 - "$param" <<'PY'
import json, re, sys

with open(sys.argv[1], encoding="utf-8") as source:
    value = json.load(source)

title_id = value.get("titleId", "")
concept_id = value.get("conceptId", "")
content_id = value.get("contentId", "")
if not re.fullmatch(r"(PPSA|PSPL|PTDL)\d{5}", title_id):
    raise SystemExit("param.json titleId must use PPSA, PSPL or PTDL followed by five digits")
if not re.fullmatch(r"\d{5}", concept_id):
    raise SystemExit("param.json conceptId must contain five digits")
if (not re.fullmatch(r"[A-Z]{2}\d{4}-(PPSA|PSPL|PTDL)\d{5}_00-[A-Z0-9]{16}", content_id)
        or title_id not in content_id):
    raise SystemExit("param.json contentId must be valid and contain titleId")
if not re.fullmatch(r"\d{2}\.\d{3}\.\d{3}", value.get("contentVersion", "")):
    raise SystemExit("param.json contentVersion must use NN.NNN.NNN")
if not re.fullmatch(r"\d{2}\.\d{2}", value.get("masterVersion", "")):
    raise SystemExit("param.json masterVersion must use NN.NN")
size = value.get("downloadDataSize")
if isinstance(size, bool) or not isinstance(size, int) or size < 0:
    raise SystemExit("param.json downloadDataSize must be a non-negative integer")

category = value.get("applicationCategoryType")
badge = value.get("contentBadgeType")
if (category, badge) not in {(0, 1), (65536, 2)}:
    raise SystemExit("param.json category and badge must describe a game or media app")
if category == 0:
    intents = value.get("gameIntent", {}).get("permittedIntents", [])
    if not any(item.get("intentType") == "launchActivity" for item in intents):
        raise SystemExit("game param.json must permit the launchActivity intent")
elif "gameIntent" in value:
    raise SystemExit("media param.json must not contain gameIntent")

localized = value.get("localizedParameters", {})
language = localized.get("defaultLanguage", "")
title = localized.get(language, {}).get("titleName", "")
if not isinstance(title, str) or not title.strip():
    raise SystemExit("param.json default-language titleName cannot be empty")
print(title_id)
PY
)

# Loader/container constants validated on firmware 6.02 and 12.70. These are
# deliberately separate from the public application version in param.json.
module_sdk=0x02000009
companion_sdk=0x08050001
fself_magic=0x1D3D154F

bash "$root/tools/validate-assets.sh" "$root/sce_sys"
python3 "$root/tools/check_settings.py" "$root/src/concepts/psplay.cpp" # v8.10: settings tables agree

sdk_root="$root/.deps/native/ps5-payload-sdk"

build="$root/build"
dist="$root/dist"
native="$root/tooling/native"
tool="$build/host/ps5-native-tool"
mkdir -p "$build/host" "$build/obj" "$dist"
bash "$root/tools/build-host-tools.sh"
source "$root/tools/ninja-build.sh"
ninja_begin "$build/app.ninja"
target_compiler=$(command -v "${PS5_CLANG:-clang-18}")

mapfile -d '' -t source_paths < <(
    find "$root/src" -type f \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' \) \
        ! -path "$root/src/emu/*" ! -path "$root/src/vendor/*" -print0 | sort -z
)
sources=()
for source in "${source_paths[@]}"; do
    sources+=("${source#"$root/"}")
done
(( ${#sources[@]} > 0 )) || { echo "src/ has no C or C++ sources" >&2; exit 2; }

# Torrent & DL (PTDL00000) lean build: an explicit source list replaces the src/ glob,
# so the standalone eboot compiles only the kit + the page, not all of PS Play.
# Guarded: without this variable the normal PS Play build is byte-for-byte unchanged.
if [ -n "${PTDL_SOURCES_FILE:-}" ]; then
    mapfile -t sources < "$PTDL_SOURCES_FILE"
    (( ${#sources[@]} > 0 )) || { echo "PTDL_SOURCES_FILE is empty" >&2; exit 2; }
    echo "==> [app] PTDL lean source set: ${#sources[@]} files" >&2
fi

definitions=()
includes=()
archives=()
import_stubs=()
pacbrew_packages=()
pacbrew_includes=()
pacbrew_archives=()
[[ -z ${APP_DEFINITIONS:-} ]] || read -r -a definitions <<< "$APP_DEFINITIONS"
[[ -z ${APP_INCLUDE_PATHS:-} ]] || read -r -a includes <<< "$APP_INCLUDE_PATHS"
[[ -z ${APP_STATIC_ARCHIVES:-} ]] || read -r -a archives <<< "$APP_STATIC_ARCHIVES"
[[ -z ${APP_IMPORT_STUBS:-} ]] || read -r -a import_stubs <<< "$APP_IMPORT_STUBS"
[[ -z ${PACBREW_PACKAGES:-} ]] || read -r -a pacbrew_packages <<< "$PACBREW_PACKAGES"
[[ -z ${PACBREW_INCLUDE_PATHS:-} ]] || read -r -a pacbrew_includes <<< "$PACBREW_INCLUDE_PATHS"
[[ -z ${PACBREW_STATIC_ARCHIVES:-} ]] || read -r -a pacbrew_archives <<< "$PACBREW_STATIC_ARCHIVES"

pacbrew_cflags=()
pacbrew_libs=()
if (( ${#pacbrew_packages[@]} > 0 || ${#pacbrew_includes[@]} > 0 || ${#pacbrew_archives[@]} > 0 )); then
    pacbrew_resolution=$(bash "$root/tools/setup-pacbrew-dependencies.sh" \
        --resolve "${pacbrew_packages[@]}")
    mapfile -d '' -t pacbrew_cflags < <(python3 -c \
        'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["cflags"]]' \
        "$pacbrew_resolution")
    mapfile -d '' -t pacbrew_libs < <(python3 -c \
        'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["libs"]]' \
        "$pacbrew_resolution")
    pacbrew_root=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["root"])' \
        "$pacbrew_resolution")
    for include in "${pacbrew_includes[@]}"; do
        [[ $include =~ ^[A-Za-z0-9_.+-]+(/[A-Za-z0-9_.+-]+)*$ &&
            -d $pacbrew_root/user/homebrew/$include ]] || {
            echo "invalid PacBrew include path: $include" >&2; exit 2;
        }
        pacbrew_cflags+=("-I$pacbrew_root/user/homebrew/$include")
    done
    for archive in "${pacbrew_archives[@]}"; do
        [[ $archive =~ ^[A-Za-z0-9_.+-]+(/[A-Za-z0-9_.+-]+)*\.a$ &&
            -f $pacbrew_root/user/homebrew/$archive ]] || {
            echo "invalid PacBrew static archive: $archive" >&2; exit 2;
        }
        pacbrew_libs+=("$pacbrew_root/user/homebrew/$archive")
    done
    printf 'PacBrew dependencies: %s\n' "${pacbrew_packages[*]:-(manual archives)}"
fi

objects=()
for source in "${sources[@]}"; do
    [[ $source =~ ^(src|ptdl_standalone)/[A-Za-z0-9_./-]+\.(c|cc|cpp)$ && -f $root/$source ]] || {
        echo "invalid source: $source" >&2; exit 2;
    }
    object="$build/obj/$source.o"
    mkdir -p "$(dirname "$object")"
    if [[ $source == *.c ]]; then standard=-std=c11; else standard=-std=c++20; fi
    [[ $source != src/ppcore/*.c ]] || standard=-std=gnu11 # v7.13: come nell'ELF
    args=("$standard" -O2 -Wall -Wextra -ffunction-sections -fdata-sections)
    # v7.8: frame pointer = backtrace completi nel crash log (costo ~1%)
    args+=(-fno-omit-frame-pointer)
    [[ $source == *.c ]] || args+=(-fno-exceptions -fno-rtti)
    # Vendored upstream code is built as published; its warnings are not ours to fix.
    [[ $source != src/third_party/* ]] || args+=(-w)
    for definition in "${definitions[@]}"; do
        [[ $definition =~ ^[A-Za-z_][A-Za-z0-9_]*(=[A-Za-z0-9_]+)?$ ]] || {
            echo "invalid compile definition: $definition" >&2; exit 2;
        }
        args+=("-D$definition")
    done
    for include in "${includes[@]}"; do
        [[ $include =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*$ && -d $root/$include ]] || {
            echo "invalid include path: $include" >&2; exit 2;
        }
        args+=("-I$root/$include")
    done
    args+=("${pacbrew_cflags[@]}")
    ninja_inputs=("$root/$source" "$root/tooling/prospero-clang18" "$target_compiler")
    ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
        PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
        sh "$root/tooling/prospero-clang18" "${args[@]}" \
        -MD -MF "$object.d" -c "$root/$source" -o "$object"
    objects+=("$object")
done


# ---- v6.1: core emulatori vendored da PS Play originale (src/emu) ----
# PTDL lean: l'app Torrent & DL non ha emulatori -> salta l'intero blocco.
if [[ -z ${PTDL_SOURCES_FILE:-} && -d $root/src/emu ]]; then
    emu_api=(retro_init retro_deinit retro_api_version retro_get_system_info
        retro_get_system_av_info retro_set_controller_port_device retro_reset retro_run
        retro_serialize_size retro_serialize retro_unserialize retro_cheat_reset
        retro_cheat_set retro_load_game retro_load_game_special retro_unload_game
        retro_get_region retro_get_memory_data retro_get_memory_size retro_set_environment
        retro_set_video_refresh retro_set_audio_sample retro_set_audio_sample_batch
        retro_set_input_poll retro_set_input_state)
    declare -A emu_seen=()
    emu_cc() {
        local src="$1"; shift
        [[ -z ${emu_seen[$src]:-} ]] || return 0
        emu_seen[$src]=1
        [[ -f $root/$src ]] || { echo "missing emu source: $src" >&2; exit 2; }
        local object="$build/obj/$src.o"
        mkdir -p "$(dirname "$object")"
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
            PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
            sh "$root/tooling/prospero-clang18" \
            -std=gnu11 -O2 -w -fPIC -ffunction-sections -fdata-sections \
            -include "$root/src/emu/emu_config.h" "$@" \
            -MD -MF "$object.d" -c "$root/$src" -o "$object"
        objects+=("$object")
    }
    # v1.005: PS Play is GPL-3.0. Genesis Plus GX (non-commercial licence) and Gambatte (GPL-2.0 only) cannot be part of a
    # GPL-3.0 program: they are built only on request (PSPLAY_NONGPL_CORES=1, private builds), otherwise MD / SMS / GG / GB
    # run on the cores that were there before them (ClownMDEmu AGPL-3.0+, SMS Plus GPL-2.0+, gb MIT).
    # v1.005: AMPR LZ4 game compression - LZ4 Game Compressor's backend (gameboy829, GPL-3.0-or-later) on drakmor's
    # ampr_emu packing (GPL-3.0-or-later), one C++17 unit with exceptions + LZ4 / LZ4 HC (BSD). Merged into one object
    # where only ampr_backend_* stay global (its json/toml/picosha2 and LZ4 cannot clash with the app's).
    lz=third_party/src/lz4gc
    lz_inc=(-I"$root/$lz/ampr-native/reference/external/ampr_emu/include" -I"$root/$lz/ampr-native/reference/external/ampr_emu/third_party/lz4/lib"
        -I"$root/$lz/ampr-native/third_party/lz4")
    lz_objs=()
    lz_saved_inputs=("${ninja_inputs[@]}")
    ninja_inputs=()
    for f in $lz/ampr-ps5/src/ampr_backend.cpp $lz/ampr-native/reference/external/ampr_emu/third_party/lz4/lib/lz4.c $lz/ampr-native/third_party/lz4/lz4hc.c; do
        object="$build/obj/$f.o"
        mkdir -p "$(dirname "$object")"
        case "$f" in *.cpp) lzstd=(-std=c++17 -fexceptions) ;; *) lzstd=(-std=gnu11) ;; esac
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
            sh "$root/tooling/prospero-clang18" "${lzstd[@]}" -O2 -w -fPIC -ffunction-sections -fdata-sections \
            "${lz_inc[@]}" -MD -MF "$object.d" -c "$root/$f" -o "$object"
        lz_objs+=("$object")
    done
    mkdir -p "$build/obj/src/emu"
    lz_keep="$build/obj/src/emu/lz4gc_keep.txt"
    printf '%s\n' ampr_backend_pack ampr_backend_pack_game ampr_backend_pack_game_options ampr_backend_thread_settings \
        ampr_backend_benchmark_game ampr_backend_benchmark_state ampr_backend_benchmark_prepare ampr_backend_benchmark_failed \
        ampr_backend_benchmark_apply ampr_backend_partial_info ampr_backend_metrics ampr_backend_recover_partial \
        ampr_backend_delete_partial ampr_backend_measure ampr_backend_copy_verified ampr_backend_copy_options \
        ampr_backend_mounted_titles > "$lz_keep.new"
    cmp -s "$lz_keep.new" "$lz_keep" 2>/dev/null && rm -f "$lz_keep.new" || mv -f "$lz_keep.new" "$lz_keep"
    ninja_inputs=("${lz_objs[@]}" "$lz_keep")
    ninja_edge LD "$build/obj/src/emu/lz4gc_core.o" bash -c '"$1" -r -o "$2.tmp" "${@:5}" && "$3" --keep-global-symbols="$4" "$2.tmp" "$2" && rm -f "$2.tmp"' \
        bash "$sdk_root/bin/ld.lld" "$build/obj/src/emu/lz4gc_core.o" "$sdk_root/bin/llvm-objcopy" "$lz_keep" "${lz_objs[@]}"
    ninja_inputs=("${lz_saved_inputs[@]}")
    objects+=("$build/obj/src/emu/lz4gc_core.o")
    # v1.005: Gearsystem (Master System / Game Gear / SG-1000, GPL-3.0-or-later, Ignacio Sanchez), in every build. Its
    # libretro frontend with retro_* renamed gs_retro_*, merged into one object where only gs_retro_* stay global (its C++
    # classes, miniz and emu2413 cannot clash with SMS Plus or the app). No C++ exceptions in its sources.
    gs=src/emu/gearsystem
    gs_flags=(-D__LIBRETRO__ -I"$root/$gs/src" -I"$root/$gs/src/audio" -I"$root/$gs/platforms/libretro"
        -I"$root/$gs/platforms/shared/dependencies/miniz")
    for f in "${emu_api[@]}"; do gs_flags+=("-D$f=gs_$f"); done
    gs_objs=()
    gs_saved_inputs=("${ninja_inputs[@]}")
    ninja_inputs=()
    for f in $(cd "$root" && ls $gs/src/*.cpp $gs/src/audio/*.cpp) $gs/platforms/libretro/libretro.cpp \
             $gs/platforms/libretro/libretro_link.cpp $gs/src/audio/emu2413/emu2413.c \
             $gs/platforms/shared/dependencies/miniz/miniz.c; do
        object="$build/obj/$f.o"
        mkdir -p "$(dirname "$object")"
        case "$f" in *.cpp) std=-std=c++14 ;; *) std=-std=gnu11 ;; esac
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
            sh "$root/tooling/prospero-clang18" $std -O2 -w -fPIC -ffunction-sections -fdata-sections \
            "${gs_flags[@]}" -MD -MF "$object.d" -c "$root/$f" -o "$object"
        gs_objs+=("$object")
    done
    mkdir -p "$build/obj/src/emu"
    gs_keep="$build/obj/src/emu/gs_keep.txt"
    for f in "${emu_api[@]}"; do printf 'gs_%s\n' "$f"; done > "$gs_keep.new"
    cmp -s "$gs_keep.new" "$gs_keep" 2>/dev/null && rm -f "$gs_keep.new" || mv -f "$gs_keep.new" "$gs_keep"
    ninja_inputs=("${gs_objs[@]}" "$gs_keep")
    ninja_edge LD "$build/obj/src/emu/gs_core.o" bash -c '"$1" -r -o "$2.tmp" "${@:5}" && "$3" --keep-global-symbols="$4" "$2.tmp" "$2" && rm -f "$2.tmp"' \
        bash "$sdk_root/bin/ld.lld" "$build/obj/src/emu/gs_core.o" "$sdk_root/bin/llvm-objcopy" "$gs_keep" "${gs_objs[@]}"
    ninja_inputs=("${gs_saved_inputs[@]}")
    objects+=("$build/obj/src/emu/gs_core.o")
    emu_cc src/emu/gearsystem_glue.c -I"$root/src/emu" -I"$root/$gs/platforms/libretro"
    # v1.005: SameBoy 1.0.4 (Game Boy / Color, Expat/MIT, Lior Halphon), in every build, with SameBoy's own open-source
    # boot ROMs (src/emu/sameboy/libretro/*_boot.c, generated by tools/sameboy/gen_boot.py from the official release).
    # Same isolation as Gearsystem: retro_* -> sb_retro_*, one merged object, only sb_retro_* global.
    sb=src/emu/sameboy
    sb_flags=(-D__LIBRETRO__ -D_GNU_SOURCE -D_USE_MATH_DEFINES -DNDEBUG -DGB_INTERNAL -DGB_DISABLE_TIMEKEEPING
        -DGB_DISABLE_REWIND -DGB_DISABLE_DEBUGGER -DGB_DISABLE_CHEATS -include "$root/$sb/psplay_config.h" -I"$root/$sb")
    for f in "${emu_api[@]}"; do sb_flags+=("-D$f=sb_$f"); done
    sb_objs=(); sb_src=()
    sb_saved_inputs=("${ninja_inputs[@]}")
    ninja_inputs=()
    for f in gb sgb apu memory mbc timing display camera sm83_cpu joypad save_state random rumble; do
        sb_src+=("$sb/Core/$f.c")
    done
    for f in agb cgb cgb0 mgb dmg sgb sgb2; do sb_src+=("$sb/libretro/${f}_boot.c"); done
    sb_src+=("$sb/libretro/libretro.c")
    for f in "${sb_src[@]}"; do
        object="$build/obj/$f.o"
        mkdir -p "$(dirname "$object")"
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
            sh "$root/tooling/prospero-clang18" -std=gnu11 -O2 -w -fPIC -ffunction-sections -fdata-sections \
            "${sb_flags[@]}" -MD -MF "$object.d" -c "$root/$f" -o "$object"
        sb_objs+=("$object")
    done
    mkdir -p "$build/obj/src/emu"
    sb_keep="$build/obj/src/emu/sb_keep.txt"
    for f in "${emu_api[@]}"; do printf 'sb_%s\n' "$f"; done > "$sb_keep.new"
    cmp -s "$sb_keep.new" "$sb_keep" 2>/dev/null && rm -f "$sb_keep.new" || mv -f "$sb_keep.new" "$sb_keep"
    ninja_inputs=("${sb_objs[@]}" "$sb_keep")
    ninja_edge LD "$build/obj/src/emu/sb_core.o" bash -c '"$1" -r -o "$2.tmp" "${@:5}" && "$3" --keep-global-symbols="$4" "$2.tmp" "$2" && rm -f "$2.tmp"' \
        bash "$sdk_root/bin/ld.lld" "$build/obj/src/emu/sb_core.o" "$sdk_root/bin/llvm-objcopy" "$sb_keep" "${sb_objs[@]}"
    ninja_inputs=("${sb_saved_inputs[@]}")
    objects+=("$build/obj/src/emu/sb_core.o")
    emu_cc src/emu/sameboy_glue.c -I"$root/src/emu" -I"$root/$sb/libretro"
    # personal builds: PSPLAY_NONGPL_CORES=1, or a .personal_build marker in the project root (never shipped in the source)
    [[ -f "$root/.personal_build" ]] && export PSPLAY_NONGPL_CORES=1
    [[ ${PSPLAY_NONGPL_CORES:-0} == 1 ]] && echo "build: PERSONAL build - Genesis Plus GX + Gambatte included (not for distribution)" >&2
    if [[ ${PSPLAY_NONGPL_CORES:-0} == 1 ]]; then
        # v8.84: Genesis Plus GX (MD / SMS / GG). Its libretro frontend with retro_* renamed gpgx_retro_*, merged into one object
        # where only the gpgx_retro_* functions stay global: it shares global names with SMS Plus, the other cores and the app's
        # zlib, and the final link takes the first definition of a duplicate without a word. (Not -fvisibility=hidden: the PS5
        # wrapper's -fvisibility-nodllstorageclass=default overrides it.)
        gp=src/emu/gpgx
        gpgx_flags=(-DEMU_HAVE_GPGX=1 -include "$root/$gp/gpgx_config.h" -D__LIBRETRO__
            -DUSE_LIBTREMOR -DUSE_16BPP_RENDERING -DFRONTEND_SUPPORTS_RGB565 -DM68K_OVERCLOCK_SHIFT=20 -DZ80_OVERCLOCK_SHIFT=20
            -DHAVE_YM3438_CORE -DHAVE_OPLL_CORE -DLSB_FIRST -DBYTE_ORDER=LITTLE_ENDIAN -DMAXROMSIZE=33554432 -DHAVE_ZLIB
            -Dflac_max=MAX -Dflac_min=MIN -Dfseeko=fseek -Dftello=ftell)
        for d in core core/z80 core/m68k core/ntsc core/sound core/sound/minimp3 core/input_hw core/cd_hw core/cart_hw \
                 core/cart_hw/svp core/sound/tremor core/cd_hw/libchdr/deps/zlib-1.3.1 libretro libretro/libretro-common/include; do
            gpgx_flags+=(-I"$root/$gp/$d")
        done
        for f in "${emu_api[@]}"; do gpgx_flags+=("-D$f=gpgx_$f"); done
        gpgx_objs=()
        gp_saved_inputs=("${ninja_inputs[@]}")
        ninja_inputs=()
        for f in $(cd "$root" && ls $gp/core/*.c $gp/core/z80/*.c $gp/core/m68k/*.c $gp/core/ntsc/*.c $gp/core/sound/*.c \
                   $gp/core/sound/minimp3/*.c $gp/core/input_hw/*.c $gp/core/cd_hw/*.c $gp/core/cart_hw/*.c \
                   $gp/core/cart_hw/svp/*.c $gp/core/sound/tremor/*.c) \
                 $gp/libretro/libretro-common/streams/file_stream.c $gp/libretro/libretro-common/streams/file_stream_transforms.c \
                 $gp/libretro/libretro-common/compat/fopen_utf8.c $gp/libretro/libretro-common/compat/compat_strl.c \
                 $gp/libretro/libretro-common/encodings/encoding_utf.c $gp/libretro/libretro-common/vfs/vfs_implementation.c \
                 $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/adler32.c $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inffast.c \
                 $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inflate.c $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inftrees.c \
                 $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/zutil.c $gp/libretro/libretro.c $gp/libretro/scrc32.c; do
            object="$build/obj/$f.o"
            mkdir -p "$(dirname "$object")"
            ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
                sh "$root/tooling/prospero-clang18" -std=gnu11 -O2 -w -fPIC -ffunction-sections -fdata-sections \
                "${gpgx_flags[@]}" -MD -MF "$object.d" -c "$root/$f" -o "$object"
            gpgx_objs+=("$object")
        done
        mkdir -p "$build/obj/src/emu"
        gp_keep="$build/obj/src/emu/gpgx_keep.txt"
        for f in "${emu_api[@]}"; do printf 'gpgx_%s\n' "$f"; done > "$gp_keep.new"
        cmp -s "$gp_keep.new" "$gp_keep" 2>/dev/null && rm -f "$gp_keep.new" || mv -f "$gp_keep.new" "$gp_keep"
        ninja_inputs=("${gpgx_objs[@]}" "$gp_keep")
        ninja_edge LD "$build/obj/src/emu/gpgx_core.o" bash -c '"$1" -r -o "$2.tmp" "${@:5}" && "$3" --keep-global-symbols="$4" "$2.tmp" "$2" && rm -f "$2.tmp"' \
            bash "$sdk_root/bin/ld.lld" "$build/obj/src/emu/gpgx_core.o" "$sdk_root/bin/llvm-objcopy" "$gp_keep" "${gpgx_objs[@]}"
        ninja_inputs=("${gp_saved_inputs[@]}")
        objects+=("$build/obj/src/emu/gpgx_core.o")
        emu_cc src/emu/gpgx_glue.c -I"$root/src/emu" -I"$root/$gp/libretro/libretro-common/include"
        # v8.84: Gambatte (Game Boy / Color), libgambatte C++ (namespace gambatte) + its glue
        gbt_flags=(-std=c++11 -DHAVE_STDINT_H -I"$root/src/emu" -I"$root/src/emu/gambatte/libgambatte/include"
            -I"$root/src/emu/gambatte/libgambatte/src" -I"$root/src/emu/gambatte/common")
        for f in $(cd "$root" && ls src/emu/gambatte/libgambatte/src/*.cpp src/emu/gambatte/libgambatte/src/mem/*.cpp \
                   src/emu/gambatte/libgambatte/src/sound/*.cpp src/emu/gambatte/libgambatte/src/video/*.cpp \
                   src/emu/gambatte/libgambatte/src/file/file.cpp 2>/dev/null); do
            emu_cc "$f" "${gbt_flags[@]}"
        done
        emu_cc src/emu/gambatte_glue.cpp "${gbt_flags[@]}"
    fi
    # Game Boy / Color (gambatte)
    gb_flags=(-DEMU_HAVE_GB=1 -D__LIBRETRO__ -I"$root/src/emu" -I"$root/src/emu/gb")
    emu_cc src/emu/savedata.c "${gb_flags[@]}"
    emu_cc src/emu/gb_glue.c "${gb_flags[@]}"
    for f in "$root"/src/emu/gb/*.c; do
        emu_cc "src/emu/gb/$(basename "$f")" "${gb_flags[@]}"
    done
    # Mega Drive / Genesis (ClownMDEmu)
    md_flags=(-DEMU_HAVE_MD=1 -I"$root/src/emu" -I"$root/src/emu/md/source"
        -I"$root/src/emu/md/libraries" -I"$root/src/emu/md/libraries/clowncommon"
        -I"$root/src/emu/md/libraries/clown68000/source/interpreter"
        -I"$root/src/emu/md/libraries/clown68000/source/common"
        -I"$root/src/emu/md/libraries/clownz80/source")
    emu_cc src/emu/savedata.c "${md_flags[@]}"
    emu_cc src/emu/md_glue.c "${md_flags[@]}"
    for f in "$root"/src/emu/md/source/*.c; do
        emu_cc "src/emu/md/source/$(basename "$f")" "${md_flags[@]}"
    done
    emu_cc src/emu/md/libraries/clown68000/source/interpreter/clown68000.c "${md_flags[@]}"
    emu_cc src/emu/md/libraries/clown68000/source/common/opcode.c "${md_flags[@]}"
    emu_cc src/emu/md/libraries/clownz80/source/interpreter.c "${md_flags[@]}"
    emu_cc src/emu/md/libraries/clownz80/source/common.c "${md_flags[@]}"
    # PlayStation 1: PCSX-ReARMed upstream (emu/psx2, v7.35 come l'ELF v101.120), interprete + CHD
    psx_flags=(-DEMU_HAVE_PSX=1 -DBUILTIN_GPU_PEOPS -DREARMED -DDRC_DISABLE -DLIGHTREC_CUSTOM_MAP=0
        -DHAVE_CHD -DCHDR_SYSTEM_ZLIB
        -I"$root/src/emu/psx2" -I"$root/src/emu/psx2/include" -I"$root/src/emu/psx2/libpcsxcore"
        -I"$root/src/emu/psx2/plugins/gpulib" -I"$root/src/emu/psx2/plugins/dfxvideo"
        -I"$root/src/emu/psx2/plugins/dfsound" -I"$root/src/emu/psx2/plugins/cdrcimg"
        -I"$root/src/emu/psx2/frontend" -I"$root/src/emu/psx2/deps/libretro-common/include"
        -I"$root/src/emu/psx2/deps/lightrec" -I"$root/src/emu/psx2/include/lightrec"
        -I"$root/src/emu/psx2/deps/libchdr/include"
        -I"$root/src/emu/psx2/deps/libchdr/deps/lzma-26.02/include"
        -I"$root/src/psplay/zlib")
    for src in cdriso cdrom-async cdrom cheat database decode_xa gte gte_nf gte_divider gpu mdec misc \
               plugins ppf psxbios psxcommon psxcounters psxdma psxevents psxhw psxinterpreter psxmem \
               r3000a sio spu; do
        emu_cc "src/emu/psx2/libpcsxcore/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/plugins/gpulib/gpu.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/plugins/gpulib/vout_pl.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/plugins/dfxvideo/gpulib_if.c "${psx_flags[@]}"
    for src in dma freeze registers spu xa; do
        emu_cc "src/emu/psx2/plugins/dfsound/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/frontend/libretro.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/frontend/frontend_stub.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/psx_glue.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/psx_stubs.c "${psx_flags[@]}"
    for src in libchdr_bitstream libchdr_cdrom libchdr_chd libchdr_codec_avhuff libchdr_codec_cdfl \
               libchdr_codec_cdlz libchdr_codec_cdzl libchdr_codec_cdzs libchdr_codec_flac \
               libchdr_codec_huff libchdr_codec_lzma libchdr_codec_zlib libchdr_codec_zstd \
               libchdr_flac libchdr_huffman; do
        emu_cc "src/emu/psx2/deps/libchdr/src/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/deps/libchdr/deps/lzma-26.02/src/LzmaDec.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/deps/libchdr/deps/zstd-1.5.7/zstddeclib.c "${psx_flags[@]}"
    # NES (fceumm) con rinomina simboli libretro
    nes_flags=(-DPATH_MAX=1024 -DFCEU_VERSION_NUMERIC=9900 -DFRONTEND_SUPPORTS_RGB565
        -D__LIBRETRO__ -Denviron_cb=nes_environ_cb
        -I"$root/src/emu/nes/src" -I"$root/src/emu/nes/src/drivers/libretro"
        -I"$root/src/emu/nes/src/drivers/libretro/libretro-common/include"
        -I"$root/src/emu/nes/src/input" -I"$root/src/emu/nes/src/boards")
    for f in "${emu_api[@]}"; do nes_flags+=("-D$f=nes_$f"); done
    for f in "$root"/src/emu/nes/src/boards/*.c "$root"/src/emu/nes/src/input/*.c; do
        emu_cc "src/emu/nes/src/${f#*src/emu/nes/src/}" "${nes_flags[@]}"
    done
    for src in drivers/libretro/libretro.c drivers/libretro/libretro_dipswitch.c; do
        emu_cc "src/emu/nes/src/$src" "${nes_flags[@]}"
    done
    for src in cart.c cheat.c crc32.c fceu-endian.c fceu-memory.c fceu.c fds.c fds_apu.c \
               file.c filter.c general.c input.c md5.c nsf.c palette.c ppu.c sound.c \
               state.c video.c vsuni.c ines.c unif.c x6502.c; do
        emu_cc "src/emu/nes/src/$src" "${nes_flags[@]}"
    done
    nes_lrc=src/emu/nes/src/drivers/libretro/libretro-common
    for src in streams/memory_stream.c compat/compat_posix_string.c compat/compat_snprintf.c \
               compat/compat_strcasestr.c compat/compat_strl.c compat/fopen_utf8.c \
               encodings/encoding_utf.c file/file_path.c file/file_path_io.c \
               streams/file_stream.c streams/file_stream_transforms.c string/stdstring.c \
               time/rtime.c vfs/vfs_implementation.c; do
        emu_cc "$nes_lrc/$src" "${nes_flags[@]}"
    done
    emu_cc src/emu/nes/nes_glue.c -DEMU_HAVE_NES=1 -I"$root/src/emu" \
        -I"$root/src/emu/nes/src/drivers/libretro/libretro-common/include"
    # Master System / Game Gear (smsplus-gx)
    sms_flags=(-std=gnu99 -D__LIBRETRO__ -DLSB_FIRST -DALIGN_DWORD -DMAME_PSG -DNOZIP_SUPPORT
        -I"$root/src/emu/sms" -I"$root/src/emu/sms/ports/libretro"
        -I"$root/src/emu/sms/ports/libretro/libretro-common/include"
        -I"$root/src/emu/sms/sound" -I"$root/src/emu/sms/sound/mame_sn76489"
        -I"$root/src/emu/sms/sound_output" -I"$root/src/emu/sms/cpu_cores/z80")
    for f in "${emu_api[@]}"; do sms_flags+=("-D$f=sms_$f"); done
    for src in loadrom.c memz80.c pio.c render.c sms.c system.c tms.c vdp.c \
               cpu_cores/z80/z80.c sound/fmintf.c sound/sound.c sound/ym2413.c \
               sound/mame_sn76489/sn76489.c ports/libretro/smsplus_libretro.c \
               ports/libretro/libretro-common/streams/memory_stream.c; do
        emu_cc "src/emu/sms/$src" "${sms_flags[@]}"
    done
    emu_cc src/emu/sms/sms_glue.c -DEMU_HAVE_SMS=1 -I"$root/src/emu" \
        -I"$root/src/emu/sms/ports/libretro/libretro-common/include"
    # Atari 7800 (prosystem)
    a78_flags=(-D__LIBRETRO__ -I"$root/src/emu/a7800/core"
        -I"$root/src/emu/a7800/libretro-common/include")
    for f in "${emu_api[@]}"; do a78_flags+=("-D$f=a78_$f"); done
    for src in core/libretro.c core/Bios.c core/BupChip.c core/Cartridge.c core/Database.c \
               core/Hash.c core/Maria.c core/Memory.c core/Palette.c core/Pokey.c \
               core/ProSystem.c core/Region.c core/Riot.c core/Sally.c core/Tia.c \
               bupboop/coretone/channel.c bupboop/coretone/coretone.c \
               bupboop/coretone/music.c bupboop/coretone/sample.c \
               libretro-common/compat/compat_posix_string.c \
               libretro-common/compat/compat_strcasestr.c libretro-common/compat/compat_snprintf.c \
               libretro-common/compat/compat_strl.c libretro-common/compat/fopen_utf8.c \
               libretro-common/encodings/encoding_utf.c libretro-common/file/file_path.c \
               libretro-common/file/file_path_io.c libretro-common/streams/file_stream.c \
               libretro-common/streams/file_stream_transforms.c libretro-common/string/stdstring.c \
               libretro-common/time/rtime.c libretro-common/vfs/vfs_implementation.c; do
        emu_cc "src/emu/a7800/$src" "${a78_flags[@]}"
    done
    emu_cc src/emu/a7800/a78_glue.c -DEMU_HAVE_A78=1 -I"$root/src/emu" \
        -I"$root/src/emu/a7800/libretro-common/include"
    # router dei core
    nongpl_def=(); [[ ${PSPLAY_NONGPL_CORES:-0} == 1 ]] && nongpl_def=(-DPSPLAY_NONGPL_CORES=1)
    emu_cc src/emu/emu_core.c "${nongpl_def[@]}" -DEMU_HAVE_GB=1 -DEMU_HAVE_MD=1 -DEMU_HAVE_PSX=1 \
        -DEMU_HAVE_NES=1 -DEMU_HAVE_SMS=1 -DEMU_HAVE_A78=1 -D__LIBRETRO__ \
        -I"$root/src/emu" -I"$root/src/emu/gb" -I"$root/src/emu/md/source" \
        -I"$root/src/emu/psx" -I"$root/src/emu/psx/include" \
        -I"$root/src/emu/psx/deps/libretro-common/include" \
        -I"$root/src/emu/nes/src/drivers/libretro/libretro-common/include" \
        -I"$root/src/emu/sms/ports/libretro/libretro-common/include" \
        -I"$root/src/emu/a7800/libretro-common/include"
    printf '==> [emu] core: GB/GBC, Mega Drive, PS1, NES, SMS/GG, Atari 7800\n'
fi

# ---- v7.13: client torrent dell'ELF = libtransmission 3.00 (MIT) + adapter pp_bt_download ----
# Stesse regole del Makefile dell'ELF: tutti i .c di libtransmission tranne
# crypto-utils-fallback.c (crittografia = backend mbedTLS), dht, b64, port PS5.
if [[ -z ${PTDL_SOURCES_FILE:-} && -d $root/src/vendor/transmission ]]; then
    tr_root="$root/src/vendor/transmission"
    tr_flags=(-I"$tr_root" -I"$tr_root/libtransmission" -I"$tr_root/port" -I"$root/src"
        -I"$root/src/psplay" -include "$tr_root/port/trconfig.h" "${pacbrew_cflags[@]}")
    for include in "${includes[@]}"; do tr_flags+=("-I$root/$include"); done
    tr_cc() {
        local src="$1"; shift
        local object="$build/obj/$src.o"
        mkdir -p "$(dirname "$object")"
        ninja_inputs=("$root/$src" "$root/tooling/prospero-clang18" "$target_compiler")
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
            PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
            sh "$root/tooling/prospero-clang18" \
            -std=gnu11 -O2 -w -ffunction-sections -fdata-sections -fno-omit-frame-pointer \
            "${tr_flags[@]}" "$@" -MD -MF "$object.d" -c "$root/$src" -o "$object"
        objects+=("$object")
    }
    for f in "$tr_root"/libtransmission/*.c "$tr_root"/dht/*.c "$tr_root"/b64/*.c "$tr_root"/port/*.c; do
        [[ $(basename "$f") == crypto-utils-fallback.c ]] && continue
        tr_cc "src/vendor/transmission/${f#"$tr_root"/}"
    done
    tr_cc src/vendor/ppbt/pp_bt_download.c -I"$root/src/vendor/ppbt"
    printf '==> [torrent] libtransmission 3.00 + pp_bt_download (dall ELF)\n'
fi

for name in app_crt app_cpp_runtime; do
    object="$build/obj/$name.o"
    ninja_inputs=("$native/$name.cpp" "$root/tooling/prospero-clang18" "$target_compiler")
    ninja_edge CXX "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
        PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
        sh "$root/tooling/prospero-clang18" \
        -std=c++20 -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
        -ffunction-sections -fdata-sections -MD -MF "$object.d" \
        -c "$native/$name.cpp" -o "$object"
done

link_inputs=("$build/obj/app_crt.o" "$build/obj/app_cpp_runtime.o" "${objects[@]}")
# v10.02: the C++ runtime with exceptions and RTTI (Spotify's cspot, as Spot5 links it); PS Play's own code stays
# -fno-exceptions -fno-rtti
link_inputs+=(--start-group "$sdk_root/target/lib/libc++.a" "$sdk_root/target/lib/libc++abi.a" "$sdk_root/target/lib/libunwind.a" --end-group)
for archive in "${archives[@]}"; do
    [[ $archive =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*\.a$ && -f $root/$archive ]] || {
        echo "invalid static archive: $archive" >&2; exit 2;
    }
    link_inputs+=("$root/$archive")
done
if (( ${#pacbrew_libs[@]} > 0 )); then
    link_inputs+=(--start-group "${pacbrew_libs[@]}" --end-group)
fi
# Extra import libraries (for example the OpenGL SDK's AGC stubs) are linked like
# SDK stubs and handed to the converter so their imports resolve to modules.
stub_paths=()
stub_options=()
for stub in "${import_stubs[@]}"; do
    [[ $stub =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*\.so$ && -f $root/$stub ]] || {
        echo "invalid import stub: $stub" >&2; exit 2;
    }
    stub_paths+=("$root/$stub")
    stub_options+=(--stub "$root/$stub")
done
# The OpenGL runtime needs the process-lifetime heap in src/runtime/app_heap.c.
wrap_options=()
# The splash picture is hidden when the app says so (src/runtime/runtime_shims.c).
# v7.18: percorsi /app0/assets reindirizzati alla copia leggibile (src/ppcore/app_paths.c)
if grep -qs '__wrap_fopen' "$root/src/ppcore/app_paths.c"; then
    for symbol in fopen access opendir stat open; do # v9.54: + open
        wrap_options+=("--wrap=$symbol")
    done
fi
# v9.84: the console's local time (src/runtime/local_time.c): the sandbox has no time zone, libc gave UTC
if grep -qs '__wrap_localtime_r' "$root/src/runtime/local_time.c"; then
    wrap_options+=("--wrap=localtime_r" "--wrap=localtime")
fi
if grep -qs '__wrap_sceSystemServiceHideSplashScreen' "$root/src/runtime/runtime_shims.c"; then
    wrap_options+=("--wrap=sceSystemServiceHideSplashScreen")
fi
# v7.25: stack minimo per ogni thread (src/runtime/thread_stack.c)
if grep -qs '__wrap_pthread_create' "$root/src/runtime/thread_stack.c"; then
    wrap_options+=("--wrap=pthread_create")
fi
if [[ -f $root/src/runtime/app_heap.c ]]; then
    for symbol in malloc calloc realloc free posix_memalign malloc_usable_size; do
        wrap_options+=("--wrap=$symbol")
    done
fi
# v1.005 build 32: refuse a link done by anything but LLD (builds 25-31 used an ld.bfd stand-in and never started)
lld_ver=$("$sdk_root/bin/prospero-lld" --version 2>/dev/null | head -1 || true)
case "$lld_ver" in
    LLD*|"Ubuntu LLD "*|*" LLD "[0-9]*) ;;   # b47: distro builds print "Ubuntu LLD 18.1.3" (still the real LLD)
    *) echo "linker check FAILED: prospero-lld is not LLD ('$lld_ver'); run tools/toolchain/restore_real_lld.sh" >&2; exit 2;;
esac
# v1.005: list-based ad blocking at the curl layer (src/ppcore/curl_adblock.c)
if grep -qs '^#define PP_ADBLOCK_WRAP 1' "$root/src/ppcore/curl_adblock.c"; then
    wrap_options+=("--wrap=curl_easy_setopt")
fi
# v1.005: curl network performance tuning (src/ppcore/curl_net_tune.c)
if grep -qs '__wrap_curl_easy_init' "$root/src/ppcore/curl_net_tune.c"; then
    for symbol in curl_easy_init curl_multi_init; do
        wrap_options+=("--wrap=$symbol")
    done
fi
# v9.82: linked HIGH (code at 0x100000000) like prospero-win's titles: the Windows host inside eboot.bin needs the low
# 2 GiB free for Wine. PSPLAY_PIE_LAYOUT=<ld script> overrides it. A low copy (eboot_safe.bin) is made after.
pie_layout=${PSPLAY_PIE_LAYOUT:-$native/ps5-pie-high.ld}
ninja_inputs=("$pie_layout" "$native/app-symbols.map" "$sdk_root/bin/prospero-lld")
for input in "${link_inputs[@]}" "${stub_paths[@]}" "$sdk_root"/target/lib/*.so; do
    [[ $input == -* ]] || ninja_inputs+=("$input")
done
if [[ -n ${pacbrew_root:-} ]]; then
    # pkg-config can return -l flags: track the libraries those flags search.
    while IFS= read -r -d '' input; do
        ninja_inputs+=("$input")
    done < <(find "$pacbrew_root" -type f \( -name '*.a' -o -name '*.so' \) -print0 | sort -z)
fi
ninja_edge LINK "$build/llvm-pie.elf" "$sdk_root/bin/prospero-lld" \
    -T "$pie_layout" --eh-frame-hdr --allow-multiple-definition "${wrap_options[@]}" \
    --version-script "$native/app-symbols.map" \
    -e _start -o "$build/llvm-pie.elf" "${link_inputs[@]}" \
    --as-needed "${stub_paths[@]}" "$sdk_root"/target/lib/*.so
ninja_inputs=("$build/llvm-pie.elf" "$tool" "${stub_paths[@]}" "$sdk_root"/target/lib/*.so)
ninja_edge CONVERT "$build/eboot.elf" "$tool" link --in "$build/llvm-pie.elf" --out "$build/eboot.elf" \
    "${stub_options[@]}" --stub-dir "$sdk_root/target/lib" --module-sdk "$module_sdk" \
    --companion-sdk "$companion_sdk" --file-name eboot.elf
# v1.005: PSVR2 enabler payloads — embedded come helper (come psplay-cheats.elf)
(cd "$root/tools/psvr2" && PS5_PAYLOAD_SDK="$sdk_root" bash build.sh) || true
python3 "$root/tools/gen_payload_blobs.py" "$root"   # v1.005 b37: payloads that must match the eboot, inside it
python3 "$root/tools/gen_webui_panel.py" "$root"   # v1.005 b38: the new web panel, served at /panel
python3 "$root/tools/gen_embedded_assets.py" "$root" "$build" # v9.54: all assets inside the eboot
ninja_run
# v8.43: stop if the app imports a function that crashes on the console (browser-only or missing)
python3 "$root/tools/check_imports.py" "$build/llvm-pie.elf" "$sdk_root/target/lib" || exit 1

app="$dist/$title_id"
rm -rf -- "$app"
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$build/eboot.elf" --out "$app/eboot.bin" \
    --magic "$fself_magic"
# v9.82: the same program linked LOW, as every PS Play before v9.82 (no Windows host room). If the high eboot.bin does
# not start on a console, renaming eboot_safe.bin to eboot.bin brings PS Play back.
if [[ $pie_layout != "$native/ps5-pie.ld" && ${PSPLAY_SAFE_EBOOT:-0} == 1 ]]; then # v9.84: on request only (the high eboot works)
    "$sdk_root/bin/prospero-lld" -T "$native/ps5-pie.ld" --eh-frame-hdr --allow-multiple-definition "${wrap_options[@]}" \
        --version-script "$native/app-symbols.map" -e _start -o "$build/llvm-pie-low.elf" "${link_inputs[@]}" \
        --as-needed "${stub_paths[@]}" "$sdk_root"/target/lib/*.so
    "$tool" link --in "$build/llvm-pie-low.elf" --out "$build/eboot-low.elf" \
        "${stub_options[@]}" --stub-dir "$sdk_root/target/lib" --module-sdk "$module_sdk" \
        --companion-sdk "$companion_sdk" --file-name eboot.elf
    "$tool" self --sign --in "$build/eboot-low.elf" --out "$app/eboot_safe.bin" --magic "$fself_magic"
fi

cp "$param" "$app/sce_sys/param.json"
for asset in icon0.png pic0.dds pic1.dds snd0.at9; do
    [[ -f $root/sce_sys/$asset ]] && cp "$root/sce_sys/$asset" "$app/sce_sys/$asset"
done
# v9.54: every asset is inside the eboot (src/ppcore/embedded_assets.c, extracted to <root>/appassets at start):
# the app folder keeps only the few files generated below (version, manifest, symbols, indexes)
mkdir -p "$app/assets"
# v9.58: fonts and sounds stay real files - the UI kit opens them before the boot screen can unpack the eboot
# (v9.54/v9.57 hung on the splash: no fonts on the first start)
# v10.01: only what is read before the splash, in as few files as possible (copying, updating and deleting PS Play
# was slow with ~200 loose files): the 7 font atlases, and ONE sfx.bank with every sound effect (tools/make_sfx_bank.py,
# read by audio::SoundBank::load). Music and the font licences are in assets.pak only (extracted to /data/ps_play).
mkdir -p "$app/assets/fonts" "$app/assets/audio"
cp "$root"/assets/fonts/*.huifont "$app/assets/fonts/"
# v1.005: the boot animation must play BEFORE the embedded assets are unpacked, so ship boot.mp4 as a real file next
# to the eboot (at /app0/assets/boot.mp4), not only inside assets.pak.
# v1.005: the boot animation is a frame pack (bootanim/bootanim.pak: baseline JPEG frames + 48 kHz PCM) shipped in the APP
# ROOT (/app0/bootanim.pak), outside assets/: /app0/assets/... is redirected to the unpacked copy, which does not exist
# yet while the animation plays
[[ -f "$root/bootanim/bootanim.pak" ]] && cp "$root/bootanim/bootanim.pak" "$app/bootanim.pak" && echo "boot animation: bootanim.pak shipped"
python3 "$root/tools/make_sfx_bank.py" "$root/assets/audio/sfx" "$app/assets/audio/sfx.bank"
# v9.59: the other assets travel as ONE file next to the eboot (was inside the eboot: its memory starved textures)
cp "$build/embedded_assets.blob" "$app/assets.pak"
# v9.78: the Windows kit's volumes (wine-1..n.pak) next to assets.pak; hard links when possible (they are large)
rm -f "$app"/wine-*.pak
for vol in "$build"/wine-*.pak; do
    [[ -f $vol ]] || continue
    ln -f "$vol" "$app/$(basename "$vol")" 2>/dev/null || cp "$vol" "$app/$(basename "$vol")"
done
# v7.51 (PS Play): l'helper del jailbreak deve stare NEL pacchetto. L'app lo cerca in
# /app0/helper/PSPlay-Helper.elf e lo invia a elfldr quando etaHEN non e' disponibile.
# Prima veniva copiato a mano dopo la build, che pero' ricrea questa cartella da zero:
# dalla v7.48 alla v7.50 il file e' sparito e le console senza etaHEN restavano in sandbox.
if [[ -f $root/helper/PSPlay-Helper.elf ]]; then
    mkdir -p "$app/helper"
    cp "$root/helper/PSPlay-Helper.elf" "$app/helper/PSPlay-Helper.elf"
else
    echo "ATTENZIONE: helper/PSPlay-Helper.elf mancante: il jailbreak autonomo non funzionera'" >&2
fi
# Directory listing returns nothing under /app0 on the console, so each
# audio folder carries an index of its files (read by save::list_files).
for dir in "$app/assets/audio/music" "$app"/assets/audio/sfx/*/; do
    [[ -d $dir ]] || continue
    (cd "$dir" && find . -maxdepth 1 -type f ! -name index.txt -printf '%f\n' | LC_ALL=C sort > index.txt)
done
# v7.18: manifesto di tutti gli asset di PS Play (audio e font li legge il kit): l'app li copia
# all'avvio con open/read, perche' sulla console le cartelle di /app0 non si possono elencare
# v8.10: the app's version string (installation check). v8.32: written BEFORE the manifest, so it
# is listed and copied at startup like every other asset.
# v1.005 b36: from version.hpp (the source of truth). It used to grep a FIXED "v1.004 RC" out of log::init, so the
# installed folder always read "v1.004 RC" (a false "older copy" warning at boot); with log::init built from the macro
# that grep matched nothing and stopped the build here.
app_ver=$(sed -n 's/^#define PSPLAY_VERSION "\(.*\)"$/\1/p' "$root/src/psplay/version.hpp")
app_bld=$(sed -n 's/^#define PSPLAY_BUILD \([0-9][0-9]*\)$/\1/p' "$root/src/psplay/version.hpp")
[[ -n $app_ver && -n $app_bld ]] || { echo "version.hpp: PSPLAY_VERSION / PSPLAY_BUILD not found" >&2; exit 2; }
echo "PS Play Native GL v$app_ver build $app_bld" > "$app/assets/app_version.txt"
(cd "$app/assets" && find . -type f ! -path './audio/*' ! -path './fonts/*' ! -name manifest.txt \
    -printf '%P|%s\n' | LC_ALL=C sort > manifest.txt)
# v8.10: function names for crash logs (read by psplay::log::symbolize_last_crash).
# Written after manifest.txt on purpose: it is read in place, not copied at startup.
nm_bin=$(command -v llvm-nm || command -v nm || true)
if [[ -n $nm_bin ]]; then
    "$nm_bin" -C "$build/llvm-pie.elf" 2>/dev/null |
        awk '$2 ~ /^[tTwW]$/ { a = $1; $1 = ""; $2 = ""; sub(/^  /, ""); print a " " substr($0, 1, 160) }' |
        LC_ALL=C sort > "$app/assets/symbols.txt"
fi
# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)
if [[ -d $app/assets/catalogs ]]; then
    (cd "$app/assets/catalogs" && find . -maxdepth 1 -type f -name '*.json' -printf '%f\n' | LC_ALL=C sort > index.txt)
fi

[[ -f $root/runtime/libc.prx ]] || bash "$root/tools/rebuild-libc.sh"
(cd "$root/runtime" && sha256sum --check --strict libc.prx.sha256)
runtime_modules=("$root/runtime/libc.prx")
additional_runtime=()
[[ -z ${APP_RUNTIME_MODULES:-} ]] || read -r -a additional_runtime <<< "$APP_RUNTIME_MODULES"
for source in "${additional_runtime[@]}"; do
    [[ $source =~ ^\.local/runtime/[A-Za-z0-9._-]+\.prx$ && -f $root/$source ]] || {
        echo "invalid runtime module: $source" >&2; exit 2;
    }
    runtime_modules+=("$root/$source")
done
declare -A runtime_names=()
for input in "${runtime_modules[@]}"; do
    name=${input##*/}
    [[ $name =~ ^[A-Za-z0-9._-]+\.prx$ && -z ${runtime_names[$name]+present} ]] || {
        echo "invalid or duplicate runtime module name: $name" >&2; exit 2;
    }
    runtime_names[$name]=present
    magic=$(python3 - "$input" <<'PY'
import struct, sys
with open(sys.argv[1], "rb") as stream:
    print(f"{struct.unpack('<I', stream.read(4))[0]:08x}")
PY
)
    if [[ $magic == 1d3d154f || $magic == eef51454 ]]; then
        cp "$input" "$app/sce_module/$name"
    else
        "$tool" self --sign --in "$input" --out "$app/sce_module/$name"
    fi
    "$tool" self --inspect --file "$app/sce_module/$name"
done
# v9.82: no second executable any more - the Windows host is inside eboot.bin (main.cpp -> pw_host_main)
rm -f "$app/eboot_win.bin"
"$tool" self --inspect --file "$app/eboot.bin"

printf '==> [zip] Archiving the application folder\n'
(cd "$dist" && python3 -m zipfile -c "$title_id.zip" "$title_id")

if [[ $format == ffpkg || $format == all ]]; then
    ufs2tool=$(bash "$root/tools/setup-packaging-dependencies.sh" ffpkg)
    rm -f -- "$dist/$title_id.ffpkg"
    "$ufs2tool" makefs -S 4096 -b 20% -t ffs \
        -o version=2,bsize=32768,fsize=4096,minfree=0,softupdates=0,optimization=space \
        "$dist/$title_id.ffpkg" "$app"
    python3 - "$dist/$title_id.ffpkg" <<'PY'
import struct, sys
with open(sys.argv[1], "rb") as stream:
    stream.seek(0x1055c)
    if struct.unpack("<I", stream.read(4))[0] != 0x19540119:
        raise SystemExit("FFPKG is missing the UFS2 superblock magic")
PY
fi
if [[ $format == ffpfsc || $format == all ]]; then
    mkpfs=$(bash "$root/tools/setup-packaging-dependencies.sh" ffpfsc)
    rm -f -- "$dist/$title_id.ffpfsc"
    "$mkpfs" pack folder --no-adjust-output-file-extension \
        --version PS5 --verify "$app" "$dist/$title_id.ffpfsc"
fi

printf 'Build complete.\nApp folder: %s\n' "$app"
printf 'Folder ZIP: %s\n' "$dist/$title_id.zip"
[[ $format != ffpkg && $format != all ]] || printf 'FFPKG:     %s\n' "$dist/$title_id.ffpkg"
[[ $format != ffpfsc && $format != all ]] || printf 'FFPFSC:    %s\n' "$dist/$title_id.ffpfsc"
