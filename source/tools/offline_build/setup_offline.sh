#!/usr/bin/env bash
# v9.33: build environment without network (Claude sandbox): everything from the user's uploads.
# Usage: bash tools/offline_build/setup_offline.sh <uploads dir> <toolchain dir>
# Uploads expected (pinned hashes are checked by the normal setup scripts):
#   ps5-payload-sdk*.zip (v0.42), zlib-1.3.2*.tar.gz, ps5-payload-dev*.tar.gz (pacbrew v0.40.2),
#   ps5-opengl-sdk-1.0.0*.tar.gz, rarlinux-x64*.tar.gz, clang+llvm 18.1.8 ubuntu-18.04 tar.xz in 4 rar volumes.
# Then: . <toolchain>/env.sh && make app PS5_OPENGL_PREFIX= APP_RUNTIME_MODULES= HOST_CXX=clang++ USE_CCACHE=0 BUILD_JOBS=1
# (start it with setsid nohup ... &: a plain background job is killed when the tool call ends).
set -euo pipefail
up=$(realpath "$1"); tc=$(realpath -m "$2"); root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
one() { ls "$up"/$1 2>/dev/null | head -1; }
mkdir -p "$tc/bin" "$tc/compat" "$tc/vol"
# 1. LLVM 18 (only the tools the build uses, streamed: the 5 GB tar is never written to disk)
if [[ ! -x $tc/llvm18/bin/clang-18 ]]; then
    tar -xzf "$(one 'rarlinux-x64*')" -C "$tc"
    i=1; for v in $(ls "$up"/clang*llvm*18*part*.rar | sort); do ln -sf "$v" "$tc/vol/clang.part$i.rar"; i=$((i+1)); done
    P=clang+llvm-18.1.8-x86_64-linux-gnu-ubuntu-18.04; L=()
    for b in clang-18 clang clang++ clang-cpp lld ld.lld llvm-ar llvm-ranlib llvm-nm llvm-objcopy llvm-strip llvm-readobj \
        llvm-readelf llvm-config llvm-objdump llvm-symbolizer llvm-addr2line llvm-size; do L+=("$P/bin/$b"); done
    "$tc/rar/unrar" p -inul "$tc/vol/clang.part1.rar" | xz -dc | tar -x -C "$tc" "${L[@]}" "$P/lib/clang/18/include" \
        "$P/lib/clang/18/lib/x86_64-unknown-linux-gnu/libclang_rt.builtins.a" \
        "$P/lib/clang/18/lib/x86_64-unknown-linux-gnu/clang_rt.crtbegin.o" "$P/lib/clang/18/lib/x86_64-unknown-linux-gnu/clang_rt.crtend.o"
    mv "$tc/$P" "$tc/llvm18"
    # prepare-opengl.sh looks for the old runtime layout
    mkdir -p "$tc/llvm18/lib/clang/18/lib/linux"
    ln -sf ../x86_64-unknown-linux-gnu/libclang_rt.builtins.a "$tc/llvm18/lib/clang/18/lib/linux/libclang_rt.builtins-x86_64.a"
fi
# 2. libtinfo.so.5 stub (the release binaries need it, the host has ncurses 6) and the ninja substitute
gcc -shared -fPIC -O2 -Wl,--version-script="$root/tools/offline_build/tinfo5.map" -Wl,-soname,libtinfo.so.5 \
    -o "$tc/compat/libtinfo.so.5" "$root/tools/offline_build/tinfo5.c"
command -v ninja >/dev/null || install -m 755 "$root/tools/offline_build/ninja" "$tc/bin/ninja"
printf 'export PATH=%s/bin:%s/llvm18/bin:$PATH\nexport LD_LIBRARY_PATH=%s/compat\n' "$tc" "$tc" "$tc" > "$tc/env.sh"
. "$tc/env.sh"
# 3. .deps from the uploads (symlinks, no copies; the setup scripts check the pinned hashes)
cd "$root"
mkdir -p .deps/native/zlib .deps/pacbrew .deps/ps5-opengl
[[ -x .deps/native/ps5-payload-sdk/bin/prospero-lld ]] || unzip -q -o "$(one 'ps5-payload-sdk*.zip')" -d .deps/native
ln -sf "$(one 'zlib-1*3*2*')" .deps/native/zlib/zlib-1.3.2.tar.gz
ln -sf "$(one 'ps5-payload-dev*')" .deps/pacbrew/ps5-payload-dev-v0.40.2.tar.gz
ln -sf "$(one 'ps5-opengl-sdk*')" .deps/ps5-opengl/ps5-opengl-sdk-1.0.0.tar.gz
bash tools/setup-native-dependencies.sh
bash tools/setup-pacbrew-dependencies.sh --all
bash tools/prepare-opengl.sh
echo "ready: . $tc/env.sh"
