#!/bin/sh
# pplogd: read-only log server payload (port 2130), for when PS Play does not start. Send it to elfldr :9021.
set -e
cd "$(dirname "$0")"
SDK=${PS5_PAYLOAD_SDK:-$(cd ../.. && pwd)/.deps/native/ps5-payload-sdk}
"$SDK/bin/prospero-clang" -O2 -std=gnu11 -Wall -I"$SDK/target/include" -I"$SDK/target/include/ps5" -lkernel_sys pplogd.c -o "${1:-pplogd.elf}"
echo "pplogd.elf built"
