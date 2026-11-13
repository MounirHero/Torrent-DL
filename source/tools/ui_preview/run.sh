#!/bin/bash
# PS Play UI preview on the PC (no console needed): compiles the REAL drawing code of Social C (psplay_social_c.inc) and
# Android Link B (psplay_alink_b.inc) against a recording draw list, then draws the primitives with the console's own font
# metrics and glyph sets (a character the console's font lacks is marked with a red box). Output: $WORK/png/*.png
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
work=${WORK:-/tmp/ui_preview}
rm -rf "$work"; mkdir -p "$work/stub/mbedtls"
cp "$here"/stub/*.hpp "$work/stub/"; cp "$here/stub/mbedtls/sha256.h" "$work/stub/mbedtls/"
cp "$root/src/psplay/social.hpp" "$work/stub/social.hpp"          # the real API, with the network stubbed out
cp "$here/preview.cpp" "$here/render.py" "$here/game_bg.png" "$work/"
cd "$root/src/concepts"                                            # the app's own helpers, as they are today
s=$(grep -n "    static std::string bp_initials" psplay.cpp | cut -d: -f1)
awk -v s="$s" 'NR>=s{print} NR>s && /std::string bp_fit\(const ui::FontRef/{f=1} f && /^    }$/{exit}' psplay.cpp > "$work/bp_funcs.inc"
s2=$(grep -n "    std::string sb_notif_text(const psplay::social::Notif" psplay.cpp | cut -d: -f1)
awk -v s="$s2" 'NR>=s{print} NR>s && /^    }$/{exit}' psplay.cpp > "$work/notif.inc"
python3 "$here/metrics.py" "$root/assets/fonts" "$work/metrics_hui.txt"
cd "$work"
clang -c -O1 -I"$root/src" "$root/src/ppcore/cJSON.c" -o cjson.o
clang++ -std=c++20 -O1 -I. -I"$root/src" -I"$root/src/concepts" preview.cpp cjson.o -lz -lpthread -o preview
./preview && python3 render.py
echo "PNG in $work/png"
