/*
 * psvr2_probe.elf — PSVR2 enabler for PS5 4.00 (InsideMatrixDev, 2026)
 *
 * PHASE 1: hardware probe and environment report.
 * Send with elfldr; result arrives as a system notification.
 *
 * Build: see Makefile
 */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <sys/types.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/payload.h>

/* ---------- sysent layout (FreeBSD, same on PS5) ----------
   struct sysent { int sy_narg; sy_call_t *sy_call; au_event_t; ... };
   entry size = 0x20 (32 bytes), sy_call is at offset 8.                    */
#define SYSENT_ENTRY_SZ  0x20
#define SYSENT_CALL_OFF  0x08

/* ---------- 4.00 kernel data-base-relative offsets ----------
   From prosper0gdb/offsets/4_00.h (MATRIX HEN):
     DEF(sysents, 0x1709c0)   ← the PS5 (Prospero) native sysent table     */
#define OFF_SYSENTS_400  0x1709c0UL

/* ---------- USB device enumeration ----------
   PS5 exposes USB info through sysctl hw.usb.controller (FreeBSD stack).
   PSVR2 uses USB-C DP Alt Mode; vendor 0x054C (Sony), PID depends on mode. */
#define PSVR2_VID  0x054C
/* Known PSVR2 PIDs (from public USB descriptors):
     0x0CE6  DualSense (not PSVR2 — same VID)
     0x0CF1  PSVR2 setup / link-training mode
     0x0CF2  PSVR2 streaming mode                                           */
#define PSVR2_PID_SETUP  0x0CF1
#define PSVR2_PID_STREAM 0x0CF2

/* ---------- sceKernelSendNotificationRequest (sysmodule, no auth needed) */
typedef struct {
    int    unk0;       /* 0  */
    pid_t  targetpid;  /* 4  — -1 = any / system */
    int    unk8;       /* 8  */
    int    unk12;      /* 12 */
    int    unk16;      /* 16 */
    int    unk20;      /* 20 — 0 = plain notification */
    char   text[0x40]; /* 24 */
    int    unk88;      /* 88 */
    char   img[0x40];  /* 92 */
} notify_t;

int sceKernelSendNotificationRequest(int unk, notify_t *buf, size_t sz, int unk2);

static void notify(const char *msg)
{
    notify_t n;
    memset(&n, 0, sizeof(n));
    n.targetpid = -1;
    snprintf(n.text, sizeof(n.text), "%s", msg);
    sceKernelSendNotificationRequest(0, &n, sizeof(n), 0);
    klog_printf("[psvr2_probe] %s\n", msg);
}

/* ---------- USB enumeration via sysctl ---------- */
static int probe_usb_psvr2(void)
{
    /*
     * hw.usb.device.N.desc gives a line like:
     *   "VID:054C PID:0CF1 addr:2 ..."
     * We iterate N = 0..63 and look for PSVR2 VID/PID.
     */
    int found = 0;
    for (int dev = 0; dev < 64; dev++)
    {
        char mib[64], buf[512];
        size_t sz = sizeof(buf);
        snprintf(mib, sizeof(mib), "hw.usb.device.%d.desc", dev);
        if (sysctlbyname(mib, buf, &sz, NULL, 0) != 0) continue;
        unsigned vid = 0, pid = 0;
        sscanf(buf, "VID:%x PID:%x", &vid, &pid);
        if (vid == PSVR2_VID && (pid == PSVR2_PID_SETUP || pid == PSVR2_PID_STREAM))
        {
            klog_printf("[psvr2_probe] USB: PSVR2 found: dev=%d pid=0x%04x\n", dev, pid);
            klog_printf("[psvr2_probe] USB desc: %.*s\n", (int)sz, buf);
            found = 1;
        }
        /* Also log ALL Sony devices to help identify unknown PIDs */
        if (vid == PSVR2_VID)
            klog_printf("[psvr2_probe] Sony USB dev=%d pid=0x%04x: %.*s\n", dev, pid, (int)sz, buf);
    }
    return found;
}

