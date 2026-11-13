#!/bin/bash
# PS Play v1.005 build 32: puts the REAL LLD 18.1.8 back in the toolchain.
# Builds 25-31 were linked by an ld.bfd stand-in (no .eh_frame_hdr, ELF type patched by hand) and did not start
# on the console; build 24 (last verified) used a real LLD. Source: the official LLVM 18.1.8 release in the uploads
# (4 RAR volumes holding one 1 GB tar.xz) - streamed, only bin/lld is written (124 MB).
set -euo pipefail
UP=${1:-/mnt/user-data/uploads}; HERE=$(cd "$(dirname "$0")" && pwd); DST=/home/claude/lldreal
mkdir -p "$DST/bin" "$DST/lib" /tmp/rart /tmp/rv /tmp/lldx
tar -xzf "$UP/rarlinux-x64-730b1_tar.gz" -C /tmp/rart
for i in 1 2 3 4; do ln -sf "$UP/clang_llvm-18_1_8-x86_64-linux-gnu-ubuntu-18_04_tar_part${i}_1.rar" /tmp/rv/llvm.part$i.rar; done
# the volumes were renamed: rar finds the next one only with .partN.rar names, hence the links
( cd /tmp/lldx && /tmp/rart/rar/unrar p -inul /tmp/rv/llvm.part1.rar "clang+llvm-18.1.8-x86_64-linux-gnu-ubuntu-18.04.tar.xz" \
    | tar -xJf - --wildcards "*/bin/lld" ) || true   # tar stops reading once done; a broken pipe is fine
cp /tmp/lldx/*/bin/lld "$DST/bin/lld"; ln -sf lld "$DST/bin/ld.lld"
# lld (built for Ubuntu 18.04) wants libtinfo.so.5 only to colour its messages: a 4-function stub answers "no terminal"
gcc -shared -fPIC -O2 -Wl,--version-script="$HERE/tinfo.map" -Wl,-soname,libtinfo.so.5 -o "$DST/lib/libtinfo.so.5" "$HERE/tinfo_stub.c"
B=/home/claude/llvm18/bin
[ -f "$B/lld" ] && ! grep -q lldreal "$B/lld" && cp "$B/lld" "$B/lld.replaced-$(date +%s)"
printf '%s\n' '#!/bin/sh' \
  'LD_LIBRARY_PATH=/home/claude/lldreal/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} exec /home/claude/lldreal/bin/ld.lld "$@"' > "$B/lld"
chmod +x "$B/lld"; ln -sf lld "$B/ld.lld"
"$B/ld.lld" --version
rm -rf /tmp/lldx /tmp/rv
