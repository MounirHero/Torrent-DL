/* libplist config for the PS5 payload build (ppcast) */
#define HAVE_STRNDUP 1
/* no strptime in the payload libc: libplist parses dates itself */
#define HAVE_TIMEGM 1
#define HAVE_GMTIME_R 1
#define HAVE_LOCALTIME_R 1
#define PACKAGE_VERSION "2.6.0"
