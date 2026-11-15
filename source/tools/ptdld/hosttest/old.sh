#!/bin/bash
# Builds, for the PC, the service of an EARLIER commit - the one a console may still be running: old.sh <git revision>
# Result: build/hosttest/ptdld_old. (The repository keeps the source tree in source/.)
set -e
. "$(dirname "$0")/env.sh"
REV=${1:?git revision, e.g. origin/main}; T=$W/old-tree
rm -rf "$T"; mkdir -p "$T/tools/ptdld" "$T/src/ppcore"
cd "$R"
P=$(git rev-parse --show-prefix)   # source/ in the repository, empty in a bare copy of the tree
for f in ptdld_main.c ptdld_web.c ptdld_sources.c ptdld_sources.h ptdld_html.c; do git show "$REV:${P}tools/ptdld/$f" > "$T/tools/ptdld/$f"; done
for f in pp_dl_engine.c pp_dl_engine.h; do git show "$REV:${P}src/ppcore/$f" > "$T/src/ppcore/$f"; done
bash "$H/build.sh" old "$T"
