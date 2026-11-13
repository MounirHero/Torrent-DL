#!/bin/bash
# Torrent & DL (PTDL00000): packages the app from PS Play's build - the same eboot (it picks Torrent & DL by its title),
# with Torrent & DL's own sce_sys (param.json, icon0.png) and without PS Play's boot animation.
# Output: dist/PTDL00000/ (the app folder), dist/PTDL00000.zip, dist/PTDL00000.ffpkg. Run after `make app`.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); SRC=$R/dist/PSPL47000; APP=$R/dist/PTDL00000
MK=${MKFFPKG:-/tmp/ufs/mkffpkg}; VF=${UFS2_VERIFY:-/tmp/ufs/ufs2_verify}
[ -f "$SRC/eboot.bin" ] || { echo "dist/PSPL47000 is missing: run make app first" >&2; exit 1; }
rm -rf "$APP"; mkdir -p "$APP/sce_sys"
(cd "$SRC" && find . -mindepth 1 -maxdepth 1 ! -name sce_sys ! -name bootanim.pak ! -name 'wine-*.pak' -exec cp -a {} "$APP/" \;)
cp "$R"/apps/ptdl/sce_sys/* "$APP/sce_sys/"
grep -q '"PTDL00000"' "$APP/sce_sys/param.json" || { echo "param.json is not PTDL00000" >&2; exit 1; }
cd "$R/dist"; rm -f PTDL00000.zip PTDL00000.ffpkg
zip -qr PTDL00000.zip PTDL00000
"$MK" PTDL00000 PTDL00000.ffpkg --title-id PTDL00000
"$VF" PTDL00000.ffpkg PTDL00000 | tail -2
ls -la PTDL00000.zip PTDL00000.ffpkg | awk '{print $5, $9}'
sha256sum PTDL00000.zip PTDL00000.ffpkg
