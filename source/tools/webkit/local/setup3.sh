#!/bin/bash
# after setup2: configure WebKit JSCOnly (C loop, static) for PS5 and build JavaScriptCore - background, hours
. /home/claude/wkport/env.sh
cd /home/claude/wkport
while ! grep -q WPE_DONE setup2.log; do sleep 30; done
W=/home/claude/wk/src/PS5-WebKit-11.x-main
cmake -S $W -B jsc-build -G Ninja -DPORT=JSCOnly -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=/home/claude/wkport/ps5-local.cmake -DCMAKE_MAKE_PROGRAM=/home/claude/wkport/bin/ninja \
  -DCMAKE_C_FLAGS="-g0" -DCMAKE_CXX_FLAGS="-g0" \
  -DENABLE_STATIC_JSC=ON -DENABLE_JIT=OFF -DENABLE_C_LOOP=ON -DENABLE_DFG_JIT=OFF -DENABLE_FTL_JIT=OFF \
  -DENABLE_WEBASSEMBLY=OFF -DENABLE_SAMPLING_PROFILER=OFF -DUSE_SYSTEM_MALLOC=ON -DENABLE_REMOTE_INSPECTOR=OFF \
  -DENABLE_RESOURCE_USAGE=OFF -DDEVELOPER_MODE=OFF -DENABLE_API_TESTS=OFF -DICU_ROOT=$P \
  -DRUBY_EXECUTABLE=/home/claude/wkport/bin/ruby -DRuby_EXECUTABLE=/home/claude/wkport/bin/ruby > jsc-configure.log 2>&1
echo CONFIGURE_RC=$?
ninja -C jsc-build -j1 -k 0 JavaScriptCore > jsc-build.log 2>&1
echo BUILD_RC=$?
