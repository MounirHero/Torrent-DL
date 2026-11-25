#!/bin/bash
# resume-test.sh: downloads go on by themselves. A link coming down and one paused by the user; the service killed as
# when the console is switched off, then started again (the app does that when it opens): the first goes on from where
# it was, the second stays paused. Then the server goes away (as when the network drops): the download waits instead
# of failing, and goes on by itself when the server is back. Last, the file is checked byte by byte.
. "$(dirname "$0")/env.sh"
URL=http://127.0.0.1:8099; SIZE=9000000; SVC=$W/ptdld_host
bash "$H/reset.sh" || exit 1
srv() { (setsid python3 "$H/srv.py" 8099 300000 >/dev/null 2>&1 &); }
list() { ctl LIST | awk -F'\t' '$1 != "." {printf "  id %s state %s  have %s of %s  err \"%s\"\n", $1, $2, $3, $4, $8}'; }
srv; (setsid "$SVC" >/dev/null 2>&1 &); sleep 1.2
ctl "ADD2\t$URL/$SIZE/film.mkv" >/dev/null; ctl "ADD2\t$URL/$SIZE/later.iso" >/dev/null
sleep 1; ctl 'PAUSE 2' >/dev/null; sleep 4
echo "1. coming down, the second paused by hand:"; list
echo "   queue on disk:"; sed 's/^/     /' /data/ptdl/ptdld/queue.db
pkill -9 -x ptdld_host; sleep 0.5
echo "2. service killed (console off). Started again:"
(setsid "$SVC" >/dev/null 2>&1 &); sleep 4; list
echo "3. the server goes away (network down):"
pkill -f "srv.py 8099"; sleep 14; list
echo "   back at $(date +%T); waiting for the download to go on by itself..."
srv
for i in $(seq 1 40); do sleep 2; ctl LIST | awk -F'\t' '$1=="1" && $2=="1"{f=1} END{exit !f}' && break; done
echo "4. at $(date +%T):"; list
for i in $(seq 1 30); do sleep 2; ctl LIST | awk -F'\t' '$1=="1" && $2=="3"{f=1} END{exit !f}' && break; done
echo "5. finished:"; list
echo "   expected sha256 $(python3 "$H/srv.py" sha $SIZE)"; sha256sum /data/download/film.mkv | sed 's/^/   got      /'
echo "--- the server saw (Range after the restart and after the outage):"; grep -E 'film' "$W/srv.log" | tail -6
echo "--- service log:"; grep -E 'WAIT|RETRY|DONE|FAIL' /data/ptdl/ptdld/*.log 2>/dev/null | tail -8
bash "$H/reset.sh" stop
