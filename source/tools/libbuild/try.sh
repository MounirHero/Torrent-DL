#!/bin/bash
# usage: try.sh NAME "include flags" "extra defs" file...
R=/home/claude/nat/ps5-homebrew-ui
NAME=$1; INC=$2; DEFS=$3; shift 3
B=/home/claude/libbuild/$NAME; mkdir -p $B; cd $B; rm -f *.o
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=/home/claude/hostbin/clang-18 USE_CCACHE=0 sh $R/tooling/prospero-clang18"
ok=0; fail=0
for f in "$@"; do
  if [[ $f == *.cpp || $f == *.cc ]]; then std="-std=c++20 ${EXC:--fno-exceptions -fno-rtti}"; else std="-std=gnu11"; fi
  o=$(echo "$f" | md5sum | cut -c1-8)_$(basename "$f").o
  if $CC $std -O2 -w -ffunction-sections -fdata-sections $DEFS $INC -I$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include -c "$f" -o "$o" 2>/tmp/try_err.txt; then ok=$((ok+1)); else fail=$((fail+1)); echo "FAIL $(basename $f): $(grep -m1 -E 'error' /tmp/try_err.txt | sed 's|.*/||' | cut -c1-170)"; fi
done
echo "== $NAME: $ok ok, $fail falliti"
