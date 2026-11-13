/* config.h - Generated for PS5 build */
#ifndef _CONFIG_H_
#define _CONFIG_H_

#define PACKAGE "pcsx-rearmed"
#define PACKAGE_VERSION "1.0"
#define VERSION "1.0"

/* Disable features not needed on PS5 */
/* #undef HAVE_LIBCDIO */
/* #undef HAVE_CHD */
/* #undef HAVE_ZLIB */
/* #undef HAVE_LIBARCHIVE */
/* #undef HAVE_X11 */
/* #undef HAVE_GL */
/* #undef HAVE_GLES */
/* #undef HAVE_GTK */
/* #undef HAVE_SDL */
/* #undef HAVE_SDL2 */

/* Enable */
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STDIO_H 1
#define HAVE_UNISTD_H 1

/* Platform */
#define PS5_BUILD 1

#endif
