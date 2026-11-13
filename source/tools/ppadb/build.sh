#!/bin/sh
# PS Play Android Link: builds the ppadb payload (ADB client for Android wireless debugging) and its blob for the app.
# Own Mbed TLS 3.6.6 (third_party/archives, extracted once) - PS Play itself keeps Mbed TLS 2.28. SPAKE2 = BoringSSL's
# spake25519.cc + curve25519.cc UNMODIFIED (tools/ppadb/boringssl: only the files they need) + bssl_shim.cc.
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); D=$R/tools/ppadb; SDK=${PS5_PAYLOAD_SDK:-$R/.deps/native/ps5-payload-sdk}
W=${1:-/tmp/ppadb_build}; MB=$W/mbedtls-3.6.6; mkdir -p "$W/mb3" "$W/obj"
[ -d "$MB" ] || tar xjf "$R/third_party/archives/mbedtls-3.6.6.tar.bz2" -C "$W"
CC="$SDK/bin/prospero-clang"; CXX="$SDK/bin/prospero-clang++"; CFG='-DMBEDTLS_USER_CONFIG_FILE="mbedtls3_user_config.h"'
if [ ! -f "$W/libmbedtls3.a" ]; then
  n=0; for f in "$MB"/library/*.c; do
    ( $CC -O2 -std=gnu11 -w -I"$MB/include" -I"$MB/library" -I"$D" "$CFG" -c "$f" -o "$W/mb3/$(basename "$f" .c).o" ) &
    n=$((n+1)); [ $((n % 8)) -eq 0 ] && wait
  done; wait
  ${AR:-llvm-ar} rcs "$W/libmbedtls3.a" "$W"/mb3/*.o
fi
BI="-I$D/boringssl/include -I$D/boringssl/crypto"
python3 - "$D" "$W" << 'PY'   # the scrcpy server, embedded (phase 2)
import sys; D, W = sys.argv[1], sys.argv[2]
b = open(D + '/scrcpy-server-v5.0.1', 'rb').read()
rows = [','.join(str(x) for x in b[i:i+64]) for i in range(0, len(b), 64)]
open(W + '/scrcpy_server_blob.h', 'w').write('// GENERATED: scrcpy-server v5.0.1 (Apache-2.0, Genymobile)\nstatic const unsigned char g_scrcpy_server[] = {\n' + ',\n'.join(rows) + '\n};\n')
PY
$CXX -O2 -std=c++17 -w -DOPENSSL_NO_ASM $BI -c "$D/boringssl/crypto/curve25519/spake25519.cc" -o "$W/obj/spake25519.o"
$CXX -O2 -std=c++17 -w -DOPENSSL_NO_ASM $BI -c "$D/boringssl/crypto/curve25519/curve25519.cc" -o "$W/obj/curve25519.o"
$CXX -O2 -std=c++17 -w -DOPENSSL_NO_ASM $BI -I"$MB/include" -I"$D" "$CFG" -c "$D/bssl_shim.cc" -o "$W/obj/bssl_shim.o"
$CC -O2 -std=gnu11 -w -c "$D/ppadb_entropy.c" -o "$W/obj/ppadb_entropy.o"
$CXX -O2 -std=c++17 -w -fno-exceptions -DOPENSSL_NO_ASM -I"$D/boringssl/include" -I"$MB/include" -I"$D" -I"$W" "$CFG" -c "$D/ppadb.cpp" -o "$W/obj/ppadb.o"
$CXX -o "$R/assets/payloads/ppadb.elf" "$W"/obj/*.o "$W/libmbedtls3.a" -lkernel_sys
python3 - "$R" << 'PY'
import sys; R=sys.argv[1]
elf=open(R+'/assets/payloads/ppadb.elf','rb').read()
rows=[','.join(str(b) for b in elf[i:i+64]) for i in range(0,len(elf),64)]
open(R+'/src/ppcore/ppadb_blob.c','w').write('/* GENERATED from tools/ppadb: PS Play Android Link (ADB client payload) */\nconst unsigned char g_ppadb_elf[] = {\n'+',\n'.join(rows)+'\n};\nconst unsigned long g_ppadb_elf_size = sizeof(g_ppadb_elf);\n')
print('ppadb.elf', len(elf), 'bytes')
PY
