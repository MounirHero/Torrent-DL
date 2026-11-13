#!/bin/bash
# PS Play v10.02: Spotify core (cspot + bell + tremor + nanopb, from Spot5 - GPL-3.0-or-later) for the PS5.
# mbedTLS 3.6.6 (third_party/prospero-win-host/third_party/mbedtls-publication) is compiled with it and EVERY mbedtls_/psa_
# symbol, defined or used, is renamed s5_* (PS Play itself links mbedTLS 2.28: same names, other ABI).
# Output: third_party/prebuilt/spot5/libspot5core.a
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
sdk=$root/.deps/native/ps5-payload-sdk
d=$root/third_party/spot5
cspot=$d/cspot; bell=$cspot/bell; gen=$d/generated
mbed=$root/.deps/src/mbedtls-3.6.4   # b99: the mbedTLS Spot5 builds with (its make deps)
out=$root/build/spot5; rm -rf "$out"; mkdir -p "$out/o" "$root/third_party/prebuilt/spot5"
cc() { env PS5_PAYLOAD_SDK="$sdk" PS5_CLANG=clang USE_CCACHE=0 sh "$root/tooling/prospero-clang18" "$@"; }
cfg="-DMBEDTLS_USER_CONFIG_FILE=\"$d/mbedtls_ps5_config.h\""
defs=(-DBELL_TASK_MIN_STACK=1048576 -DCSPOT_CDN_CHUNK_SIZE=262144 -DBELL_DISABLE_FMT -DBELL_DISABLE_REGEX -DPB_ENABLE_MALLOC -DPB_FIELD_32BIT "$cfg")
inc=(-I"$mbed/include" -I"$bell/main/io/include" -I"$bell/main/utilities/include" -I"$bell/main/platform" -I"$bell/external/nanopb"
     -I"$bell/external/nlohmann_json/include" -I"$cspot/include" -I"$gen" -I"$bell/external/tremor" -I"$bell/external/civetweb/include")
fail=0
for f in "$mbed"/library/*.c; do cc -std=c11 -O2 -w -ffunction-sections -fdata-sections -D__unix__ "$cfg" -I"$mbed/include" -I"$mbed/library" -c "$f" -o "$out/o/m_$(basename "$f").o" || { echo "FAIL $f"; fail=1; }; done
srcs=("$bell/main/io/TLSSocket.cpp" "$bell/main/io/SocketStream.cpp" "$bell/main/io/URLParser.cpp" "$bell/main/io/HTTPClient.cpp" "$bell/main/io/X509Bundle.cpp"
      "$bell/main/utilities/BellLogger.cpp" "$bell/main/utilities/BellUtils.cpp" "$bell/main/utilities/Crypto.cpp" "$bell/main/utilities/NanoPBHelper.cpp"
      "$bell/main/utilities/NanoPBExtensions.cpp" "$bell/main/platform/linux/WrappedSemaphore.cpp" "$bell/main/io/BellHTTPServer.cpp" "$bell/external/civetweb/CivetServer.cpp")
for n in AccessKeyFetcher ApResolve AuthChallenges LoginBlob MercurySession PlainConnection Session ShannonConnection Shannon TimeProvider Utils \
         TrackQueue TrackReference CDNAudioFile PlaybackState SpircHandler TrackPlayer; do srcs+=("$cspot/src/$n.cpp"); done
for f in "${srcs[@]}"; do cc -std=c++17 -O2 -w -fexceptions -frtti -ffunction-sections -fdata-sections "${defs[@]}" "${inc[@]}" -c "$f" -o "$out/o/b_$(basename "$f").o" || { echo "FAIL $f"; fail=1; }; done
csrcs=("$bell/main/io/picohttpparser.c" "$bell/main/utilities/aes.c" "$bell/external/civetweb/civetweb.c" "$bell/external/nanopb/pb_common.c"
       "$bell/external/nanopb/pb_decode.c" "$bell/external/nanopb/pb_encode.c" "$gen"/protobuf/*.pb.c)
for f in $(ls "$bell"/external/tremor/*.c | grep -v ivorbisfile_example); do csrcs+=("$f"); done
for f in "${csrcs[@]}"; do cc -std=c11 -O2 -w -ffunction-sections -fdata-sections "${defs[@]}" "${inc[@]}" -c "$f" -o "$out/o/c_$(basename "$f").o" || { echo "FAIL $f"; fail=1; }; done
# rename mbedTLS 3 / PSA everywhere
"$sdk/bin/llvm-nm" -g --defined-only "$out"/o/m_*.o 2>/dev/null | awk '{print $3}' | grep -E '^(mbedtls_|psa_|MBEDTLS_)' | sort -u | awk '{print $1" s5_"$1}' > "$out/rename.txt"
for o in "$out"/o/*.o; do "$sdk/bin/llvm-objcopy" --redefine-syms="$out/rename.txt" "$o"; done
rm -f "$root/third_party/prebuilt/spot5/libspot5core.a"
"$sdk/bin/llvm-ar" rcs "$root/third_party/prebuilt/spot5/libspot5core.a" "$out"/o/*.o
echo "objects: $(ls "$out"/o | wc -l), renamed symbols: $(wc -l < "$out/rename.txt"), fail=$fail"