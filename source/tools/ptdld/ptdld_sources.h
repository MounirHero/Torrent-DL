/* ptdld_sources - Torrent & DL search providers.
 * Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Built-in free sources (torrents-csv, The Pirate Bay/apibay, YTS, EZTV, NYAA),
 * plus optional Prowlarr/Jackett and any number of user-added Torznab sources.
 * Each source can be turned on or off; the search queries only the enabled ones,
 * merges the results, drops duplicates by info-hash and sorts by seeders. */
#ifndef PTDLD_SOURCES_H
#define PTDLD_SOURCES_H

#define PTDL_CUSTOM_MAX 12

/* one search result (same shape ptdld_web.c already used) */
/* cloud: the connected service that already has it (ready at once), "" when none does */
typedef struct { char title[256], link[2048], source[64]; long long size; int seeds, peers; char cloud[24]; } ptdl_hit;

/* a user-added Torznab/Jackett-style source: a base URL and an API key */
typedef struct { char name[64], url[512], key[96]; int on; } ptdl_custom;

/* which sources are active, and the keys for the ones that need them.
 * Built-ins default on; Prowlarr/Jackett are on only once an address is set. */
typedef struct
{
    int tcsv, tpb, yts, eztv, nyaa;      /* built-in free sources (1 = on) */
    int prowlarr_on, jackett_on;         /* on only when the address below is set */
    char prowlarr[256], prowlarr_key[96];
    char jackett[256], jackett_key[96];
    ptdl_custom custom[PTDL_CUSTOM_MAX];
    int custom_n;
} ptdl_srccfg;

/* Search every enabled source for `query`, up to `max` results. Returns the count. */
int ptdl_sources_search(const char *query, const ptdl_srccfg *cfg, ptdl_hit *out, int max);

#endif
