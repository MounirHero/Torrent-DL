#!/bin/sh
# PS Play: bump PSPLAY_BUILD by 1 in version.hpp, then regenerate pp_version.h for the C web panel.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
V="$ROOT/src/psplay/version.hpp"
cur=$(grep -oE '#define PSPLAY_BUILD [0-9]+' "$V" | grep -oE '[0-9]+')
next=$((cur + 1))
sed -i "s/#define PSPLAY_BUILD $cur/#define PSPLAY_BUILD $next/" "$V"
echo "PSPLAY_BUILD: $cur -> $next"
# b104: contentVersion follows the build (01.<build>.000): stores such as ProsperoStore need it higher at every release
P="$(dirname "$0")/../sce_sys/param.json"
if [ -f "$P" ]; then
  cv=$(printf '01.%03d.000' "$next")
  sed -i -E "s/\"contentVersion\": \"[0-9]{2}\.[0-9]{3}\.[0-9]{3}\"/\"contentVersion\": \"$cv\"/" "$P"
  echo "contentVersion: $(grep -oE '"contentVersion": "[0-9.]+"' "$P")"
fi
VER=$(grep '#define PSPLAY_VERSION "' "$V" | cut -d'"' -f2)
cat > "$ROOT/src/ppcore/pp_version.h" <<VEOF
/* AUTO-GENERATED from version.hpp - do not edit. */
#ifndef PP_VERSION_H
#define PP_VERSION_H
#define PP_WEBUI_VERSION "$VER build $next"
#endif
VEOF
echo "pp_version.h: $VER build $next"
