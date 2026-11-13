#!/bin/bash
# PS Play WebKit port, phase 1: JavaScriptCore (JSCOnly, C loop, static) for PS5. Waits for build_deps.sh.
. /home/claude/toolchain/env.sh
export PS5_PAYLOAD_SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
P=/home/claude/wkdeps; PBROOT=/home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot
export PATH=$P/bin:$P/cmake/bin:/home/claude/gnutools/bin:$P/ruby/bin:$PATH
while ! grep -q DEPS_DONE $P/deps.log; do sleep 30; done
SRC=$(ls -d /home/claude/wk/src/*/); B=/home/claude/wkbuild/jsc
mkdir -p $B
echo "=== configure $(date +%T)"
cmake -S $SRC -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PS5_PAYLOAD_SDK/toolchain/prospero.cmake \
  -DCMAKE_FIND_ROOT_PATH="$PBROOT" -DCMAKE_PREFIX_PATH=/user/homebrew -DCMAKE_MAKE_PROGRAM=$P/bin/ninja \
  -DPORT=JSCOnly -DCMAKE_BUILD_TYPE=Release -DENABLE_STATIC_JSC=ON -DENABLE_JIT=OFF -DENABLE_C_LOOP=ON \
  -DENABLE_DFG_JIT=OFF -DENABLE_FTL_JIT=OFF -DENABLE_SAMPLING_PROFILER=OFF -DENABLE_REMOTE_INSPECTOR=OFF \
  -DUSE_SYSTEM_MALLOC=ON -DDEVELOPER_MODE=OFF -DENABLE_API_TESTS=OFF -DENABLE_TOOLS=OFF -DCMAKE_C_FLAGS_RELEASE="-O2 -g0 -DNDEBUG" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -g0 -DNDEBUG" > $P/jsc_configure.log 2>&1 || { echo CONFIGURE_FAIL; exit 1; }
echo "=== build $(date +%T)"
ninja -C $B -j1 -k 0 JavaScriptCore > $P/jsc_build.log 2>&1; echo "BUILD_RC=$? $(date +%T)"
