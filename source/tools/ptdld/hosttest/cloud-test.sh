#!/bin/bash
# The cloud accounts on the PC: the REAL service (build.sh host) against cloudsrv.py's pretend services. Signs in to
# Real-Debrid with the device code, to TorBox with a key (a wrong one first), sends magnets through the cloud and checks
# the files arrive whole; a hoster's page unlocked by the account; search results marked ready; the torrent engine
# taking over when the cloud refuses. Needs root (/data). Ends with PASS or FAIL lines.
. "$(dirname "$0")/env.sh"
bash "$H/reset.sh" || exit 1
P=8097
(setsid python3 "$H/cloudsrv.py" $P 6 $((40 * 1024 * 1024)) >/dev/null 2>&1 &)
sleep 0.5
export PTDL_CLOUD_RD=http://127.0.0.1:$P/rd PTDL_CLOUD_AD=http://127.0.0.1:$P/ad PTDL_CLOUD_TB=http://127.0.0.1:$P/tb PTDL_CLOUD_PM=http://127.0.0.1:$P/pm
(setsid "$W/ptdld_host" >/dev/null 2>&1 &)
sleep 1.2
fail=0; ok() { echo "PASS $1"; }; no() { echo "FAIL $1"; fail=1; }
ctl ACCTS | grep -q $'^rd\tReal-Debrid\tnone' && ok "nothing connected at first" || no "accounts at start"
r=$(ctl $'ACCLOGIN\trd'); echo "$r" | grep -q $'^CODE\tK7Q4PT\thttps://real-debrid.com/device' && ok "Real-Debrid gives a code" || no "code: $r"
ctl $'ACCLSTAT\trd' | grep -q '^WAIT' && ok "waiting for the approval" || no "not waiting"
sleep 3; ctl ACCTS | grep -q $'^rd\tReal-Debrid\tnone' && ok "not connected before the approval" || no "connected too early"
curl -s --noproxy '*' http://127.0.0.1:$P/approve/rd >/dev/null; sleep 4
ctl ACCTS | grep $'^rd\t' | grep -q $'\tok\tmarco_ps5\t' && ok "Real-Debrid connected after the approval" || { no "rd not connected"; ctl ACCTS; }
r=$(ctl $'ACCLOGIN\tad'); echo "$r" | grep -q $'^CODE\tWX4K\thttps://alldebrid.com/pin/\thttps://alldebrid.com/pin/?pin=WX4K' && ok "AllDebrid gives a PIN" || no "ad pin: $r"
curl -s --noproxy '*' http://127.0.0.1:$P/approve/ad >/dev/null; sleep 7
ctl ACCTS | grep $'^ad\t' | grep -q $'\tok\tmarco\t' && ok "AllDebrid connected after the approval" || { no "ad not connected"; ctl ACCTS | grep '^ad'; }
ctl $'ACCUSE\tad\t0' >/dev/null
ctl $'ACCKEY\ttb\twrong' | grep -q '^ERR' && ok "a wrong TorBox key is refused" || no "wrong key taken"
ctl $'ACCKEY\ttb\ttbkey' | grep -q $'^OK\tmarco@example.com' && ok "TorBox key accepted" || no "tb key"
grep -q 'tbkey' /data/ptdl/ptdld/accounts.txt && [ "$(stat -c %a /data/ptdl/ptdld/accounts.txt)" = 600 ] && ok "keys kept, 0600" || no "accounts file"
# a magnet through Real-Debrid
ctl $'ADD3\t/data/torrent\tmagnet:?xt=urn:btih:1111111111111111111111111111111111111111&dn=Harbour%20Lights%20Season%201' | grep -q '^OK 20' && ok "magnet taken by the cloud" || no "magnet not to the cloud"
sleep 2; ctl CJOBS | grep -q $'\tReal-Debrid\t1\t' && ok "in the cloud (phase 1)" || { no "job phase"; ctl CJOBS; }
for i in $(seq 1 30); do ctl CJOBS | grep -q $'\tReal-Debrid\t3\t' && break; sleep 1; done
ctl CJOBS | grep $'\tReal-Debrid\t3\t' | grep -q '6 files on the way' && ok "ready: 6 files sent to the download list" || { no "not sent"; ctl CJOBS; }
for i in $(seq 1 120); do n=$(ctl LIST | awk -F'\t' '$10=="CLOUD" && $2==3' | wc -l); [ "$n" = 6 ] && break; sleep 1; done
[ "$n" = 6 ] && ok "the 6 files came down" || { no "files: $n done"; ctl LIST; }
f="/data/torrent/Harbour Lights Season 1/Harbour Lights E01.mkv"
[ -f "$f" ] && [ "$(stat -c %s "$f")" = $((387 * 1024 * 1024)) ] && ok "in its torrent's folder, whole" || { no "file on disk"; find /data/torrent | head; }
# Real-Debrid off: TorBox takes the next one
ctl $'ACCUSE\trd\t0' >/dev/null
ctl $'ADD2\tmagnet:?xt=urn:btih:2222222222222222222222222222222222222222&dn=Paper%20Sails' >/dev/null
sleep 2; ctl CJOBS | grep -q $'\tTorBox\t' && ok "with Real-Debrid off, TorBox takes it" || { no "not TorBox"; ctl CJOBS; }
for i in $(seq 1 60); do ctl CJOBS | grep -q $'\tTorBox\t3\t' && break; sleep 1; done
ctl CJOBS | grep $'\tTorBox\t3\t' | grep -q '2 files on the way' && ok "TorBox: 2 files sent" || { no "tb not sent"; ctl CJOBS; }
ctl $'ACCUSE\trd\t1' >/dev/null
# the cloud's own files
ctl $'CLOUD\trd\t' | grep -q 'Open Water (2026) 2160p' && ok "Real-Debrid's cloud listed" || no "cloud list"
# a hoster's page, unlocked by Real-Debrid
ctl "ADD2	http://127.0.0.1:$P/hoster.example/f/abc123" >/dev/null
for i in $(seq 1 40); do ctl LIST | grep -q $'Unlocked Archive.zip.*\t3\t' && break; ctl LIST | awk -F'\t' '$2==3' | grep -q 'Unlocked Archive' && break; sleep 1; done
[ -f /data/download/Unlocked\ Archive.zip ] && ok "hoster link unlocked by the account" || { no "unlock"; ctl LIST | tail -3; grep -i 'cloud\|RESOLVE' /data/ptdl/ptdld/ptdld.log | tail -5; }
# search results the cloud already has
ctl "SRCADD	Test	http://127.0.0.1:$P/search?q={q}	" >/dev/null
for k in src_tcsv src_tpb src_yts src_eztv src_nyaa; do ctl "SET	$k	0" >/dev/null; done
s=$(ctl $'SEARCH\topen water'); echo "$s" | grep -c $'\tTorBox$' | grep -q '^2$' && ok "2 results marked ready in TorBox" || { no "cached marks"; echo "$s" | head; }
# a magnet the cloud refuses: the torrent engine takes it
ctl $'ACCUSE\trd\t0' >/dev/null; ctl $'ACCOFF\ttb' >/dev/null
ctl $'ADD2\tmagnet:?xt=urn:btih:3333333333333333333333333333333333333333&dn=X' | grep -q '^OK 1000' && ok "no account on: straight to the torrent engine" || no "engine"
# a .torrent's magnet (bencode + SHA-1 checked against python)
python3 - <<'PY'
import hashlib
info = b'd6:lengthi12345e4:name8:test.bin12:piece lengthi16384e6:pieces20:' + b'x' * 20 + b'e'
open('/tmp/t.torrent', 'wb').write(b'd8:announce13:http://a/anno4:info' + info + b'e')
open('/tmp/t.hash', 'w').write(hashlib.sha1(info).hexdigest())
PY
ctl $'ACCUSE\trd\t1' >/dev/null
curl -s --noproxy '*' -X POST -H "Cookie: ptdlpin=$(cat /data/ptdl/ptdld/pin.txt)" -H "X-Filename: t.torrent" --data-binary @/tmp/t.torrent http://127.0.0.1:7777/api/torrent >/dev/null
sleep 2; grep -q "btih:$(cat /tmp/t.hash)&dn=test.bin" /data/ptdl/ptdld/cloud_jobs.txt && ok ".torrent -> its magnet (right info hash) -> the cloud" || { no ".torrent magnet"; ctl CJOBS; cat /data/ptdl/ptdld/cloud_jobs.txt; }
# the cloud refuses one: the torrent engine takes it, and says why
ctl $'ADD2\tmagnet:?xt=urn:btih:4444444444444444444444444444444444444444&dn=REFUSE' >/dev/null
sleep 7; ctl CJOBS | grep 'REFUSE' | grep -q $'\t4\t.*downloading as a torrent' && ok "refused by the cloud: moved to the torrent engine" || { no "refusal"; ctl CJOBS; }
# a job survives the service's restart and goes on
ctl $'ADD2\tmagnet:?xt=urn:btih:5555555555555555555555555555555555555555&dn=Restart%20Me' >/dev/null
sleep 2; pkill -x ptdld_host; sleep 1; (setsid "$W/ptdld_host" >/dev/null 2>&1 &); sleep 2
ctl CJOBS | grep -q 'Restart Me' && ok "the job is back after a restart" || { no "job lost"; cat /data/ptdl/ptdld/cloud_jobs.txt; }
for i in $(seq 1 30); do ctl CJOBS | grep 'Restart Me' | grep -q $'\t3\t' && break; sleep 1; done
ctl CJOBS | grep 'Restart Me' | grep -q $'\t3\t' && ok "and it finished" || { no "restart job not done"; ctl CJOBS; }
bash "$H/reset.sh" stop
pkill -f "cloudsrv.py $P"
[ $fail = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
