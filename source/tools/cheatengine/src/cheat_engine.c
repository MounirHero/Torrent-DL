/* PS Play - the cheat engine helper (psplay-cheats.elf).
 *
 * Runs as a payload (sent to the elf loader at :9021). It stays resident with PS Play closed. When a game starts it
 * finds the game's process, maps the active cheats for that title, and writes them into the game's memory with mdbg -
 * the same mechanism OnionHEN uses (source/util/source/cheats, GPL-3.0-or-later), so PS Play no longer needs etaHEN for
 * cheats.
 *
 * PS Play writes, per title, /data/ps_play/cheats/active/<TITLE_ID>.pct ("PS Play cheat table"), a small binary of the
 * enabled patches. This helper watches that folder and the running title, and (re)applies on a title change or a file
 * change. A patch is: module index (0xFFFF = absolute) + offset + on-bytes; the helper keeps the original bytes to turn
 * a cheat off.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>

int sceKernelGetProcessName(int pid, char *name);

#define LOG "/data/ps_play/logs/cheat_engine.log"
#define ACTIVE_DIR "/data/ps_play/cheats/active"
#define MAX_PATCH 64
#define MAX_BYTES 64
#define PP_CHEAT_ENGINE_VERSION 3 /* v1.005: 3 = never patches a different named title (PS Play was patched by 2) */
#define PP_CHEAT_ENGINE_VERSION_OLD 2 /* v1.005: packed/legacy .pct tables, verified writes (PS Play checks it) */

