/*
 * ppv_daemon.c  — PS Play PiP video background service                v1.0
 *
 * Keeps video PiP visible on top of any running app when PS Play is closed.
 * Uses sceVideoOut with alpha-compositing: pixels outside the PiP window are
 * written as RGBA(0,0,0,0) so the compositor passes the underlying app through.
 *
 * IPC  /data/ps_play/ppv/:
 *   cmd        : "show\n" | "hide\n" | "toggle\n" | "pos X Y W H\n" | "quit\n"
 *   state      : exists while alive (sentinel for PS Play / shellui)
 *   ppv.log    : rolling log
 *
 * Shared memory  /psplay_pip_frame  (POSIX shm):
 *   Written by PS Play (RGBA, pip_w*pip_h).  ppv reads it every frame.
 *   Size = PIP_MAX_W * PIP_MAX_H * 4 bytes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>

/* onion_notify is in libonion_platform; forward-declare here */
extern void onion_notify(int watermark, const char *title, const char *msg);

/* ── constants ── */
#define PPVDIR        "/data/ps_play/ppv"
#define PPV_CMD       PPVDIR "/cmd"
#define PPV_STATE     PPVDIR "/state"
#define PPV_LOG       PPVDIR "/ppv_daemon.log"
#define PPV_SHM       "/psplay_pip_frame"

#define FRAME_W       1920
#define FRAME_H       1080
#define PIP_MAX_W     640
#define PIP_MAX_H     360
#define PIP_DEF_X     1260
#define PIP_DEF_Y     590

/* ── VideoOut minimal ABI ── */
typedef int32_t SceVoHandle;
typedef struct { uint32_t pixFmt,tiling,aspect,w,h,pitch,_p; } SceVoAttr;
typedef struct { int32_t winW,winH,srcW,srcH; float x,y,sx,sy; } SceVoLayout;

extern SceVoHandle sceVideoOutOpen(int32_t user, int32_t bus, int32_t idx, const void*);
extern int32_t sceVideoOutClose(SceVoHandle h);
extern int32_t sceVideoOutSetBufferAttribute(SceVoHandle h, const SceVoAttr *a, uint32_t set);
extern int32_t sceVideoOutRegisterBuffers(SceVoHandle h, uint32_t start, void**addr, uint32_t n, const SceVoAttr *a);
extern int32_t sceVideoOutSubmitFlip(SceVoHandle h, uint32_t buf, uint32_t mode, int64_t arg);
extern int32_t sceVideoOutSetFlipRate(SceVoHandle h, int32_t rate);
extern int32_t sceVideoOutSetAlphaControl(SceVoHandle h, uint32_t mode, float alpha);

/* ── state ── */
static volatile bool   g_run     = true;
static volatile bool   g_visible = false;
static volatile bool   g_paused  = false;
static int             g_x=PIP_DEF_X, g_y=PIP_DEF_Y, g_w=PIP_MAX_W, g_h=PIP_MAX_H;
static uint32_t       *g_fb      = NULL;   /* FRAME_W*FRAME_H RGBA */
static uint32_t       *g_shm     = NULL;   /* shared mem from PS Play */
static SceVoHandle     g_vo      = -1;
static pthread_mutex_t g_mx      = PTHREAD_MUTEX_INITIALIZER;

/* ── logging ── */
static void ppv_log(const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap,fmt); vsnprintf(buf,sizeof buf,fmt,ap); va_end(ap);
    klog_printf("[ppv] %s\n", buf);
    FILE *f=fopen(PPV_LOG,"a"); if(f){fprintf(f,"%s\n",buf);fclose(f);}
}

