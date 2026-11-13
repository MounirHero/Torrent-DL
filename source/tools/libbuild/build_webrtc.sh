#!/bin/bash
# PS Play v10.02 - builds third_party/prebuilt/webrtc/libpsdc.a: libdatachannel (WebRTC: PeerConnection, tracks, data
# channels) + libjuice (ICE) + usrsctp (SCTP) + libsrtp 3 (SRTP, OpenSSL crypto from PacBrew) + the PS5 shim.
# Sources in third_party/src/webrtc (upstream master/main, October 2026). Local changes:
#   - libdatachannel src/impl/dtlssrtptransport.cpp: adapted to the libsrtp 3 API (opaque policies, explicit lengths);
#     the upstream file is kept as dtlssrtptransport.cpp.upstream
#   - ioctl/fcntl/syscall renamed to psdc_* (compat/psdc_compat.c): the app sandbox refuses FIONBIO/O_NONBLOCK on
#     sockets (SO_NBIO works) - approach from PSBox Cloud Gaming (RafaelNGP, GPL-3.0)
# C++ is built WITH exceptions and RTTI (libdatachannel needs them; the SDK has libc++abi + libunwind). Code that calls
# libdatachannel must also be built with -fexceptions (PS Play itself uses -fno-exceptions): see xcstream.
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); S=$R/third_party/src/webrtc; O=${1:-/tmp/psdc_obj}; rm -rf "$O"; mkdir -p "$O"
CC="env PS5_PAYLOAD_SDK=$R/.deps/native/ps5-payload-sdk PS5_CLANG=${PS5_CLANG:-clang-18} USE_CCACHE=0 sh $R/tooling/prospero-clang18"
H=$R/.deps/pacbrew/v0.40.2/sysroot/user/homebrew/include
REN="-Dioctl=psdc_ioctl -Dfcntl=psdc_fcntl -Dsyscall=psdc_syscall -include sys/ioctl.h -include fcntl.h"
C="-std=gnu11 -O2 -w -ffunction-sections -fdata-sections -DNDEBUG"
# v10.02: the PS5 (FreeBSD) socket addresses start with a length byte (sa_len, sin_len): usrsctp and libdatachannel must
# know it, or struct sockaddr_conn is laid out Linux-style and its family lands in sa_len -> usrsctp_bind failed with
# EADDRNOTAVAIL (errno 49, "Could not bind usrsctp socket") and the Xbox Cloud stream closed before the data channel.
BSDLEN="-DHAVE_SA_LEN -DHAVE_SIN_LEN -DHAVE_SIN6_LEN -DHAVE_SCONN_LEN"
$CC $C -c $S/compat/psdc_compat.c -o $O/psdc_compat.o
for f in $S/libjuice/src/*.c; do $CC $C -DRELEASE=1 -DUSE_NETTLE=0 -DNO_SERVER -DJUICE_STATIC -DJUICE_EXPORTS -D_GNU_SOURCE -include pthread.h $REN \
  -I$S/libjuice/include -I$S/libjuice/include/juice -I$H -c $f -o $O/juice_$(basename $f).o; done
for f in $S/usrsctp/usrsctplib/*.c $S/usrsctp/usrsctplib/netinet/*.c $S/usrsctp/usrsctplib/netinet6/*.c; do $CC $C -D__Userspace__ -DSCTP_SIMPLE_ALLOCATOR $BSDLEN \
  -DSCTP_PROCESS_LEVEL_LOCKS -DHAVE_SYS_QUEUE_H -DHAVE_STDATOMIC_H $REN -I$S/usrsctp/usrsctplib -I$H -c $f -o $O/sctp_$(basename $f).o; done
for f in srtp/srtp.c srtp/srtp_policy.c crypto/cipher/cipher.c crypto/cipher/null_cipher.c crypto/cipher/aes_icm_ossl.c crypto/cipher/aes_gcm_ossl.c \
  crypto/cipher/cipher_test_cases.c crypto/hash/auth.c crypto/hash/null_auth.c crypto/hash/hmac_ossl.c crypto/hash/auth_test_cases.c crypto/kernel/alloc.c \
  crypto/kernel/crypto_kernel.c crypto/kernel/err.c crypto/kernel/key.c crypto/math/datatypes.c crypto/replay/rdb.c crypto/replay/rdbx.c; do
  $CC $C -DHAVE_CONFIG_H -I$S/libsrtp -I$S/libsrtp/include -I$S/libsrtp/crypto/include -I$H -c $S/libsrtp/$f -o $O/srtp_$(basename $f).o; done
X="-x c++ -std=gnu++17 -O2 -w -fexceptions -fcxx-exceptions -frtti -funwind-tables -ffunction-sections -fdata-sections -DNDEBUG -D_GNU_SOURCE \
  -DRTC_ENABLE_MEDIA=1 -DRTC_ENABLE_WEBSOCKET=0 -DUSE_GNUTLS=0 -DUSE_MBEDTLS=0 -DUSE_NICE=0 -DRTC_SYSTEM_SRTP=0 -DRTC_SYSTEM_JUICE=0 -DRTC_STATIC \
  -DRTC_EXPORTS -DJUICE_STATIC $BSDLEN -include pthread.h -include unistd.h $REN -I$S/libdatachannel/include -I$S/libdatachannel/include/rtc \
  -I$S/libdatachannel/src -I$S/plog/include -I$S/libjuice/include -I$S/usrsctp/usrsctplib -I$S/libsrtp/include -I$H"
for f in $S/libdatachannel/src/*.cpp; do $CC $X -c $f -o $O/api_$(basename $f).o; done
for f in $S/libdatachannel/src/impl/*.cpp; do $CC $X -c $f -o $O/impl_$(basename $f).o; done
mkdir -p $R/third_party/prebuilt/webrtc/include; rm -f $R/third_party/prebuilt/webrtc/libpsdc.a
${AR:-llvm-ar} rcs $R/third_party/prebuilt/webrtc/libpsdc.a $O/*.o
rm -rf $R/third_party/prebuilt/webrtc/include/{rtc,plog}; cp -r $S/libdatachannel/include/rtc $S/plog/include/plog $R/third_party/prebuilt/webrtc/include/
echo "libpsdc.a: $(ls $O/*.o | wc -l) objects"
