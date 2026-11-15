#!/bin/bash
# What happens when an app of a new build finds a service of another build running - with the REAL code on both sides:
# the old service (old.sh), the new one (build.sh host), the app (PC preview). Only the ELF loader is played
# (loader.py starts the new service when it receives a payload). The downloads are real, from a slow local server.
#   update-test.sh update     two downloads running and one paused by the user: the service is replaced, the two go on
#                             from where they were (Range), the third stays paused, the files end with the right hash
#   update-test.sh torrent    an unfinished torrent: the old service stays (the header says why); the torrent is
#                             removed five seconds in, and only then the service is replaced
#   update-test.sh noloader   no ELF loader: the old service stays and its downloads go on (the header says why)
#   update-test.sh same       the running service is the app's own build: nothing is touched
#   update-test.sh start      no service at all: the app starts it; an unfinished upload left behind is swept away
# Before: tools/host-ptdl.sh (the app), hosttest/old.sh <revision>, hosttest/build.sh host. Needs a /data of its own
# (reset.sh) and ports 7777, 7778, 8099, 9021 free. Read the output: it is the evidence, nothing is asserted for you.
. "$(dirname "$0")/env.sh"
CASE=${1:-update}; OLD=$W/ptdld_old; NEW=$W/ptdld_host; URL=http://127.0.0.1:8099; SIZE=6000000
bash "$H/reset.sh" || exit 1
(setsid python3 "$H/srv.py" 8099 300000 >/dev/null 2>&1 &)
[ "$CASE" != noloader ] && (setsid python3 "$H/loader.py" "$NEW" >/dev/null 2>&1 &)
case $CASE in same) (setsid "$NEW" >/dev/null 2>&1 &) ;; start) ;; *) (setsid "$OLD" >/dev/null 2>&1 &) ;; esac
sleep 1.2
if [ "$CASE" = start ]; then
    mkdir -p /data/download; head -c 5000 /dev/zero > /data/download/.ptdl-upload-3.part; echo keep > /data/download/film.part
else
    echo "before: $(ctl PING)"
    for f in a.iso b.zip c.iso; do ctl "ADD2\t$URL/$SIZE/$f" >/dev/null; done
    sleep 3; ctl 'PAUSE 3' >/dev/null; sleep 1
    [ "$CASE" = torrent ] && { mkdir -p /data/ptdl; printf '2 40 1 old\nA torrent at 40 percent, paused\n' > /data/ptdl/test_bt; (sleep 5; echo "torrent removed at $(date +%T)"; ctl 'TSTOP 0' >/dev/null) & }
    ctl LIST
fi
echo "app started at $(date +%T)"
bash "$H/app.sh" 110 "$W/shots-$CASE"; wait
echo "after: $(ctl PING)"
echo "--- loader";  cat "$W/loader.log" 2>/dev/null
echo "--- requests the server saw"; cat "$W/srv.log"
echo "--- the service's log"; cat /data/ptdl/ptdld/ptdld.log
echo "--- running now"; pgrep -a ptdld_
if [ "$CASE" = start ]; then ls -la /data/download; else
    for i in $(seq 1 20); do sleep 2; ctl LIST | awk -F'\t' '$2=="0"||$2=="1"{f=1} END{exit !f}' || break; done
    ctl LIST
    echo "a complete file has sha256 $(python3 "$H/srv.py" sha $SIZE)"; sha256sum /data/download/a.iso /data/download/b.zip
fi
echo "pictures: $W/shots-$CASE (01-downloads.png shows the header)"
