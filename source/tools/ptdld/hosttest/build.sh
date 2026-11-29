#!/bin/bash
# Builds ptdld for the PC, to test the service's own code without a console: build.sh <build name> [tree]
#   <build name>  what the service answers to PING (the app's PC preview carries "host": build that one as the new
#                 service; any other name plays an older build)
#   [tree]        where tools/ptdld and src/ppcore/pp_dl_engine.c come from (default: this source tree; old.sh passes
#                 the files of an earlier commit)
# Result: build/hosttest/ptdld_<build name>. Headers that did not change come from this tree; what the PS5 build takes
# from the SDK, mbedTLS, libtransmission and PS Play's glue is in stubs.c (plain http only, a torrent played by a file).
# Needs clang, libcurl's headers and pthreads. The service uses the console's own paths: it writes under /data.
set -e
. "$(dirname "$0")/env.sh"
NAME=${1:?build name}; T=${2:-$R}; O=$W/o-$NAME; CC=${CC:-clang-18}
rm -rf "$O"; mkdir -p "$O"
DEF="-D_GNU_SOURCE -DPTDLD_BUILD=\"$NAME\" -DPPDL_PORT=7778 -DPPDL_DIR=\"/data/ptdl/ptdld\" -DPPDL_LOG=\"/data/ptdl/ptdld/ptdld.log\""
INC="-I$H/inc -I$T/tools/ptdld -I$T/src/ppcore -I$R/src/ppcore -I$R/src -I$R/src/psplay -I$R/src/vendor/ppbt -I$R/src/psplay/mbedtls"
for f in "$T/tools/ptdld/ptdld_main.c" "$T/tools/ptdld/ptdld_web.c" "$T/tools/ptdld/ptdld_sources.c" "$T/tools/ptdld/ptdld_html.c" \
         "$T/src/ppcore/pp_dl_engine.c" "$R/src/ppcore/cJSON.c" "$H/stubs.c" \
         $(ls "$T/tools/ptdld/ptdld_portmap.c" "$T/tools/ptdld/ptdld_dns.c" "$T/tools/ptdld/ptdld_cloud.c" 2>/dev/null); do
    $CC -std=gnu11 -O1 -g -w $DEF $INC -c "$f" -o "$O/$(basename "$f").o"
done
WRAP=""; [ -f "$T/tools/ptdld/ptdld_dns.c" ] && WRAP="-Wl,--wrap=getaddrinfo"   # the DNS choice (see ptdld_dns.c)
$CC "$O"/*.o $WRAP -lcurl -lpthread -o "$W/ptdld_$NAME"
echo "built $W/ptdld_$NAME"
