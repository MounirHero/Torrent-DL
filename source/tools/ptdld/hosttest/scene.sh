#!/bin/bash
# The scene for the screenshots: the REAL service (build.sh host) with invented downloads from shotsrv.py, a file sent
# through the web panel's own upload, real settings and sources, one torrent played by stubs.c. Then the pictures:
#   scene.sh <output folder>      01..12 = the app (PC preview: pages, folder picker, restart), 13 = the web panel on a
#                                 phone-sized screen (panel.js), a1..a3 = asked where each download goes (panel-ask.js),
#                                 p1..p5 = the panel's folder chooser (panel-folders.js)
# Needs root: three example host names go into /etc/hosts for the run (reset.sh puts the file back) and the file
# server listens on port 80. Needs the app's PC preview (tools/host-ptdl.sh) and, for 08, Playwright and Chrome.
. "$(dirname "$0")/env.sh"
OUT=${1:-$W/shots}
bash "$H/reset.sh" || exit 1
cp /etc/hosts "$W/hosts.bak"
echo "127.0.0.1 files.example.org cdn.example.net mirror.example.com" >> /etc/hosts
(setsid python3 "$H/shotsrv.py" 80 >/dev/null 2>&1 &)
(setsid "$W/ptdld_host" >/dev/null 2>&1 &)
sleep 1.2
PIN=$(cat /data/ptdl/ptdld/pin.txt); echo "PIN $PIN  $(ctl PING)"
mkdir -p /data/download/Games /data/download/Movies "/data/download/Music 2026" /data/Backups   # folders for the picker
ctl 'SET\tsrc_eztv\t0' >/dev/null
ctl 'SET\tjackett\thttp://192.168.1.20:9117' >/dev/null
ctl 'SET\tjackett_key\tdemo' >/dev/null
ctl 'SRCADD\tMy Tracker\thttp://192.168.1.30:9696/1/api?apikey={key}&t=search&q={q}\tdemo' >/dev/null
# finished: a link that completes at once, and a file sent from the panel
ctl 'ADD2\thttp://files.example.org/get/quest-ost' >/dev/null
head -c $((214 * 1048576)) /dev/zero > "$W/up.bin"
curl -s --noproxy '*' -X POST -H "Cookie: ptdlpin=$PIN" -H "X-Filename: Holiday%20Photos%202026.zip" --data-binary @"$W/up.bin" http://127.0.0.1:7777/api/upload; echo
rm -f "$W/up.bin"
# on their way
ctl 'ADD2\thttp://files.example.org/get/orbit-os-12' >/dev/null
ctl 'ADD2\thttp://cdn.example.net/dl/photo-studio' >/dev/null
ctl 'ADD2\thttp://mirror.example.com/pub/trail-4k' >/dev/null
sleep 5
ctl "PAUSE $(ctl LIST | awk -F'\t' '/trail/{print $1}')" >/dev/null
printf '1 57 0 host\nPaper Boats (2026) 1080p WEB\n' > /data/ptdl/test_bt
sleep 7
ctl LIST
bash "$H/app.sh" 40 "$OUT"
if command -v node >/dev/null; then
    head -c $((29 * 1048576)) /dev/urandom > "$W/My Game.ffpkg"
    node "$H/panel.js" "$PIN" "$OUT/13-web-panel.png" "$W/My Game.ffpkg" 1010
    rm -f "$W/My Game.ffpkg"
    (setsid python3 "$H/srv.py" 8099 2000000 >/dev/null 2>&1 &); sleep 0.5
    node "$H/panel-ask.js" "$PIN" "$OUT"
    node "$H/panel-folders.js" "$PIN" "$OUT"
fi
bash "$H/reset.sh" stop
ls "$OUT"
