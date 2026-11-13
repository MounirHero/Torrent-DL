#!/bin/bash
# The Miracast receiver on this host against a fake source and a fake PS Play (fake_source.py checks every step).
set -e
here=$(cd "$(dirname "$0")" && pwd); src="$here/../../src"
work=${WORK:-/tmp/mc_test}; mkdir -p "$work"
gcc -O1 -Wall -Wextra -o "$work/mc_rx" "$here/host_main.c" "$src/miracast.c" -lpthread
[ -s "$work/mc_test.h264" ] || ffmpeg -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30 -t 4 -c:v libx264 -profile:v baseline -g 30 -bsf:v h264_mp4toannexb -f h264 "$work/mc_test.h264"
"$work/mc_rx" 2> "$work/mc_rx.log" &
rx=$!
sleep 1
python3 "$here/fake_source.py" "$work/mc_test.h264"; rc=$?
kill $rx 2>/dev/null; wait $rx 2>/dev/null || true
echo "--- receiver log (tail)"; tail -12 "$work/mc_rx.log"
exit $rc
