#!/usr/bin/env bash
# Build liblitehtml + the ppweb container into one static archive for the PS Play app link.
# litehtml (MIT) must be vendored first: git clone --depth 1 https://github.com/litehtml/litehtml tools/ppweb/litehtml
# Output: tools/ppweb/libppweb.a  (add it to the Makefile APP_STATIC_ARCHIVES; freetype is already linked by the app).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../.."
SDK="${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK}"
LH="$HERE/litehtml"
FF="$ROOT/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include"
CC="$ROOT/tooling/prospero-clang18"
OUT="${1:-/tmp/ppweb_build}"
mkdir -p "$OUT"
[ -d "$LH/src" ] || { echo "ppweb: vendor litehtml first: git clone --depth 1 https://github.com/litehtml/litehtml $LH"; exit 2; }

INC="-I$LH/include -I$LH/include/litehtml -I$LH/src/gumbo/src -I$FF/freetype2 -I$FF/harfbuzz -I$FF/cairo -I$FF -I$ROOT/src -I$HERE/woff2/include -I$HERE/brotli/include -I$HERE/wasm3/source -I$HERE/src -I$ROOT/.deps/ps5-opengl/current/include"
OBJ=""
# litehtml C++ (no exceptions/rtti, to match the app)
for f in "$LH"/src/*.cpp; do o="$OUT/$(basename "$f").o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=c++17 -O2 -fno-exceptions -fno-rtti $INC -c "$f" -o "$o"; OBJ="$OBJ $o"; done
# gumbo (C)
for f in "$LH"/src/gumbo/src/*.c; do o="$OUT/$(basename "$f").o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=gnu11 -O2 -I$LH/src/gumbo/src -c "$f" -o "$o"; OBJ="$OBJ $o"; done
# the container
# b52: PPWEB_RENDERER=ppengine builds the page renderer on ppengine (engine/src) instead of litehtml
if [ "${PPWEB_RENDERER:-litehtml}" = "ppengine" ]; then
  RENDER_SRC="ppweb_container_ppengine"; INC="$INC -DPPWEB_RENDERER_PPENGINE"
  for e in paint svg_paint resources layout font css_cascade html_hints css_props css_values css_color css_selectors css_anb css_syntax html_parser html_tokenizer dom; do
    o="$OUT/ppe_$e.o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=c++17 -O2 -fno-rtti $INC -c "$HERE/engine/src/$e.cpp" -o "$o"; OBJ="$OBJ $o"; done
else RENDER_SRC="ppweb_container ppweb_dom"; fi
for cpp in $RENDER_SRC ppweb_js ppweb_canvas ppweb_pk ppweb_wasm ppweb_webgl ppweb_media ppweb_webaudio; do o="$OUT/$cpp.o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=c++17 -O2 -fno-exceptions -fno-rtti $INC -c "$HERE/src/$cpp.cpp" -o "$o"; OBJ="$OBJ $o"; done
# b51: WOFF2 fonts - google/woff2 (decoder part) + the brotli decoder (both MIT)
for f in "$HERE"/woff2/src/woff2_dec.cc "$HERE"/woff2/src/woff2_out.cc "$HERE"/woff2/src/woff2_common.cc "$HERE"/woff2/src/table_tags.cc "$HERE"/woff2/src/variable_length.cc "$HERE"/src/ppweb_woff2.cpp; do
  o="$OUT/w_$(basename "$f").o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=c++17 -O2 -fno-exceptions -fno-rtti $INC -c "$f" -o "$o"; OBJ="$OBJ $o"; done
for f in "$HERE"/wasm3/source/m3_bind.c "$HERE"/wasm3/source/m3_code.c "$HERE"/wasm3/source/m3_compile.c "$HERE"/wasm3/source/m3_core.c "$HERE"/wasm3/source/m3_deterministic.c "$HERE"/wasm3/source/m3_env.c "$HERE"/wasm3/source/m3_exec.c "$HERE"/wasm3/source/m3_function.c "$HERE"/wasm3/source/m3_info.c "$HERE"/wasm3/source/m3_module.c "$HERE"/wasm3/source/m3_parse.c "$HERE"/wasm3/source/m3_snapshot.c "$HERE"/wasm3/source/m3_validate.c "$HERE"/wasm3/source/m3_xxh64.c; do
  o="$OUT/w3_$(basename "$f").o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=gnu11 -O2 -DMAP_NORESERVE=0 -Dd_m3HasWASI=0 -I"$HERE"/wasm3/source -c "$f" -o "$o"; OBJ="$OBJ $o"; done   # b51: WebAssembly (wasm3, MIT)
for f in "$HERE"/brotli/common/*.c "$HERE"/brotli/dec/*.c; do
  o="$OUT/b_$(basename "$f").o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=gnu11 -O2 -I"$HERE"/brotli/include -c "$f" -o "$o"; OBJ="$OBJ $o"; done
o="$OUT/ppweb_image.o"; env PS5_CLANG="${PS5_CLANG:-clang-18}" sh "$CC" -std=gnu11 -O2 -I$FF -c "$HERE/src/ppweb_image.c" -o "$o"; OBJ="$OBJ $o"
"$SDK/bin/prospero-ar" rcs "$HERE/libppweb.a" $OBJ 2>/dev/null || ar rcs "$HERE/libppweb.a" $OBJ
echo "ppweb: libppweb.a built ($(stat -c%s "$HERE/libppweb.a" 2>/dev/null || echo ?) bytes)"
echo "Add to Makefile: tools/ppweb/libppweb.a  (link after quickjs, before the pacbrew libs)"
