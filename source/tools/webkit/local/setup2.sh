#!/bin/bash
# after setup1: sqlite, pixman, cairo, libwpe for PS5 (static) - background
. /home/claude/wkport/env.sh
cd /home/claude/wkport; U=/mnt/user-data/uploads
while ! grep -q ICU_PS5_DONE setup1.log; do sleep 20; done
export PKG_CONFIG_SYSROOT_DIR=/home/claude/ps5-homebrew-ui/.deps/pacbrew/v0.40.2/sysroot
unzip -q -o $U/sqlite-amalgamation-3460100.zip && cd sqlite-amalgamation-3460100 && ps5cc -O2 -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -c sqlite3.c -o sqlite3.o && llvm-ar rcs $P/lib/libsqlite3.a sqlite3.o && mkdir -p $P/include && cp sqlite3.h sqlite3ext.h $P/include/ && mkdir -p $P/lib/pkgconfig && printf 'prefix=%s\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\nName: SQLite\nDescription: sqlite\nVersion: 3.46.1\nLibs: -L${libdir} -lsqlite3\nCflags: -I${includedir}\n' $P > $P/lib/pkgconfig/sqlite3.pc; cd ..
echo SQLITE_DONE
tar -xzf $U/pixman-0_43_4_tar.gz && cd pixman-0.43.4 && meson setup b --cross-file ../cross.ini --prefix $P -Dtests=disabled -Dgtk=disabled -Dlibpng=disabled -Dopenmp=disabled -Ddemos=disabled > ../pixman.log 2>&1 && ninja -C b -j1 >> ../pixman.log 2>&1 && ninja -C b install >> ../pixman.log 2>&1; cd ..
echo PIXMAN_DONE
tar -xJf $U/cairo-1_18_2_tar.xz && cd cairo-1.18.2 && meson setup b --cross-file ../cross.ini --prefix $P -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled -Dtee=disabled -Dpng=enabled -Dfreetype=enabled -Dfontconfig=enabled -Dglib=disabled -Dtests=disabled -Dzlib=enabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dgtk_doc=false -Dlzo=disabled -Ddwrite=disabled > ../cairo.log 2>&1 && ninja -C b -j1 >> ../cairo.log 2>&1 && ninja -C b install >> ../cairo.log 2>&1; cd ..
echo CAIRO_DONE
tar -xJf $U/libwpe-1_16_0_tar.xz && cd libwpe-1.16.0 && meson setup b --cross-file ../cross.ini --prefix $P -Dbuild-docs=false > ../wpe.log 2>&1 && ninja -C b -j1 >> ../wpe.log 2>&1 && ninja -C b install >> ../wpe.log 2>&1; cd ..
echo WPE_DONE
ls $P/lib $P/lib/pkgconfig
