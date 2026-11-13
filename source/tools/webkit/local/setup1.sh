#!/bin/bash
# ruby (host) + ICU (host tools, then PS5 static) - background
. /home/claude/wkport/env.sh
cd /home/claude/wkport; U=/mnt/user-data/uploads
set -x
if [ ! -x hostruby/bin/ruby ]; then
  tar -xzf $U/ruby-3_3_5_tar_gz.tar 2>/dev/null || tar -xf $U/ruby-3_3_5_tar_gz.tar
  RB=$(ls -d ruby-3.3.5* | head -1); [ -f "$RB" ] && tar -xzf "$RB"
  cd ruby-3.3.5 && CC=gcc ./configure --prefix=/home/claude/wkport/hostruby --disable-install-doc --disable-install-rdoc --without-gmp --with-out-ext=openssl,psych,readline,fiddle,zlib > ../ruby_conf.log 2>&1 && make -j1 > ../ruby_make.log 2>&1 && make install >> ../ruby_make.log 2>&1; cd ..
fi
ln -sf /home/claude/wkport/hostruby/bin/ruby bin/ruby
echo RUBY_DONE $(bin/ruby -v)
tar -xzf $U/icu4c-74_2-src.tgz
mkdir -p icu-host && cd icu-host && CC=gcc CXX=g++ ../icu/source/runConfigure Linux --disable-tests --disable-samples > ../icuh.log 2>&1 && make -j1 >> ../icuh.log 2>&1; cd ..
echo ICU_HOST_DONE
mkdir -p icu-ps5 && cd icu-ps5 && CC=ps5cc CXX=ps5cxx AR=llvm-ar RANLIB=llvm-ranlib CXXFLAGS="-std=c++17 -O2" CFLAGS=-O2 ../icu/source/configure --host=x86_64-unknown-freebsd --with-cross-build=/home/claude/wkport/icu-host --enable-static --disable-shared --disable-tests --disable-samples --disable-tools --disable-extras --with-data-packaging=static --prefix=$P > ../icup.log 2>&1 && make -j1 >> ../icup.log 2>&1 && make install >> ../icup.log 2>&1; cd ..
echo ICU_PS5_DONE $(ls $P/lib)
