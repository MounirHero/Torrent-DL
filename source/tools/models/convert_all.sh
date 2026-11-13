#!/bin/sh
# v8.74: rebuild assets/models from the user's GLB files (not kept in the source: 166 MB). Usage: convert_all.sh <dir with the .glb>
# Turns found with textured previews: the front of every console faces the viewer (+z).
set -e
S="$1"; O="$(dirname "$0")/../../assets/models"; rm -rf "$O"; mkdir -p "$O"
C="$(dirname "$0")/glb2p3m.py"
python3 "$C" "$S/sony_playstation_one_1.glb" "$O" psx --size 2.6 --yaw 270
python3 "$C" "$S/classic_ps2_1.glb"          "$O" ps2 --size 2.6
python3 "$C" "$S/nintendo_nes_original.glb"  "$O" nes --size 2.6 --yaw 180
python3 "$C" "$S/sega_mega_drive.glb"        "$O" md  --size 2.6
python3 "$C" "$S/sega_master_system.glb"     "$O" sms --size 2.6
python3 "$C" "$S/gameboy_classic_1.glb"      "$O" gb  --height 1.9 --pca 1 --roll 8