/* ---------- scan 4.00 sysent for empty / absent HMD entries ---------- */
static void probe_sysent_hmd(void)
{
    /*
     * HMD syscalls land somewhere in the 500–700 range on 6.50.
     * On 4.00 those slots are either absent (SYS_NOSYS / sy_call==nosys)
     * or simply not present.  We read the sysent table and report the
     * first gap we can find, which tells us where we could plant the
     * 6.50 handlers.
     *
     * nosys() is at a known, stable kernel address; look for any entry
     * whose sy_call is in kernel .text but zero narg.
     */
    intptr_t base   = KERNEL_ADDRESS_DATA_BASE;
    intptr_t sysents = base + OFF_SYSENTS_400;
    klog_printf("[psvr2_probe] sysent table @ 0x%016lx\n", (unsigned long)sysents);

    /* Read first entry to detect nosys pointer */
    uint64_t nosys_ptr = kernel_getlong(sysents + SYSENT_CALL_OFF);
    klog_printf("[psvr2_probe] sysent[0].sy_call (nosys) = 0x%016llx\n",
                (unsigned long long)nosys_ptr);

    /* Scan slots 500–700 */
    int gaps = 0;
    for (int i = 500; i <= 700; i++)
    {
        intptr_t entry = sysents + (intptr_t)i * SYSENT_ENTRY_SZ;
        uint64_t call  = kernel_getlong(entry + SYSENT_CALL_OFF);
        int32_t  narg  = (int32_t)kernel_getint(entry);
        if (call == nosys_ptr)
        {
            if (gaps < 20)
                klog_printf("[psvr2_probe] sysent[%d] = nosys (candidate HMD slot)\n", i);
            gaps++;
        }
    }
    klog_printf("[psvr2_probe] %d nosys slots in range 500-700\n", gaps);
}

/* ---------- Try loading the HMD modules (will fail on 4.00) ---------- */
static void probe_hmd_modules(void)
{
    /*
     * sceSysmoduleLoadModuleByNameInternal is available with elevated creds.
     * On 4.00 the modules simply don't exist in /system/common/lib, so
     * we get SCE_SYSMODULE_ERROR_FATAL or ENOENT.  The error code tells
     * us whether the path exists at all (ENOENT) or the load was refused
     * for a different reason.
     *
     * We use sys_dynlib_load_prx as an alternative.
     */
    const char *modules[] = {
        "/system/common/lib/libSceHmd2.sprx",
        "/data/homebrew/psvr2/libSceHmd2.sprx",   /* user-supplied 6.50 copy */
        "/system/common/lib/libSceHmd.sprx",
        "/data/homebrew/psvr2/libSceHmd.sprx",
        NULL
    };
    for (int i = 0; modules[i]; i++)
    {
        if (access(modules[i], F_OK) == 0)
            klog_printf("[psvr2_probe] EXISTS: %s\n", modules[i]);
        else
            klog_printf("[psvr2_probe] MISSING: %s (errno=%d)\n", modules[i], errno);
    }
}

/* ---------- Firmware check ---------- */
static void check_fw(void)
{
    uint32_t fw = kernel_get_fw_version();
    /* FW is encoded as BCD: 0x0400 = 4.00, 0x0650 = 6.50 */
    klog_printf("[psvr2_probe] Firmware: 0x%08x (%d.%02d)\n",
                fw, (fw >> 8) & 0xFF, fw & 0xFF);
    if ((fw >> 8) >= 0x06 && (fw & 0xFF) >= 0x50)
        klog_printf("[psvr2_probe] FW >= 6.50: native PSVR2 support present\n");
    else
        klog_printf("[psvr2_probe] FW < 6.50: PSVR2 enabler required\n");
}

/* ---------- main ---------- */
int main(void)
{
    /* Elevate to get kernel r/w and filesystem access */
    pid_t pid = getpid();
    uint8_t fullcaps[16]; memset(fullcaps, 0xFF, sizeof(fullcaps));
    kernel_set_ucred_authid(pid, 0x4800000000010003ULL);
    kernel_set_ucred_caps(pid,  fullcaps);
    kernel_set_ucred_uid(pid,   0);
    kernel_set_proc_rootdir(pid, kernel_get_root_vnode());
    kernel_set_proc_jaildir(pid, 0);

    notify("PSVR2 Probe: starting — check klog");
    klog_puts("[psvr2_probe] ===== PSVR2 probe started =====");

    check_fw();
    probe_sysent_hmd();

    int hw_found = probe_usb_psvr2();
    probe_hmd_modules();

    klog_puts("[psvr2_probe] ===== probe complete =====");

    if (hw_found)
        notify("PSVR2 Probe: PSVR2 DETECTED — run psvr2_enable.elf");
    else
        notify("PSVR2 Probe: no PSVR2 USB found — connect headset and retry");

    return 0;
}
