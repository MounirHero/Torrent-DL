#!/bin/bash
# The app's real code (the PC preview, build it once with tools/host-ptdl.sh) against whatever is on the control port
# (7778) and the loader's port (9021): app.sh <steps of 80 ms before the first picture> <output folder>
# It runs for that long plus a few seconds, takes the seven pictures and ends. Its service stamp is "host".
. "$(dirname "$0")/env.sh"
mkdir -p "$2"
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe HUI_PTDL=1 HUI_PTDL_WAIT=$1 \
    "$R/build/host-ptdl/hui_snapshots" "$R/assets" "$2" torrentdl 1920 1080 > "$2/app.log" 2>&1
