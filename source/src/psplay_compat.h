/* PS5 (FreeBSD-based libc) compatibility for a few NetSurf files, added with -include only where needed:
 * strcasecmp/strncasecmp live in <strings.h> there; inet_aton is hidden by NetSurf's _POSIX_C_SOURCE - inet_pton
 * (IPv4 dotted quad) stands in for it. */
#pragma once
#include <strings.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
static inline int psplay_inet_aton(const char *cp, struct in_addr *inp) { return inet_pton(AF_INET, cp, inp) == 1; }
#define inet_aton psplay_inet_aton