/* ── shared memory ── */
static void shm_attach(void) {
    int fd = shm_open(PPV_SHM, O_RDONLY, 0666);
    if (fd < 0) { ppv_log("shm_open failed (PS Play not writing yet)"); return; }
    size_t sz = PIP_MAX_W * PIP_MAX_H * 4;
    g_shm = (uint32_t*)mmap(NULL, sz, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (g_shm == MAP_FAILED) { g_shm = NULL; ppv_log("shm mmap failed"); }
    else ppv_log("shared frame attached (%zu bytes)", sz);
}

/* ── blit one PiP frame into the full-screen buffer ── */
static void blit(void) {
    if (!g_fb) return;
    memset(g_fb, 0, FRAME_W * FRAME_H * 4);   /* transparent background */
    if (!g_shm || g_paused) return;
    pthread_mutex_lock(&g_mx);
    /* shm is always PIP_MAX_W*PIP_MAX_H; g_w/g_h may be smaller (pos command).
     * Use PIP_MAX_W as source stride so rows are correctly addressed. */
    for (int r=0; r<g_h && (g_y+r)<FRAME_H; ++r) {
        const uint32_t *src = g_shm + r * PIP_MAX_W;  /* stride = PIP_MAX_W always */
        uint32_t       *dst = g_fb  + (g_y+r)*FRAME_W + g_x;
        int cols = g_w;
        if (g_x < 0)  { src -= g_x; cols += g_x; }
        if (g_x+cols > FRAME_W) cols = FRAME_W - g_x;
        if (cols > 0) memcpy(dst, src, (size_t)(cols*4));
    }
    pthread_mutex_unlock(&g_mx);
}

/* ── VideoOut ── */
static bool vout_init(void) {
    g_vo = sceVideoOutOpen(0/*user_main*/, 0/*main_bus*/, 0, NULL);
    if (g_vo < 0) { ppv_log("sceVideoOutOpen failed %d", g_vo); return false; }

    size_t fb_sz = FRAME_W * FRAME_H * 4;
    g_fb = (uint32_t*)mmap(NULL, fb_sz,
        PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (g_fb == MAP_FAILED) { g_fb=NULL; ppv_log("fb mmap failed"); return false; }
    kernel_mprotect(getpid(), (intptr_t)g_fb, fb_sz, PROT_READ|PROT_WRITE|PROT_EXEC);
    memset(g_fb, 0, fb_sz);

    SceVoAttr attr = { 0x80002200, 0x00000002, 1, FRAME_W, FRAME_H, FRAME_W, 0 };
    sceVideoOutSetBufferAttribute(g_vo, &attr, 0);
    void *bufs[1] = { g_fb };
    int32_t rc = sceVideoOutRegisterBuffers(g_vo, 0, bufs, 1, &attr);
    if (rc < 0) { ppv_log("RegisterBuffers failed %d", rc); return false; }

    sceVideoOutSetAlphaControl(g_vo, 1, 1.0f); /* enable alpha compositing */
    sceVideoOutSetFlipRate(g_vo, 0);            /* 60fps */
    ppv_log("VideoOut ready, handle=%d", g_vo);
    return true;
}

static void vout_flip(void) {
    blit();
    sceVideoOutSubmitFlip(g_vo, 0, 1/*vsync*/, 0);
}

/* ── command thread ── */
static void *cmd_thread(void *_) {
    (void)_;
    char line[256];
    while (g_run) {
        FILE *f = fopen(PPV_CMD, "rb");
        if (!f) { usleep(150000); continue; }
        bool got = fgets(line, sizeof line, f) != NULL;
        fclose(f); unlink(PPV_CMD);
        if (!got) continue;

        if      (!strncmp(line,"show",4))   { g_visible=true;  g_paused=false;
                                               if (!g_shm) shm_attach();
                                               onion_notify(0,"PS Play PiP","PiP attivo"); }
        else if (!strncmp(line,"hide",4))   { g_visible=false; }
        else if (!strncmp(line,"toggle",6)) { g_paused=!g_paused; }
        else if (!strncmp(line,"pos ",4))   {
            sscanf(line+4,"%d %d %d %d",&g_x,&g_y,&g_w,&g_h);
            ppv_log("pos updated: %d %d %d %d",g_x,g_y,g_w,g_h); }
        else if (!strncmp(line,"quit",4))   { g_run=false; g_visible=false; }
    }
    return NULL;
}

/* ── main ── */
int main(void) {
    mkdir(PPVDIR, 0777);
    FILE *st=fopen(PPV_STATE,"wb"); if(st){fputs("1\n",st);fclose(st);}

    ppv_log("=== ppv daemon starting ===");
    onion_notify(0, "PS Play PiP", "avvio daemon PiP");

    uint8_t caps[16]; memset(caps,0xFF,16);
    kernel_set_ucred_caps(getpid(), caps);
    kernel_set_ucred_uid(getpid(), 0);
    ppv_log("elevated uid=%d", (int)getuid());

    if (!vout_init()) {
        onion_notify(0,"PS Play PiP","VideoOut non disponibile su questo firmware");
        ppv_log("vout_init failed");
        unlink(PPV_STATE); return 1;
    }

    pthread_t cmd_thr;
    pthread_create(&cmd_thr, NULL, cmd_thread, NULL);
    pthread_detach(cmd_thr);

    ppv_log("render loop started");
    while (g_run) {
        if (g_visible) {
            static bool did_blank = false; did_blank = false; /* reset for next hide */
            vout_flip();
            usleep(16666); /* ~60fps */
        } else {
            /* Only submit a blank frame when transitioning from visible→hidden.
             * No need to blast 8MB memset at 20Hz while idle. */
            static bool did_blank = false;
            if (!did_blank && g_fb) {
                memset(g_fb, 0, FRAME_W * FRAME_H * 4);
                sceVideoOutSubmitFlip(g_vo, 0, 1, 0);
                did_blank = true;
            }
            usleep(100000);
        }
    }

    if (g_vo>=0) sceVideoOutClose(g_vo);
    if (g_fb) munmap(g_fb, FRAME_W*FRAME_H*4);
    if (g_shm) munmap(g_shm, PIP_MAX_W*PIP_MAX_H*4);
    unlink(PPV_STATE);
    ppv_log("=== ppv daemon stopped ===");
    return 0;
}
