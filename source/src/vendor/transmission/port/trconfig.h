/*
 * trconfig.h — configurazione del port libtransmission 3.00 per PS5
 * (ps5-payload-sdk, userland FreeBSD/prospero).
 *
 * I sorgenti upstream prendono le HAVE_* dai flag CMake/autotools; qui le
 * raccogliamo in un unico header forzato in testa a ogni TU del port
 * (-include trconfig.h, regola TR_OBJS nel Makefile). NON include a sua
 * volta nulla: e' solo definizioni, sicuro da pre-includere ovunque.
 *
 * Ogni HAVE_* e' stata verificata a mano contro gli header del SDK
 * (target/include + target/user/homebrew/include), non indovinata.
 */
#ifndef PSPLAY_TRANSCONFIG_H
#define PSPLAY_TRANSCONFIG_H

/* abilita gli header interni di libtransmission (sono dietro guardia) */
#ifndef __TRANSMISSION__
#define __TRANSMISSION__ 1
#endif

/* ---- crypto: backend polarssl/mbedTLS (PSPlay gia' linka mbedTLS 2.28) -- */
#define POLARSSL_IS_MBEDTLS 1
/* b64: usa il copy bundled (third_party/transmission/b64), non quello di sistema */
/* USE_SYSTEM_B64 non definito apposta */

/* ---- libc prospero (verificato nel SDK) ---------------------------------- */
#define HAVE_PREAD 1
#define HAVE_PWRITE 1
/* #undef HAVE_MEMMEM */  /* v101.122: prospero libc non ha memmem — usa il fallback upstream */
#define HAVE_STRLCPY 1
#define HAVE_STRSEP 1
#define HAVE_STRCASESTR 1
#define HAVE_USELOCALE 1
#define HAVE_LOCALTIME_R 1
#define HAVE_MKDTEMP 1
/* #undef HAVE_VALLOC */  /* v101.122: prospero libc non ha valloc — posix_memalign/malloc */
#define HAVE_GETPAGESIZE 1
#define HAVE_FLOCK 1
#define HAVE_STATVFS 1
#define HAVE_SYS_STATVFS_H 1
#define HAVE_POSIX_FADVISE 1
#define HAVE_POSIX_FALLOCATE 1

/* ---- assenti / non voluti ------------------------------------------------- */
/* niente gettext/libintl: tr_gettext() torna la stringa originale */
/* niente iconv: tr_utf8clean() usa il fallback interno */
/* Torrent & DL: uTP on. libutp (C++, the 2013 API that Transmission 3.00 was written against: src/vendor/transmission/
 * libutp, from transmission/libutp at fda9f4b) is built by tools/ptdld/build-deps.sh; tr-utp.c from Transmission 3.00. */
#define WITH_UTP 1
/* niente UPnP/NAT-PMP: upnp.c/natpmp.c esclusi, stub in port/ */
/* niente RPC server (evhttp): rpc-server.c/rpcimpl.c esclusi, stub in port/ */
/* niente inotify/kqueue-watchdir: watchdir*.c esclusi */
/* niente getmntent/xfs quota/fallocate64: Linux-only */

/* ---- metadati pacchetto (usati da log/sessione) --------------------------- */
#ifndef PACKAGE_NAME
#define PACKAGE_NAME "psplay-libtransmission"
#endif
#ifndef PACKAGE_VERSION
#define PACKAGE_VERSION "3.00-psplay"
#endif
/* upstream la definisce CMake (-DPACKAGE_DATA_DIR=\"...\"): serve solo per
   cercare i file di traduzione/Gettext, che non usiamo */
#ifndef PACKAGE_DATA_DIR
#define PACKAGE_DATA_DIR ""
#endif

#endif /* PSPLAY_TRANSCONFIG_H */
