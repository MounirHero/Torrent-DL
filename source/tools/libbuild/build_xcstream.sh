#!/bin/bash
# PS Play v10.02 - builds third_party/prebuilt/webrtc/libxcstream.a from third_party/src/xcstream (PSBox's stream code
# + PS Play's shims, see its README). C++ with exceptions and RTTI; needs libpsdc.a's headers (build_webrtc.sh).
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); S=$R/third_party/src/xcstream; W=$R/third_party/src/webrtc; O=${1:-/tmp/xcs_obj}; rm -rf "$O"; mkdir -p "$O"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
H=$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include
X="-x c++ -std=gnu++20 -O2 -w -fexceptions -fcxx-exceptions -frtti -funwind-tables -ffunction-sections -fdata-sections -DNDEBUG -D_GNU_SOURCE \
  -DRTC_STATIC -include pthread.h -I$S -I$W/libdatachannel/include -I$W/plog/include -I$H"
for f in $S/stream/*.cpp $S/util/json.cpp $S/util/log_shim.cpp $S/platform/platform_shim.cpp $S/xcloud/gssv_shim.cpp $S/xcs_api.cpp; do
  $CC $X -c $f -o $O/xcs_$(basename $f).o
done
rm -f $R/third_party/prebuilt/webrtc/libxcstream.a; ${AR:-llvm-ar} rcs $R/third_party/prebuilt/webrtc/libxcstream.a $O/*.o
cp $S/include/xcstream.h $R/third_party/prebuilt/webrtc/include/
echo "libxcstream.a: $(ls $O/*.o | wc -l) objects"