static void elog(const char *fmt, ...)
{
    FILE *f = fopen(LOG, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}
/* v1.005: a console system notification (toast), like ppdl/the download service shows. */
extern int sceKernelSendNotificationRequest(int, void *, unsigned long, int);
static void notify(const char *fmt, ...)
{
    struct { char pad[45]; char message[3075]; } r;
    memset(&r, 0, sizeof r);
    va_list ap; va_start(ap, fmt);
    vsnprintf(r.message, sizeof r.message, fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

/* the .pct file: header then patches */
#pragma pack(push, 1)
typedef struct { char magic[4]; uint32_t version; char title_id[16]; uint32_t patch_count; } pct_header;
typedef struct { uint16_t module; uint16_t len; uint64_t offset; uint8_t on[MAX_BYTES]; } pct_patch_v1;
/* v1.004: format 2 also carries the ORIGINAL bytes - used to verify (and find) the address before writing */
typedef struct { uint16_t module; uint16_t len; uint64_t offset; uint8_t on[MAX_BYTES]; uint16_t off_len, pad; uint8_t off[MAX_BYTES]; } pct_patch;
#pragma pack(pop)

typedef struct { pct_patch p; uint8_t saved[MAX_BYTES]; int applied; uint64_t addr; } live_patch;

static live_patch g_live[MAX_PATCH];
static int g_live_n;
static char g_cur_title[16];
static int g_cur_pid;
static time_t g_cur_mtime;

/* v9.95: the game is found by its TITLE ID from the kernel's app info (as OnionHEN's util_platform.c does). v9.90
 * matched any process named "eboot" - PS Play itself is eboot.bin, so it could have patched the wrong process. */
/* v9.99: PACKED - log #50 showed "47000" for PSPL47000: without packing the compiler put 4 bytes of padding before
 * unknown1 and every title id was read 4 bytes too far, so no game ever matched (GTA V included) */
typedef struct __attribute__((packed)) { uint32_t app_id; uint64_t unknown1; uint32_t app_type; char title_id[10]; char unknown2[0x3c]; } app_info_t;
_Static_assert(__builtin_offsetof(app_info_t, title_id) == 16, "app_info title_id offset");
int sceKernelGetAppInfo(int pid, app_info_t *info);
static int pid_is_title(int pid, const char *title_id)
{
    app_info_t ai;
    memset(&ai, 0, sizeof ai);
    if (sceKernelGetAppInfo(pid, &ai) < 0) return 0;
    return strncmp(ai.title_id, title_id, 9) == 0;
}
int sceSystemServiceGetAppIdOfRunningBigApp(void);
/* v9.96: OnionHEN's other way - the app in the foreground (the "big app") by its APP id; used when the title id of a
 * process does not match (PS4 games). The big app's own title id must still be the one of the table. */
static int find_bigapp_pid(const char *title_id)
{
    const int appid = sceSystemServiceGetAppIdOfRunningBigApp();
    if (appid <= 0) return -1;
    /* v1.005: the foreground game often runs as a big app whose per-pid title_id is blank or differs from the launcher.
       Walk every pid with that app_id; take the one whose title matches, else the first real one (app_type game),
       and only reject when a DIFFERENT real game title is clearly in the foreground. */
    int fallback = -1;
    for (int pid = 1; pid < 10000; pid++)
    {
        app_info_t ai;
        memset(&ai, 0, sizeof ai);
        if (sceKernelGetAppInfo(pid, &ai) < 0 || (int)ai.app_id != appid) continue;
        if (!ai.title_id[0]) { if (fallback < 0) fallback = pid; continue; } /* blank title under the big app: candidate */
        if (strncmp(ai.title_id, title_id, 9) == 0) return pid;              /* exact match: best */
        /* v1.005 (engine 3): a NAMED title that is not ours is never a target. Engine 2 took it as a fallback, so with PS
         * Play in the foreground the cheat bytes were written into PS PLAY itself (log #75: "using pid 2892" = PS Play's
         * pid, applied 1/1 patches to it, hundreds of times). PS Play's own IDs and system apps are refused outright. */
        if (strncmp(ai.title_id, "PSPL", 4) == 0 || strncmp(ai.title_id, "LAPY", 4) == 0 || strncmp(ai.title_id, "NPXS", 4) == 0)
            elog("bigapp 0x%x: pid %d is %.9s (PS Play / system) - never patched", appid, pid, ai.title_id);
    }
    if (fallback >= 0)
        elog("bigapp 0x%x: no exact title match for %.9s, using pid %d", appid, title_id, fallback);
    return fallback;
}
static int find_game_pid(const char *title_id)
{
    int any = -1;
    for (int pid = 1; pid < 10000; pid++)
        if (pid_is_title(pid, title_id))
        {
            char name[64] = {0};
            if (sceKernelGetProcessName(pid, name) == 0 && strstr(name, "eboot")) return pid; /* the game's main executable */
            if (any < 0) any = pid; /* v9.96: a PS4 game may run under another process name - take it if no eboot */
        }
    return any >= 0 ? any : find_bigapp_pid(title_id);
}
/* v9.96: what the engine sees - every titled process (the v9.95 log said nothing between "started" and nothing) */
static void log_running_titles(void)
{
    char line[900];
    int len = snprintf(line, sizeof line, "running titles:");
    for (int pid = 1; pid < 10000 && len < (int)sizeof line - 40; pid++)
    {
        app_info_t ai;
        memset(&ai, 0, sizeof ai);
        if (sceKernelGetAppInfo(pid, &ai) < 0 || !ai.title_id[0]) continue;
        char name[64] = {0};
        sceKernelGetProcessName(pid, name);
        len += snprintf(line + len, sizeof line - (size_t)len, " %.9s(pid %d %.20s)", ai.title_id, pid, name);
    }
    /* v1.005: also report the big app's own pid + title so we can see what the foreground game really is */
    const int bapp = sceSystemServiceGetAppIdOfRunningBigApp();
    for (int pid = 1; pid < 10000; pid++)
    {
        app_info_t ai; memset(&ai, 0, sizeof ai);
        if (sceKernelGetAppInfo(pid, &ai) < 0 || (int)ai.app_id != bapp) continue;
        len += snprintf(line + len, sizeof line - (size_t)len, " [BIGAPP pid %d title '%.9s' type %u]", pid, ai.title_id, ai.app_type);
        break;
    }
    elog("%s | big app id 0x%x", line, bapp);
}

/* module base: the game's eboot - looked up BY NAME first (v1.004), handle 0 as before */
static uint64_t module_base(int pid, uint16_t module)
{
    if (module == 0xFFFF) return 0; /* absolute */
    if (module == 0)
    {
        uint32_t h = 0;
        if (kernel_dynlib_handle(pid, "eboot.bin", &h) == 0)
        {
            const intptr_t b = kernel_dynlib_mapbase_addr(pid, h);
            if (b > 0) return (uint64_t)b;
        }
    }
    intptr_t base = kernel_dynlib_mapbase_addr(pid, module);
    return base > 0 ? (uint64_t)base : 0;
}

/* v1.004: where do this table's offsets point? Candidate "address = X + offset" rules, scored by how many patches find
 * their ORIGINAL bytes (or their cheat bytes, already applied) there. Chosen once per game start; logged. */
static int64_t g_adj;        /* address = module base + offset + g_adj (absolute patches: offset + g_adj_abs) */
static int g_calibrated, g_verified_only;
static int score_rule(int pid, uint64_t base0, int64_t adj, int *with_orig)
{
    int hits = 0, n = 0;
    for (int i = 0; i < g_live_n; i++)
    {
        const pct_patch *p = &g_live[i].p;
        if (!p->off_len || p->module == 0xFFFF) continue;
        n++;
        uint8_t now[MAX_BYTES];
        const uint64_t a = base0 + p->offset + (uint64_t)adj;
        if (mdbg_copyout(pid, (intptr_t)a, now, p->off_len) < 0) continue;
        if (memcmp(now, p->off, p->off_len) == 0 || (p->len && memcmp(now, p->on, p->len < p->off_len ? p->len : p->off_len) == 0)) hits++;
    }
    *with_orig = n;
    return hits;
}
static void calibrate(int pid)
{
    g_calibrated = 1;
    g_adj = 0;
    g_verified_only = 0;
    const uint64_t base0 = module_base(pid, 0);
    const int64_t cands[] = {0, -(int64_t)0x400000, (int64_t)0x400000, -(int64_t)base0}; /* as is, PS4-style offsets, the other way, absolute */
    const char *names[] = {"base + offset", "base + offset - 0x400000", "base + offset + 0x400000", "offset as an absolute address"};
    int best = -1, best_hits = 0, n = 0;
    for (int c = 0; c < 4; c++)
    {
        int with = 0;
        const int h = score_rule(pid, base0, cands[c], &with);
        n = with;
        elog("calibration: %s -> %d/%d patches find their original bytes", names[c], h, with);
        if (h > best_hits) { best_hits = h; best = c; }
    }
    if (n == 0) { elog("calibration: the cheat file has no original bytes - writing at base + offset, unverified"); return; }
    if (best < 0) { g_verified_only = 1; elog("calibration: NO rule matches - the cheats are for another game version; nothing is written"); return; }
    g_adj = cands[best];
    g_verified_only = 1; /* only patches whose bytes match are written */
    elog("calibration: using \"%s\" (eboot base 0x%llx)", names[best], (unsigned long long)base0);
}

static int g_fail_logged; /* v9.96: failures are reported once per table load, not twice a second */
static int g_notified;    /* v1.005: the "Cheats applied" toast: once per game start and once per change of the table */
static void apply_all(int pid, int on)
{
    int ok = 0, no_base = 0, rd_fail = 0, wr_fail = 0, mismatch = 0;
    if (on && !g_calibrated) calibrate(pid);
    uint64_t base0 = 0;
    for (int i = 0; i < g_live_n; i++)
    {
        live_patch *lp = &g_live[i];
        const uint64_t base = module_base(pid, lp->p.module);
        if (lp->p.module == 0) base0 = base;
        if (lp->p.module != 0xFFFF && base == 0) { if (on && !lp->applied) no_base++; continue; }
        lp->addr = base + lp->p.offset + (uint64_t)g_adj;
        if (on && !lp->applied)
        {
            if (mdbg_copyout(pid, (intptr_t)lp->addr, lp->saved, lp->p.len) < 0) { rd_fail++; continue; } /* keep the original */
            if (g_verified_only && lp->p.off_len && memcmp(lp->saved, lp->p.off, lp->p.off_len < lp->p.len ? lp->p.off_len : lp->p.len) != 0 &&
                memcmp(lp->saved, lp->p.on, lp->p.len) != 0)
            { mismatch++; continue; } /* v1.004: not the expected bytes - never write blind into the game */
            if (mdbg_copyin(pid, lp->p.on, (intptr_t)lp->addr, lp->p.len) < 0) { wr_fail++; continue; }
            {   /* v1.005: an "applied" patch is one whose bytes are really in the game now */
                uint8_t chk[MAX_BYTES];
                if (mdbg_copyout(pid, (intptr_t)lp->addr, chk, lp->p.len) < 0 || memcmp(chk, lp->p.on, lp->p.len) != 0)
                {
                    if (!g_fail_logged) elog("patch at 0x%llx: written but the game's bytes did not change", (unsigned long long)lp->addr);
                    wr_fail++;
                    continue;
                }
            }
            lp->applied = 1;
            ok++;
        }
        else if (on && lp->applied) /* v9.95: the game may have rewritten the bytes - write them again */
        {
            uint8_t now[MAX_BYTES];
            if (mdbg_copyout(pid, (intptr_t)lp->addr, now, lp->p.len) >= 0 && memcmp(now, lp->p.on, lp->p.len) != 0)
                mdbg_copyin(pid, lp->p.on, (intptr_t)lp->addr, lp->p.len);
        }
        else if (!on && lp->applied)
        {
            mdbg_copyin(pid, lp->saved, (intptr_t)lp->addr, lp->p.len); /* restore */
            lp->applied = 0;
        }
    }
    if (on && ok)
    {
        elog("applied %d/%d patches to pid %d (eboot base 0x%llx)", ok, g_live_n, pid, (unsigned long long)base0);
        static char last_title[16]; static time_t last_mtime; static int last_ok = -1;
        if (!g_notified && (strncmp(last_title, g_cur_title, 16) != 0 || last_mtime != g_cur_mtime || last_ok != ok))
        {   /* v1.005: a toast only when something the user cares about changed - never again for the same game + table */
            notify("Cheats applied\n%d/%d active", ok, g_live_n);
            memcpy(last_title, g_cur_title, 16); last_mtime = g_cur_mtime; last_ok = ok;
        }
        g_notified = 1;
    }
    if (on && (no_base || rd_fail || wr_fail) && !g_fail_logged) /* v1.005: the condition had been lost (logged every pass) */
    {
        g_fail_logged = 1;
        elog("NOT applied to pid %d: %d without module base, %d read failed, %d write failed (eboot base 0x%llx)", pid, no_base,
             rd_fail, wr_fail, (unsigned long long)base0);
    }
    if (on && mismatch && !g_fail_logged)
    {
        g_fail_logged = 1;
        elog("NOT applied to pid %d: %d patches where the game's bytes are not the expected ones (other version?)", pid, mismatch);
    }
}

/* v1.005: PS Play wrote its tables with an UNPACKED struct (4 bytes of padding before the 64-bit offset: 152-byte
 * records, offset at byte 8) while this reader is packed (144 bytes, offset at byte 4): every offset was read shifted
 * by 32 bits (0xA1B2C3 -> 0xA1B2C300000000), the bytes as zeros and the records after the first out of step - no
 * cheat could ever land. PS Play now writes the packed layout; tables already on the console (old layout) are still
 * read right: the record size comes from the file size. */
static void rd16(const uint8_t *b, uint16_t *v) { memcpy(v, b, 2); }
static void rd64(const uint8_t *b, uint64_t *v) { memcpy(v, b, 8); }
static int parse_record(const uint8_t *r, size_t rec, pct_patch *p)
{
    memset(p, 0, sizeof *p);
    switch (rec)
    {
    case 144: memcpy(p, r, 144); return 1;                                         /* v2 packed (current) */
    case 152: rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 8, &p->offset);  /* v2 unpacked (old PS Play) */
              memcpy(p->on, r + 16, MAX_BYTES); rd16(r + 80, &p->off_len); memcpy(p->off, r + 84, MAX_BYTES); return 1;
    case 76:  rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 4, &p->offset); memcpy(p->on, r + 12, MAX_BYTES); return 1;  /* v1 packed */
    case 80:  rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 8, &p->offset); memcpy(p->on, r + 16, MAX_BYTES); return 1;  /* v1 unpacked */
    default:  return 0;
    }
}
/* read <title>.pct into g_live; returns 1 on change */
static int load_table(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    pct_header h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "PPCT", 4) != 0) { fclose(f); return 0; }
    struct stat fst;
    if (fstat(fileno(f), &fst) != 0 || h.patch_count == 0) { fclose(f); return 0; }
    const size_t rec = (size_t)(fst.st_size - (off_t)sizeof h) / h.patch_count;
    const int layout_ok = (size_t)fst.st_size == sizeof h + rec * h.patch_count &&
                          (h.version >= 2 ? (rec == 144 || rec == 152) : (rec == 76 || rec == 80));
    g_live_n = 0;
    g_fail_logged = 0;
    elog("table %s: %u patches, version %u, %zu-byte records%s", path, h.patch_count, h.version, rec,
         rec == 152 || rec == 80 ? " (old unpacked layout - read with its own offsets)" : "");
    if (!layout_ok) { elog("table %s: unknown layout (size %lld) - nothing loaded", path, (long long)fst.st_size); fclose(f); return 0; }
    for (uint32_t i = 0; i < h.patch_count && g_live_n < MAX_PATCH; i++)
    {
        uint8_t r[160];
        pct_patch p;
        if (fread(r, rec, 1, f) != 1 || !parse_record(r, rec, &p)) break;
        if (p.module != 0xFFFF && p.offset >= 0x100000000ULL) { elog("patch %u: offset 0x%llx is not an eboot offset - skipped", i, (unsigned long long)p.offset); continue; }
        if (p.off_len > MAX_BYTES) p.off_len = MAX_BYTES;
        if (p.len > MAX_BYTES) p.len = MAX_BYTES;
        g_live[g_live_n].p = p;
        g_live[g_live_n].applied = 0;
        g_live_n++;
    }
    fclose(f);
    memcpy(g_cur_title, h.title_id, 16);
    elog("loaded %d patches for %.16s", g_live_n, h.title_id);
    return 1;
}

