#!/bin/bash
# PS Play v10.02 - builds third_party/prebuilt/webrtc/libgfnstream.a from third_party/src/gfnstream (OpenNOW-PS5's
# SDP/NVST/input code + PS Play's libdatachannel/curl core, GPL-3.0-or-later). C++ with exceptions and RTTI.
# Uses xcstream's H264Receiver (linked from libxcstream.a) and libpsdc.a's libdatachannel.
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); S=$R/third_party/src/gfnstream; W=$R/third_party/src/webrtc; O=${1:-/tmp/gfns_obj}; rm -rf "$O"; mkdir -p "$O"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
H=$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include
X="-x c++ -std=gnu++20 -O2 -w -fexceptions -fcxx-exceptions -frtti -funwind-tables -ffunction-sections -fdata-sections -DNDEBUG -D_GNU_SOURCE \
  -DRTC_STATIC -include pthread.h -I$S -I$S/stream -I$R/third_party/src -I$R/third_party/src/xcstream -I$R/src -I$W/libdatachannel/include -I$W/plog/include -I$H"
fail=0
for f in $S/stream/sdp.cpp $S/stream/nvst_sdp.cpp $S/gfns_api.cpp; do
  $CC $X -c $f -o $O/gfns_$(basename $f).o || { echo "FAIL $f"; fail=1; }
done
rm -f $R/third_party/prebuilt/webrtc/libgfnstream.a; ${AR:-llvm-ar} rcs $R/third_party/prebuilt/webrtc/libgfnstream.a $O/*.o
cp $S/include/gfnstream.h $R/third_party/prebuilt/webrtc/include/
echo "libgfnstream.a: $(ls $O/*.o | wc -l) objects fail=$fail"
