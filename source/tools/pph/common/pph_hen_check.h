/* pph_hen_check.h — detect conflicting HEN / injection processes
 * GPL-3.0-or-later (strategy table derived from OnionHEN libonion_conflict by LightningMods)
 *
 * Call pph_hen_detect() from both the daemon (before injecting) and from PS Play
 * (before auto-launching the daemon). Returns the HEN family name on conflict, NULL if safe.
 *
 * Detection strategies:
 *   Process-name match (ki_comm, COMMLEN=19 chars, case-sensitive):
 *     - etaHEN, GoldHEN, Yoncore, kylin-core, wmdw-jwm, CheatRunner (OnionHEN family)
 *     - PPH itself (psplay-ppd, psplay-pph) — prevents double-injection
 *   File-sentinel match (presence of a known lock/pid file left by other HENs):
 *     - /data/OnionHEN/OnionHEN.log   → OnionHEN running or recently ran
 *     - /data/etaHEN/etaHEN.pid       → etaHEN
 *     - /data/GoldHEN/GoldHEN.pid     → GoldHEN
 *   Process-name check only (no file sentinel, since some HENs leave nothing on disk).
 *
 * Fail-open: if sysctl fails we return NULL (don't block the launch on uncertainty).
 */
#pragma once
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <signal.h>
#ifndef SIGKILL
#define SIGKILL 9
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- process-name table (from OnionHEN libonion_conflict + additions) ---- */
typedef struct { const char *family; const char *proc_names[6]; } PphConflictEntry;

static const PphConflictEntry kPphConflicts[] = {
    /* OnionHEN daemon processes spawned by elfldr */
    { "OnionHEN",    { "onionHEN", "OnionHEN", "onion_daemon", "onion-daemon", NULL } },
    /* etaHEN (LightningMods) */
    { "etaHEN",      { "etaHEN Utility Da", "etaHEN Critical", "etaHEN", NULL } },
    /* GoldHEN */
    { "GoldHEN",     { "GoldHEN", "goldhen", NULL } },
    /* Yoncore (sealcola) */
    { "Yoncore",     { "Yoncore", "Yoncore.elf", NULL } },
    /* kylin-core */
    { "kylin-core",  { "kylin-core", "kylin-core.elf", NULL } },
    /* wmdw-jwm */
    { "wmdw-jwm",    { "wmdw-jwm", "wmdw-jwm.elf", NULL } },
    /* CheatRunner (standalone) */
    { "CheatRunner", { "CheatRunner", "CheatRunner.elf", NULL } },
    /* v10.01b: PPH is NOT listed here - a second PPH copy is handled by other_instance_alive in the daemon, not by the
     * HEN-conflict check (log #54: pph_hen_detect found our own stale pid 84 and exited with "PPH already active"). */
    { NULL, { NULL } }
};

/* ---- file-sentinel table ---- */
static const struct { const char *family; const char *path; } kPphSentinels[] = {
    { "OnionHEN", "/data/OnionHEN/OnionHEN.log"    },
    { "etaHEN",   "/data/etaHEN/etaHEN.pid"         },
    { "GoldHEN",  "/data/GoldHEN/GoldHEN.pid"       },
    { NULL, NULL } /* v10.01b: PPH's own pid file removed - see the conflict table note */
};

/* ki_pid @0x48, ki_comm char[20] @0xBD inside kinfo_proc */
extern int kill(pid_t, int);
static inline const char *pph_hen_detect(void)
{
    /* 1. Sentinel files (fast, no kernel call) */
    for (int i = 0; kPphSentinels[i].family; ++i)
    {
        struct stat st;
        if (stat(kPphSentinels[i].path, &st) == 0)
        {
            return kPphSentinels[i].family;
        }
    }

    /* 2. Process names via sysctl kern.proc.proc */
    int mib[3] = {1, 14, 100};
    size_t sz = 0;
    if (sysctl(mib, 3, NULL, &sz, NULL, 0) || sz == 0) return NULL; /* fail-open */
    unsigned char *buf = (unsigned char *)malloc(sz * 2);
    if (!buf) return NULL;
    sz *= 2;
    if (sysctl(mib, 3, buf, &sz, NULL, 0)) { free(buf); return NULL; }
    const char *found = NULL;
    for (size_t off = 0; off + 4 <= sz && !found; )
    {
        unsigned int esz = 0; memcpy(&esz, buf + off, 4);
        if (!esz || off + esz > sz) break;
        char comm[20] = {}; memcpy(comm, buf + off + 0xBD, 19);
        off += esz;
        if (!comm[0]) continue;
        for (int ci = 0; kPphConflicts[ci].family && !found; ++ci)
            for (int ni = 0; kPphConflicts[ci].proc_names[ni] && !found; ++ni)
                if (strncmp(comm, kPphConflicts[ci].proc_names[ni], 19) == 0)
                    found = kPphConflicts[ci].family;
    }
    free(buf);
    return found;
}

#ifdef __cplusplus
}
#endif
