/* ptdld_cloud - Torrent & DL's cloud accounts: debrid services that download a torrent on their servers, or unlock a
 * hoster's link, and hand the files back as plain direct links (which then come down with several connections each).
 * Copyright (C) 2026 InsideMatrixDev
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Services: Real-Debrid and AllDebrid (signed in with a code: the QR on the PS5 opens the service's own page),
 * Premiumize, TorBox, Debrid-Link, Offcloud and put.io (an API key or token, pasted in the web panel the QR opens). */
#ifndef PTDLD_CLOUD_H
#define PTDLD_CLOUD_H
#include <stddef.h>
#include "ptdld_sources.h"

void ptdl_cloud_start(void);
/* the control port's cloud commands (see ptdld_cloud.c): 1 = handled */
int ptdl_cloud_control(int fd, const char *line, void (*reply)(int, const char *));
/* A torrent to the cloud, when a connected service is on and "Torrents through the cloud" is on: the job's id (>= 0),
 * or -1 when it stays with the torrent engine. magnet: the link; tfile: the .torrent it came from, if any (kept for the
 * fall back to the torrent engine). */
int ptdl_cloud_try(const char *magnet, const char *tfile, const char *dir, const char *label, int paused);
/* a .torrent's magnet (info hash and name), 0 = done */
int ptdl_cloud_magnet_of(const unsigned char *data, size_t n, char *out, size_t cap);
/* a hoster's link made direct by a connected service ("Unlock hoster links"): 0 = out holds the direct link */
int ptdl_cloud_unlock(const char *link, char *out, size_t cap);
/* search results the connected services already have (cloud[] = the service's short name) */
void ptdl_cloud_mark_cached(ptdl_hit *hits, int n);
/* JSON for the web panel: the accounts, the cloud jobs (items of the queue), a folder of a service's cloud. malloc'd. */
char *ptdl_cloud_accounts_json(void);
char *ptdl_cloud_jobs_json(void);   /* "" or ",{...},{...}": appended to the queue's items */
char *ptdl_cloud_list_json(const char *prov, const char *parent);
/* the panel's actions: login / key / off / on / use, and getting files from the cloud */
char *ptdl_cloud_account_action(const char *prov, const char *action, const char *value);
int ptdl_cloud_get(const char *prov, const char *kind, const char *item, const char *dir, int paused);
void ptdl_cloud_job_cmd(const char *verb, int id);
/* the two switches (settings.txt): torrents through the cloud, hoster links unlocked by the cloud */
void ptdl_cloud_set_opts(int torrents, int links);
#endif
