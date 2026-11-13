#!/usr/bin/env bash
# b47: the three static libraries the app links that pacbrew v0.40.2 does not ship (pixman, cairo with freetype +
# fontconfig + png, opusfile), cross-built with the payload SDK into the pacbrew sysroot. Sources from the Ubuntu archive
# (pixman 0.44.0, cairo 1.18.4) and GitHub (opusfile 0.12). Needs: meson, ninja, pkg-config, the SDK and pacbrew in .deps.
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); SDK=$R/.deps/native/ps5-payload-sdk; SR=$R/.deps/pacbrew/v0.40.2/sysroot
HB=$SR/user/homebrew; W=${1:-/tmp/extra-libs}; mkdir -p "$W"; cd "$W"
[ -f pixman_0.44.0.orig.tar.gz ] || curl -fsSLO http://archive.ubuntu.com/ubuntu/pool/main/p/pixman/pixman_0.44.0.orig.tar.gz
[ -f cairo_1.18.4.orig.tar.xz ] || curl -fsSLO http://archive.ubuntu.com/ubuntu/pool/main/c/cairo/cairo_1.18.4.orig.tar.xz
[ -f opusfile.tgz ] || curl -fsSL -o opusfile.tgz https://codeload.github.com/xiph/opusfile/tar.gz/refs/tags/v0.12
tar xzf pixman_0.44.0.orig.tar.gz; tar xJf cairo_1.18.4.orig.tar.xz; tar xzf opusfile.tgz
printf '#!/bin/sh\nPKG_CONFIG_SYSROOT_DIR=%s PKG_CONFIG_LIBDIR=%s/lib/pkgconfig:%s/share/pkgconfig exec pkg-config --static "$@"\n' "$SR" "$HB" "$HB" > pkgcfg.sh; chmod +x pkgcfg.sh
cat > ps5.ini <<INI
[binaries]
c = '$SDK/bin/prospero-clang'
cpp = '$SDK/bin/prospero-clang++'
ar = '$SDK/bin/prospero-ar'
strip = '$SDK/bin/prospero-strip'
pkg-config = '$W/pkgcfg.sh'
[host_machine]
system = 'freebsd'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
[built-in options]
c_args = ['-I$HB/include', '-fPIC', '-O2']
default_library = 'static'
[properties]
needs_exe_wrapper = true
INI
( cd pixman-0.44.0 && rm -rf build && meson setup build --cross-file ../ps5.ini --prefix="$W/stage" -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled \
    -Dopenmp=disabled -Dmmx=disabled -Dsse2=enabled -Dssse3=enabled -Da64-neon=disabled -Dneon=disabled -Darm-simd=disabled -Dloongson-mmi=disabled -Dvmx=disabled -Dmips-dspr2=disabled \
  && ninja -C build && ninja -C build install )
cp "$W/stage/lib/libpixman-1.a" "$HB/lib/"; mkdir -p "$HB/include/pixman-1"; cp "$W"/stage/include/pixman-1/* "$HB/include/pixman-1/"
sed 's|^prefix=.*|prefix=/user/homebrew|' "$W/stage/lib/pkgconfig/pixman-1.pc" > "$HB/lib/pkgconfig/pixman-1.pc"
( cd cairo-1.18.4 && rm -rf build && meson setup build --cross-file ../ps5.ini --prefix="$W/stage" -Dtests=disabled -Dfreetype=enabled -Dfontconfig=enabled -Dpng=enabled -Dzlib=enabled \
    -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled -Ddwrite=disabled -Dglib=disabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dlzo=disabled -Dgtk2-utils=disabled -Dgtk_doc=false \
  && ninja -C build src/libcairo.a )
C=$W/cairo-1.18.4; cp "$C/build/src/libcairo.a" "$HB/lib/"; mkdir -p "$HB/include/cairo"
cp "$C"/src/cairo.h "$C"/src/cairo-deprecated.h "$C"/src/cairo-ft.h "$C"/src/cairo-pdf.h "$C"/src/cairo-ps.h "$C"/src/cairo-svg.h "$C"/src/cairo-script.h "$C"/src/cairo-tee.h "$C"/src/cairo-version.h "$C/build/src/cairo-features.h" "$HB/include/cairo/"
( cd opusfile-0.12 && mkdir -p obj && for f in info internal opusfile stream; do "$SDK/bin/prospero-clang" -c -O2 -fPIC -Iinclude -I"$HB/include" -I"$HB/include/opus" -DOP_DISABLE_HTTP src/$f.c -o obj/$f.o; done \
  && "$SDK/bin/llvm-ar" rcs "$HB/lib/libopusfile.a" obj/*.o && mkdir -p "$HB/include/opus" && cp include/opusfile.h "$HB/include/opus/" )
echo "extra libs: libpixman-1.a libcairo.a libopusfile.a -> $HB/lib"