int main(void)
{
    mkdir("/data/ps_play/cheats", 0777);
    mkdir(ACTIVE_DIR, 0777);
    /* v9.95: one engine only - PS Play sends the payload again after a restart; a second copy would patch the same game */
    int lock = open("/data/ps_play/cheats/engine.lock", O_CREAT | O_RDWR, 0666);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0)
    {
        elog("another cheat engine is already running - this copy exits (pid %d)", getpid());
        return 0;
    }
    /* v1.005: elevate like bckscan - mdbg_copyout/copyin into the GAME's memory are checked against the DEBUGGER authid
     * (and full caps / root), which this engine never set: reads/writes could be refused, so cheats did not stick */
    {
        uint8_t caps[16];
        memset(caps, 0xFF, sizeof caps);
        const int a_rc = kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
        const int c_rc = kernel_set_ucred_caps(getpid(), caps);
        kernel_set_ucred_uid(getpid(), 0);
        elog("elevated: uid=%d authid=0x%llx (authid rc=%d caps rc=%d)", (int)getuid(),
             (unsigned long long)kernel_get_ucred_authid(getpid()), a_rc, c_rc);
    }
    elog("cheat engine started (pid %d, version %d)", getpid(), PP_CHEAT_ENGINE_VERSION);
    notify("PS Play cheat engine\nService started");
    /* v1.005: a service like the others (Payload Hub > Services): a state file while it runs, "quit" in its cmd file
     * stops it - the game's original bytes are restored first */
    /* v1.005: line 2 = the engine's version: PS Play replaces an older resident engine (the lock let an old, broken
     * copy keep running after an update - the new one exited at once) */
    { FILE *sf = fopen("/data/ps_play/cheats/state", "wb"); if (sf) { fprintf(sf, "%d\n%d\n", getpid(), PP_CHEAT_ENGINE_VERSION); fclose(sf); } }
    unlink("/data/ps_play/cheats/cmd");
    int tick = 0;
    for (;;)
    {
        usleep(500000); /* twice a second */
        tick++;
        {
            char cmd[32] = {0};
            FILE *cf = fopen("/data/ps_play/cheats/cmd", "rb");
            if (cf) { size_t r = fread(cmd, 1, sizeof cmd - 1, cf); cmd[r] = 0; fclose(cf); unlink("/data/ps_play/cheats/cmd"); }
            if (strncmp(cmd, "quit", 4) == 0)
            {
                if (g_cur_pid > 0 && g_live_n) { apply_all(g_cur_pid, 0); elog("quit: original bytes restored for %.16s", g_cur_title); }
                elog("quit requested - cheat engine stops");
                unlink("/data/ps_play/cheats/state");
                notify("PS Play cheat engine\nService stopped");
                flock(lock, LOCK_UN);
                close(lock);
                return 0;
            }
        }
        /* v1.005: the game we are patching is still running? A game launched as a big app (0x6017) has a blank/
         * different per-pid title, so pid_is_title() wrongly reported "ended" every pass -> the engine re-found the
         * same pid, re-applied and re-notified every ~10 s (the spam the user saw). Only treat it as ended when the
         * PROCESS is actually gone (kill(pid,0) fails) or a DIFFERENT titled game is now in the foreground. */
        if (g_cur_pid > 0)
        {
            /* v1.005: kill(pid, 0) fails with EPERM for a LIVE process of another user (the game) - that was read as "the
             * game ended", so the engine re-found it every ~10 s, slept 8 s, re-calibrated, re-applied and re-notified */
            const int alive = (kill(g_cur_pid, 0) == 0) || errno == EPERM;
            app_info_t cai; memset(&cai, 0, sizeof cai);
            const int has_title = sceKernelGetAppInfo(g_cur_pid, &cai) == 0 && cai.title_id[0];
            const int other_title = has_title && strncmp(cai.title_id, g_cur_title, 9) != 0;
            if (!alive || other_title)
            {
                elog("game %.16s (pid %d) ended (alive=%d other=%d)", g_cur_title, g_cur_pid, alive, other_title);
                g_cur_pid = 0; g_live_n = 0; g_cur_title[0] = 0; g_cur_mtime = 0; g_calibrated = 0; g_notified = 0;
            }
        }
        if (g_cur_pid > 0) /* a game with tables: follow ITS table only */
        {
            char path[300];
            snprintf(path, sizeof path, "%s/%.16s.pct", ACTIVE_DIR, g_cur_title);
            struct stat st;
            if (stat(path, &st) != 0) /* v9.95: every cheat turned off (the table is removed) -> restore the bytes */
            {
                if (g_live_n) { apply_all(g_cur_pid, 0); elog("all cheats off for %.16s: original bytes restored", g_cur_title); }
                g_live_n = 0; g_cur_mtime = 0;
                continue;
            }
            if (st.st_mtime != g_cur_mtime || g_live_n == 0) /* the table changed: restore, reload, apply */
            {
                apply_all(g_cur_pid, 0);
                if (load_table(path)) { g_cur_mtime = st.st_mtime; g_calibrated = 0; g_notified = 0; apply_all(g_cur_pid, 1); }
            }
            else apply_all(g_cur_pid, 1); /* re-apply what the game rewrote */
            continue;
        }
        if (tick % 6) continue; /* no game yet: look every 3 s, not twice a second (a full pid scan is costly) */
        const int report = tick % 60 == 0; /* v9.96: every 30 s while no game is found: what is there and what runs */
        DIR *d = opendir(ACTIVE_DIR);
        if (!d) { if (report) elog("no folder %s - no cheat turned on yet", ACTIVE_DIR); continue; }
        int tables = 0;
        struct dirent *e;
        while ((e = readdir(d)))
        {
            const char *dot = strrchr(e->d_name, '.');
            if (!dot || strcmp(dot, ".pct") != 0) continue;
            char title[16] = {0};
            strncpy(title, e->d_name, (size_t)(dot - e->d_name) < 15 ? (size_t)(dot - e->d_name) : 15);
            tables++;
            const int pid = find_game_pid(title);
            if (pid < 0) { if (report) elog("table %s: game %s not running", e->d_name, title); continue; }
            char path[300];
            snprintf(path, sizeof path, "%s/%s", ACTIVE_DIR, e->d_name);
            struct stat st;
            if (stat(path, &st) != 0 || !load_table(path)) continue;
            g_cur_pid = pid;
            g_cur_mtime = st.st_mtime;
            memcpy(g_cur_title, title, 16);
            elog("game %.16s found (pid %d)", title, pid);
            g_calibrated = 0;
            sleep(8); /* v1.004: let the game finish loading and relocating before reading its code */
            apply_all(pid, 1);
            break;
        }
        closedir(d);
        if (report)
        {
            if (!tables) elog("no cheat table in %s - turn a cheat on in PS Play", ACTIVE_DIR);
            log_running_titles();
        }
    }
    return 0;
}
