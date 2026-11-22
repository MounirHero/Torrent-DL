#!/bin/bash
# Stops everything the tests started and empties their data. The service writes where it does on the console - under
# /data - so this removes /data, but ONLY one these tests made themselves (it carries their mark): a /data that was
# already on the machine is never touched, and the tests refuse to run on it.
. "$(dirname "$0")/env.sh"
pkill -x ptdld_old 2>/dev/null; pkill -x ptdld_host 2>/dev/null; pkill -x ptdld_v0 2>/dev/null; pkill -x hui_snapshots 2>/dev/null
pkill -f "srv.py 8099" 2>/dev/null; pkill -f "loader.py " 2>/dev/null; pkill -f "shotsrv.py" 2>/dev/null   # however they were started
sleep 0.5
if [ -f "$W/hosts.bak" ]; then cp "$W/hosts.bak" /etc/hosts && rm -f "$W/hosts.bak"; fi   # scene.sh adds three names
if [ -e /data ] && [ ! -f /data/.ptdl-hosttest ]; then
    echo "reset.sh: /data exists and is not from these tests: not touching it (the tests need a /data of their own)" >&2
    exit 1
fi
rm -rf /data "$W"/*.log
[ "$1" = stop ] && exit 0
mkdir -p /data && touch /data/.ptdl-hosttest
