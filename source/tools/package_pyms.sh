#!/bin/bash
# PYMS (PYMS00000): packages the app from PS Play's build - the same eboot (it picks PYMS by its title),
# with PYMS's own sce_sys (param.json, icon0.png) and without PS Play's boot animation.
# Output: dist/PYMS00000/ (the app folder), dist/PYMS00000.zip, dist/PYMS00000.ffpkg. Run after `make app`.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); SRC=$R/dist/PSPL47000; APP=$R/dist/PYMS00000
MK=${MKFFPKG:-/tmp/ufs/mkffpkg}; VF=${UFS2_VERIFY:-/tmp/ufs/ufs2_verify}
[ -f "$SRC/eboot.bin" ] || { echo "dist/PSPL47000 is missing: run make app first" >&2; exit 1; }
rm -rf "$APP"; mkdir -p "$APP/sce_sys"
(cd "$SRC" && find . -mindepth 1 -maxdepth 1 ! -name sce_sys ! -name bootanim.pak ! -name 'wine-*.pak' -exec cp -a {} "$APP/" \;)
cp "$R"/apps/pyms/sce_sys/* "$APP/sce_sys/"
grep -q '"PYMS00000"' "$APP/sce_sys/param.json" || { echo "param.json is not PYMS00000" >&2; exit 1; }
cd "$R/dist"; rm -f PYMS00000.zip PYMS00000.ffpkg
zip -qr PYMS00000.zip PYMS00000
"$MK" PYMS00000 PYMS00000.ffpkg --title-id PYMS00000
"$VF" PYMS00000.ffpkg PYMS00000 | tail -2
ls -la PYMS00000.zip PYMS00000.ffpkg | awk '{print $5, $9}'
sha256sum PYMS00000.zip PYMS00000.ffpkg
