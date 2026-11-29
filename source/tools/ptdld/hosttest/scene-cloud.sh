#!/bin/bash
# The pictures of the cloud accounts and the choice of files: the REAL service (host build) with cloudsrv.py's pretend
# services (Real-Debrid and TorBox connected, a season 46% done in Real-Debrid's cloud), the file server of scene.sh for
# the links, one torrent played by stubs.c, and the app's PC preview (HUI_PTDL=cloud: its own path through the pages).
#   scene-cloud.sh <output folder>
. "$(dirname "$0")/env.sh"
OUT=${1:-$W/shots-cloud}; P=8097
bash "$H/reset.sh" || exit 1
cp /etc/hosts "$W/hosts.bak"
echo "127.0.0.1 files.example.org cdn.example.net mirror.example.com" >> /etc/hosts
(setsid python3 "$H/shotsrv.py" 80 >/dev/null 2>&1 &)
(setsid python3 "$H/cloudsrv.py" $P 600 $((3 * 1024 * 1024)) >/dev/null 2>&1 &)
export PTDL_CLOUD_RD=http://127.0.0.1:$P/rd PTDL_CLOUD_AD=http://127.0.0.1:$P/ad PTDL_CLOUD_TB=http://127.0.0.1:$P/tb PTDL_CLOUD_PM=http://127.0.0.1:$P/pm
(setsid "$W/ptdld_host" >/dev/null 2>&1 &)
sleep 1.2
PIN=$(cat /data/ptdl/ptdld/pin.txt)
ctl $'ACCLOGIN\trd' >/dev/null; curl -s --noproxy '*' http://127.0.0.1:$P/approve/rd >/dev/null
ctl $'ACCKEY\ttb\ttbkey' >/dev/null
for k in src_tcsv src_tpb src_yts src_eztv src_nyaa; do ctl "SET	$k	0" >/dev/null; done
ctl "SRCADD	Home Indexer	http://127.0.0.1:$P/search?q={q}	" >/dev/null
sleep 4
ctl ACCTS
ctl 'ADD2\thttp://files.example.org/get/quest-ost' >/dev/null
ctl 'ADD2\thttp://files.example.org/get/orbit-os-12' >/dev/null
ctl 'ADD2\thttp://cdn.example.net/dl/photo-studio' >/dev/null
ctl $'ADD3\t/data/torrent\tmagnet:?xt=urn:btih:9999999999999999999999999999999999999999&dn=Harbour%20Lights%20Season%201' >/dev/null
printf '1 57 0 host\nPaper Boats (2026) 1080p WEB\n' > /data/ptdl/test_bt
sleep 7
ctl CJOBS
HUI_PTDL_SCENE=cloud bash "$H/app.sh" 40 "$OUT"
node "$H/panel-cloud.js" "$PIN" "$OUT"
bash "$H/reset.sh" stop
pkill -f "cloudsrv.py $P"
ls "$OUT"
