#!/bin/bash
# PS Play v1.004: builds the elevated browser-scan payload -> assets/payloads/bckscan.elf and src/ppcore/bckscan_blob.c
# Links only: tools/bckscan (main + entropy shim) + src/ppcore/pp_browser_cookie.c + pp_tls.c + mbedtls (src/psplay/mbedtls).
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); SDK=${PS5_PAYLOAD_SDK:-$R/.deps/native/ps5-payload-sdk}; O=${1:-/tmp/bckscan_obj}
rm -rf "$O"; mkdir -p "$O"
INC="-I$SDK/target/include -I$R/src/ppcore -I$R/src -I$R/src/psplay"
CC="$SDK/bin/prospero-clang -O2 -std=gnu11 -w -DPP_BCK_SDK_MDBG $INC"
for f in "$R"/src/psplay/mbedtls/*.c; do $CC -c "$f" -o "$O/mb_$(basename "$f").o"; done
for f in "$R/src/ppcore/pp_browser_cookie.c" "$R/src/ppcore/pp_tls.c" "$R/tools/bckscan/bckscan_main.c" "$R/tools/bckscan/bckscan_entropy.c"; do
  $CC -c "$f" -o "$O/$(basename "$f").o"
done
$SDK/bin/prospero-clang -o "$R/assets/payloads/bckscan.elf" "$O/bckscan_main.c.o" "$O/pp_browser_cookie.c.o" "$O/pp_tls.c.o" \
  "$O/bckscan_entropy.c.o" -Wl,--start-group "$O"/mb_*.o -Wl,--end-group -lkernel_sys
python3 - "$R" << 'PY'
import sys; R=sys.argv[1]
elf=open(R+'/assets/payloads/bckscan.elf','rb').read()
rows=[','.join(str(b) for b in elf[i:i+64]) for i in range(0,len(elf),64)]
open(R+'/src/ppcore/bckscan_blob.c','w').write('/* GENERATED from tools/bckscan: the elevated browser-scan payload */\nconst unsigned char g_bckscan_elf[] = {\n'+',\n'.join(rows)+'\n};\nconst unsigned long g_bckscan_elf_len = %dUL;\n'%len(elf))
print('bckscan.elf', len(elf), 'bytes')
PY
