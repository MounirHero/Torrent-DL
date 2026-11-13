#!/bin/bash
# PS Play WebKit port - host tools + PS5 static libraries (ICU, SQLite, pixman, cairo, libwpe)
set -x
. /home/claude/toolchain/env.sh
export PS5_PAYLOAD_SDK=/home/claude/ps5-homebrew-ui/.deps/native/ps5-payload-sdk
SDK=$PS5_PAYLOAD_SDK; U=/mnt/user-data/uploads; P=/home/claude/wkdeps; PREFIX=$P/prefix; PBROOT=/home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot; PB=$PBROOT/user/homebrew; PREFIX=$PB # installs go into the pacbrew sysroot (DESTDIR), prefix /user/homebrew
mkdir -p $P/src $P/bin; cd $P/src
printf '#!/bin/sh\nexport PKG_CONFIG_SYSROOT_DIR=%s PKG_CONFIG_LIBDIR=%s/lib/pkgconfig PKG_CONFIG_PATH=\nexec pkg-config --static "$@"\n' $PBROOT $PB > $P/bin/ps5-pkg-config; chmod +x $P/bin/ps5-pkg-config
step() { echo "=== $1 $(date +%T)"; }
# --- host tools
step tools
[ -x $P/cmake/bin/cmake ] || { tar xzf $U/cmake-3_30_5-linux-x86_64_tar.gz -C $P && mv $P/cmake-3.30.5-linux-x86_64 $P/cmake; }
[ -x $P/bin/ninja ] || unzip -o -q $U/ninja-linux.zip -d $P/bin
[ -d meson-1.5.2 ] || tar xzf $U/meson-1_5_2_tar.gz
printf '#!/bin/sh\nexec python3 %s/src/meson-1.5.2/meson.py "$@"\n' $P > $P/bin/meson; chmod +x $P/bin/meson
export PATH=$P/bin:$P/cmake/bin:/home/claude/gnutools/bin:$P/ruby/bin:$PATH
if [ ! -x $P/ruby/bin/ruby ]; then
  step ruby; tar xzf $U/ruby-3_3_5_tar_gz.tar && cd ruby-3.3.5 && ./configure --prefix=$P/ruby --disable-install-doc --disable-install-rdoc \
    --without-gmp --with-out-ext=openssl,psych,readline,fiddle,gdbm,dbm,win32,win32ole,nkf,pty,syslog > ../ruby.cfg.log 2>&1 && make -j1 > ../ruby.make.log 2>&1 && make install > ../ruby.inst.log 2>&1; cd $P/src
fi
ruby -v || echo RUBY_FAIL
# --- ICU (host build for the data tools, then PS5)
if [ ! -f $PREFIX/lib/libicuuc.a ]; then
  step icu-host; tar xzf $U/icu4c-74_2-src.tgz; mkdir -p icu-host icu-ps5
  (cd icu-host && ../icu/source/runConfigureICU Linux --disable-tests --disable-samples > ../icuh.log 2>&1 && make -j1 >> ../icuh.log 2>&1)
  step icu-ps5
  (cd icu-ps5 && CC=$SDK/bin/prospero-clang CXX=$SDK/bin/prospero-clang++ AR=$SDK/bin/prospero-ar RANLIB=$SDK/bin/prospero-ranlib \
    CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC" ../icu/source/configure --host=x86_64-unknown-freebsd --with-cross-build=$P/src/icu-host \
    --enable-static --disable-shared --disable-tests --disable-samples --disable-tools --disable-extras --disable-layoutex \
    --with-data-packaging=static --prefix=/user/homebrew > ../icup.log 2>&1 && make -j1 >> ../icup.log 2>&1 && make install DESTDIR=$PBROOT >> ../icup.log 2>&1)
fi
ls $PREFIX/lib/libicu*.a || echo ICU_FAIL
# --- SQLite
if [ ! -f $PREFIX/lib/libsqlite3.a ]; then
  step sqlite; unzip -o -q $U/sqlite-amalgamation-3460100.zip; cd sqlite-amalgamation-3460100
  $SDK/bin/prospero-clang -O2 -fPIC -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -c sqlite3.c -o sqlite3.o && $SDK/bin/prospero-ar rcs $PREFIX/lib/libsqlite3.a sqlite3.o
  cp sqlite3.h sqlite3ext.h $PREFIX/include/; cd $P/src
fi
# --- meson cross file: SDK's + our pkg-config path
sed "s#@DIRNAME@#$SDK/toolchain#g; s#^pkg-config = .*#pkg-config = '$P/bin/ps5-pkg-config'#; s#^prefix = .*#prefix = '/user/homebrew'#" $SDK/toolchain/prospero.ini > $P/cross.ini
mbuild() { # name dir options...
  local n=$1 d=$2; shift 2
  step $n; rm -rf b-$n; meson setup b-$n $d --cross-file=$P/cross.ini --prefix=/user/homebrew --libdir=lib --buildtype=release \
    --default-library=static "$@" > $n.log 2>&1 && ninja -C b-$n -j1 >> $n.log 2>&1 && DESTDIR=$PBROOT ninja -C b-$n install >> $n.log 2>&1 || echo "${n}_FAIL"
}
[ -f $PREFIX/lib/libpixman-1.a ] || { tar xzf $U/pixman-0_43_4_tar.gz; mbuild pixman pixman-0.43.4 -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled -Dopenmp=disabled; }
[ -f $PREFIX/lib/libcairo.a ] || { tar xJf $U/cairo-1_18_2_tar.xz; mbuild cairo cairo-1.18.2 -Dtests=disabled -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled -Dglib=disabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dgtk_doc=false -Dzlib=enabled -Dpng=enabled -Dfreetype=enabled -Dfontconfig=enabled -Dgtk2-utils=disabled; }
[ -f $PREFIX/lib/libwpe-1.0.a ] || { tar xJf $U/libwpe-1_16_0_tar.xz; mbuild libwpe libwpe-1.16.0 -Dbuild-docs=false; }
step done; ls -la $PREFIX/lib/*.a
echo DEPS_DONE
