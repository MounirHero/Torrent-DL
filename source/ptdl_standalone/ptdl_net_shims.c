// ps5-homebrew-ui - Torrent & DL (PTDL00000): shim di rete/fs per l'eboot autonomo.
// Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
// SPDX-License-Identifier: GPL-3.0-or-later
//
// I stub Sony di getaddrinfo/freeaddrinfo/statvfs vanno in crash sulla console
// (lo verifica tools/build.sh dopo il link). PS Play li ridefinisce in
// ppcore_shims.c, ma quello tira dentro mbedTLS e tutta la rete di PS Play.
// L'eboot di Torrent & DL parla SOLO col servizio ptdld in loopback (127.0.0.1),
// quindi qui basta un getaddrinfo per IP numerici e "localhost" (niente DNS: la
// risoluzione dei nomi veri la fa ptdld, l'ELF separato). statvfs risponde con
// spazio ampio: serve solo a far passare i controlli di spazio su disco.

#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/statvfs.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int ptdl_port(const char *service, int *port)
{
    if (!service || !*service) { *port = 0; return 0; }
    char *end = NULL;
    long value = strtol(service, &end, 10);
    if (end && *end == '\0') { *port = (int)value; return 0; }
    if (!strcasecmp(service, "http"))  { *port = 80;  return 0; }
    if (!strcasecmp(service, "https")) { *port = 443; return 0; }
    if (!strcasecmp(service, "ftp"))   { *port = 21;  return 0; }
    return -1;
}

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res)
{
    if (!res) return EAI_FAIL;
    *res = NULL;
    if (!node && !service) return EAI_NONAME;

    const int family = hints ? hints->ai_family : AF_UNSPEC;
    if (family != AF_UNSPEC && family != AF_INET)
        return EAI_FAMILY; // la rete PS5 e' solo IPv4

    int port = 0;
    if (ptdl_port(service, &port) != 0) return EAI_SERVICE;

    struct in_addr addr;
    if (node)
    {
        if (!strcasecmp(node, "localhost"))
            addr.s_addr = htonl(INADDR_LOOPBACK);
        else if (inet_pton(AF_INET, node, &addr) != 1)
            return EAI_NONAME; // solo IP numerici: i nomi li risolve ptdld
    }
    else
        addr.s_addr = htonl((hints && (hints->ai_flags & AI_PASSIVE))
                                ? INADDR_ANY : INADDR_LOOPBACK);

    struct block { struct addrinfo ai; struct sockaddr_in sin; } *b =
        (struct block *)calloc(1, sizeof(*b));
    if (!b) return EAI_MEMORY;
    b->sin.sin_len = sizeof(b->sin);
    b->sin.sin_family = AF_INET;
    b->sin.sin_port = htons((uint16_t)port);
    b->sin.sin_addr = addr;
    b->ai.ai_family = AF_INET;
    b->ai.ai_socktype = (hints && hints->ai_socktype) ? hints->ai_socktype : SOCK_STREAM;
    b->ai.ai_protocol = hints ? hints->ai_protocol : 0;
    b->ai.ai_addrlen = sizeof(b->sin);
    b->ai.ai_addr = (struct sockaddr *)&b->sin;
    *res = &b->ai;
    return 0;
}

void freeaddrinfo(struct addrinfo *ai)
{
    while (ai)
    {
        struct addrinfo *next = ai->ai_next;
        free(ai); // addrinfo e sockaddr_in stanno nello stesso blocco
        ai = next;
    }
}

int statvfs(const char *path, struct statvfs *st)
{
    (void)path;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    st->f_bsize = 4096;
    st->f_frsize = 4096;
    st->f_blocks = (fsblkcnt_t)1 << 28; // ~1 TiB: spazio ampio, controlli passano
    st->f_bfree = (fsblkcnt_t)1 << 27;
    st->f_bavail = (fsblkcnt_t)1 << 27;
    st->f_files = (fsfilcnt_t)1 << 20;
    st->f_ffree = (fsfilcnt_t)1 << 19;
    st->f_favail = (fsfilcnt_t)1 << 19;
    st->f_namemax = 255;
    return 0;
}
