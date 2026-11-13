/* pp_cheats.c — motore cheat interno. Vedi pp_cheats.h. */
#include "pp_cheats.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/types.h>
#ifndef PP_CHEATS_PC_TEST
#include <sys/sysctl.h>
#endif
extern long __crt_syscall(long nr, ...);
#ifndef PP_CHEATS_PC_TEST
static int mdbg_write(int pid, unsigned long addr, const void *src, unsigned long len)
{
    struct { int pid; int pad; unsigned long addr; unsigned long len; const void *src; }
        a = { pid, 0, addr, len, src };
    return (int)__crt_syscall(573, 9, &a, sizeof(a), 1 /*COPYIN*/);
}
int pp_cheats_find_game(const char *title_id)
{
    if (!title_id || !title_id[0]) return -1;
    int mib[4] = { 1, 14, 8, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return -1;
    uint8_t *buf = (uint8_t *)malloc(sz + 4096);
    if (!buf) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return -1; }
    int found = -1;
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        if (p + 447 + 32 <= buf + sz) {
            const char *comm = (const char *)(p + 447);
            if (strstr(comm, title_id)) { found = (int)pid; break; }
        }
        p += ksz;
    }
    free(buf);
    return found;
}
#define KERN_PROC_VMMAP 32
unsigned long pp_cheats_game_base(int pid)
{
    int mib[4] = { 1, 14, KERN_PROC_VMMAP, pid };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return 0;
    sz = sz * 4 / 3 + 65536;
    uint8_t *raw = (uint8_t *)malloc(sz);
    if (!raw) return 0;
    if (sysctl(mib, 4, raw, &sz, NULL, 0) != 0) { free(raw); return 0; }
    unsigned long base = 0;
    for (size_t off = 0; off + 72 < sz; ) {
        uint32_t esz = *(uint32_t *)(raw + off);
        if (esz < 72 || off + esz > sz) break;
        unsigned long s = *(unsigned long *)(raw + off + 0);
        int prot = *(int *)(raw + off + 64);
        if (prot & 4) { base = s; break; }
        off += esz;
    }
    free(raw);
    return base;
}
int pp_cheats_apply(int pid, unsigned long base, const pp_cheat_poke *pokes, int n, int abs)
{
    int done = 0;
    for (int i = 0; i < n; i++) {
        unsigned long addr = abs ? pokes[i].offset : base + pokes[i].offset;
        int len = pokes[i].len;
        if (len < 1 || len > 16) continue;
        if (mdbg_write(pid, addr, pokes[i].bytes, (unsigned long)len) == 0)
            ++done;
    }
    return done;
}
#else
int pp_cheats_find_game(const char *t) { (void)t; return -1; }
unsigned long pp_cheats_game_base(int pid) { (void)pid; return 0; }
int pp_cheats_apply(int pid, unsigned long base, const pp_cheat_poke *p, int n, int abs)
{ (void)pid;(void)base;(void)p;(void)n;(void)abs; return 0; }
#endif
