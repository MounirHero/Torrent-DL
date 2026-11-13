/*
 * psvr2_enable.elf — PSVR2 enabler for PS5 4.00 (InsideMatrixDev, 2026)
 *
 * Carica le SPRX di 6.50 (da /data/homebrew/psvr2/), patcha gli slot nosys
 * della sysent table 4.00 con uno stub pulito e tenta sceHmd2Open().
 *
 * Prerequisito: psvr2_probe.elf prima, e le SPRX copiate in /data/homebrew/psvr2/
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <dlfcn.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/payload.h>

#define SYSENT_ENTRY_SZ  0x20
#define SYSENT_CALL_OFF  0x08
#define OFF_SYSENTS_400  0x1709c0UL

typedef struct { int a,b,c,d,e,f; char t[64]; int g; char im[64]; } notify_t;
int sceKernelSendNotificationRequest(int,notify_t*,size_t,int);
static void notify(const char*m){notify_t n;memset(&n,0,sizeof n);n.b=-1;snprintf(n.t,64,"%s",m);sceKernelSendNotificationRequest(0,&n,sizeof n,0);}

/* stub page: patcha slot nosys con "mov eax,19; ret" (ENODEV) */
static uint8_t s_stub[4096] __attribute__((aligned(4096)));
static const uint8_t kStub[] = {0xB8,0x13,0x00,0x00,0x00, 0xC3};

static intptr_t install_stub(void) {
    memcpy(s_stub, kStub, sizeof kStub);
    mprotect(s_stub, sizeof s_stub, PROT_READ|PROT_WRITE|PROT_EXEC);
    return (intptr_t)s_stub;
}

static uint64_t get_nosys(void) {
    return kernel_getlong(KERNEL_ADDRESS_DATA_BASE + OFF_SYSENTS_400 + SYSENT_CALL_OFF);
}

static void patch_nosys_slots(intptr_t stub) {
    uint64_t nosys = get_nosys();
    int n = 0;
    for (int i=500; i<=700; i++) {
        intptr_t e = KERNEL_ADDRESS_DATA_BASE + OFF_SYSENTS_400 + (intptr_t)i*SYSENT_ENTRY_SZ;
        if (kernel_getlong(e+SYSENT_CALL_OFF) == nosys) {
            kernel_setint(e, 0);
            kernel_setlong(e+SYSENT_CALL_OFF, (uint64_t)stub);
            n++;
        }
    }
    klog_printf("[psvr2] patched %d nosys slots (500-700) with ENODEV stub\n", n);
}

/* Scan SPRX text for syscall patterns: B8 [4B nr] 0F 05 */
static void scan_syscalls(void *text, size_t len) {
    const uint8_t *p = (const uint8_t*)text;
    for (size_t i=0; i+7<len; i++) {
        if (p[i]==0xB8 && p[i+5]==0x0F && p[i+6]==0x05) {
            int nr = (int)(p[i+1]|(p[i+2]<<8)|(p[i+3]<<16)|(p[i+4]<<24));
            if (nr>400 && nr<800)
                klog_printf("[psvr2] HMD syscall %d at SPRX+0x%zx\n", nr, i);
        }
    }
}

int main(void) {
    pid_t pid = getpid();
    uint8_t caps[16]; memset(caps,0xFF,sizeof caps);
    kernel_set_ucred_authid(pid, 0x4800000000010003ULL);
    kernel_set_ucred_caps(pid, caps);
    kernel_set_ucred_uid(pid, 0);
    kernel_set_proc_rootdir(pid, kernel_get_root_vnode());
    kernel_set_proc_jaildir(pid, 0);

    notify("PSVR2 Enable: avvio — controlla klog");
    klog_puts("[psvr2] ===== PSVR2 enabler avviato =====");
    klog_printf("[psvr2] FW=0x%08x\n", kernel_get_fw_version());

    /* Verifica SPRX presenti */
    const char *req[] = {
        "/data/homebrew/psvr2/libSceHmd2.sprx",
        "/data/homebrew/psvr2/libSceVrTracker2.sprx", NULL
    };
    for (int i=0; req[i]; i++) {
        if (access(req[i],F_OK)!=0) {
            char msg[128]; snprintf(msg,sizeof msg,"PSVR2: MANCANTE %s",req[i]);
            notify(msg); klog_printf("[psvr2] %s\n",msg); return 1;
        }
    }

    /* Patcha sysent */
    intptr_t stub = install_stub();
    patch_nosys_slots(stub);

    /* Carica libSceHmd2.sprx */
    void *hmd2 = dlopen("/data/homebrew/psvr2/libSceHmd2.sprx", RTLD_NOW|RTLD_GLOBAL);
    if (!hmd2) {
        klog_printf("[psvr2] dlopen libSceHmd2 fallito: %s\n", dlerror());
        notify("PSVR2: caricamento SPRX fallito — vedi klog");
        return 2;
    }
    klog_puts("[psvr2] libSceHmd2.sprx caricata");

    /* Scansiona per syscall HMD */
    intptr_t base = kernel_dynlib_mapbase_addr(pid, 0);
    if (base) {
        uint8_t *buf = malloc(128*1024);
        if (buf) {
            kernel_proc_copyout(pid, base, buf, 128*1024);
            scan_syscalls(buf, 128*1024);
            free(buf);
        }
    }

    /* Carica tracker */
    dlopen("/data/homebrew/psvr2/libSceVrTracker2.sprx", RTLD_NOW|RTLD_GLOBAL);
    klog_puts("[psvr2] libSceVrTracker2 caricata");

    /* Tenta sceHmd2Open */
    typedef int(*fn_t)(void);
    fn_t fn = (fn_t)dlsym(hmd2, "sceHmd2Open");
    if (fn) {
        klog_puts("[psvr2] chiamata sceHmd2Open()...");
        int r = fn();
        klog_printf("[psvr2] sceHmd2Open() = 0x%08x\n", r);
        char msg[80]; snprintf(msg,sizeof msg, r==0 ? "PSVR2: HMD APERTO! Headset risponde" : "PSVR2: sceHmd2Open=0x%08x (kernel stub attivo)", r);
        notify(msg);
    } else {
        notify("PSVR2: sceHmd2Open non trovato nella SPRX");
    }

    klog_puts("[psvr2] ===== enabler completato =====");
    return 0;
}
