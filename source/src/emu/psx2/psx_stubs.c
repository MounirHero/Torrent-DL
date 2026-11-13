#include <stdint.h>
#include <stddef.h>

/* ============================================================
 * STUBS per simboli mancanti del core PCSX-ReARMed
 * ============================================================ */

/* --- cdrcimg (CD-ROM audio) --- */
    

/* --- plugin system --- */
void ClosePlugins(void) { }
void OpenPlugins(void) { }
void SysReset(void) { }
void SysClose(void) { }

/* --- pad --- */
void padChanged(void) { }
void padToggleAnalog(unsigned int index) { (void)index; }

/* --- libcrypt --- */
void check_unsatisfied_libcrypt(void) { }

/* --- gpu --- */
void gpu_state_change(int state) { (void)state; }

/* --- color conversion (gpulib) ---
 * v101.109: implementazioni REALI (port C semplice di frontend/cspace.c
 * upstream). Prima erano stub vuoti: vout_flip blitta OGNI scanline tramite
 * pl_rearmed_cbs.cspace_blit -> il framebuffer non veniva mai scritto ->
 * schermo nero perenne nel core PS1, anche con BIOS corretto. */
static inline uint16_t pp_bgr555_to_rgb565_one(uint16_t p)
{
    return (uint16_t)(((p & 0x001f) << 11) | ((p & 0x03e0) << 1) | ((p & 0x7c00) >> 10));
}
static inline uint16_t pp_bgr888_to_rgb565_one(const uint8_t *s)
{
    return (uint16_t)(((s[0] & 0xf8) << 8) | ((s[1] & 0xfc) << 3) | (s[2] >> 3));
}
static inline uint32_t pp_bgr555_to_xrgb8888_one(uint16_t p)
{
    uint32_t t = (((uint32_t)p << 19) | ((uint32_t)p >> 7)) & 0xf800f8u;
    t |= ((uint32_t)p << 6) & 0xf800u;
    t |= (t >> 5) & 0x070707u;
    return t | 0xFF000000u;
}
static inline uint32_t pp_bgr888_to_xrgb8888_one(const uint8_t *s)
{
    return 0xFF000000u | ((uint32_t)s[0] << 16) | ((uint32_t)s[1] << 8) | s[2];
}

void bgr555_to_rgb565(void *dst, const void *src, int pixels) {
    const uint16_t *s = (const uint16_t *)src; uint16_t *d = (uint16_t *)dst;
    for (int i = 0; i < pixels; i++) d[i] = pp_bgr555_to_rgb565_one(s[i]);
}
void bgr888_to_rgb565(void *dst, const void *src, int pixels) {
    const uint8_t *s = (const uint8_t *)src; uint16_t *d = (uint16_t *)dst;
    for (int i = 0; i < pixels; i++, s += 3) d[i] = pp_bgr888_to_rgb565_one(s);
}
void bgr555_to_xrgb8888(void *dst, const void *src, int pixels) {
    const uint16_t *s = (const uint16_t *)src; uint32_t *d = (uint32_t *)dst;
    for (int i = 0; i < pixels; i++) d[i] = pp_bgr555_to_xrgb8888_one(s[i]);
}
void bgr888_to_xrgb8888(void *dst, const void *src, int pixels) {
    const uint8_t *s = (const uint8_t *)src; uint32_t *d = (uint32_t *)dst;
    for (int i = 0; i < pixels; i++, s += 3) d[i] = pp_bgr888_to_xrgb8888_one(s);
}
/* downscale 640 -> 320: prende 1 pixel ogni 2 (come upstream) */
void bgr555_to_rgb565_640_to_320(void *dst, const void *src, int dpixels) {
    const uint16_t *s = (const uint16_t *)src; uint16_t *d = (uint16_t *)dst;
    for (int i = 0; i < dpixels; i++) d[i] = pp_bgr555_to_rgb565_one(s[i * 2]);
}
void bgr888_to_rgb565_640_to_320(void *dst, const void *src, int dpixels) {
    const uint8_t *s = (const uint8_t *)src; uint16_t *d = (uint16_t *)dst;
    for (int i = 0; i < dpixels; i++) d[i] = pp_bgr888_to_rgb565_one(s + (size_t)i * 2 * 3);
}
void bgr555_to_xrgb8888_640_to_320(void *dst, const void *src, int dpixels) {
    const uint16_t *s = (const uint16_t *)src; uint32_t *d = (uint32_t *)dst;
    for (int i = 0; i < dpixels; i++) d[i] = pp_bgr555_to_xrgb8888_one(s[i * 2]);
}
void bgr888_to_xrgb8888_640_to_320(void *dst, const void *src, int dpixels) {
    const uint8_t *s = (const uint8_t *)src; uint32_t *d = (uint32_t *)dst;
    for (int i = 0; i < dpixels; i++) d[i] = pp_bgr888_to_xrgb8888_one(s + (size_t)i * 2 * 3);
}
/* downscale 512 -> 320: pattern 8 -> 5 (come upstream) */
void bgr555_to_rgb565_512_to_320(void *dst, const void *src, int dpixels) {
    const uint16_t *s = (const uint16_t *)src; uint16_t *d = (uint16_t *)dst;
    while (dpixels >= 5) {
        d[0] = pp_bgr555_to_rgb565_one(s[0]);
        d[1] = pp_bgr555_to_rgb565_one(s[2]);
        d[2] = pp_bgr555_to_rgb565_one(s[4]);
        d[3] = pp_bgr555_to_rgb565_one(s[5]);
        d[4] = pp_bgr555_to_rgb565_one(s[7]);
        s += 8; d += 5; dpixels -= 5;
    }
}
void bgr888_to_rgb565_512_to_320(void *dst, const void *src, int dpixels) {
    const uint8_t *s = (const uint8_t *)src; uint16_t *d = (uint16_t *)dst;
    while (dpixels >= 5) {
        d[0] = pp_bgr888_to_rgb565_one(s + 0 * 3);
        d[1] = pp_bgr888_to_rgb565_one(s + 2 * 3);
        d[2] = pp_bgr888_to_rgb565_one(s + 4 * 3);
        d[3] = pp_bgr888_to_rgb565_one(s + 5 * 3);
        d[4] = pp_bgr888_to_rgb565_one(s + 7 * 3);
        s += 8 * 3; d += 5; dpixels -= 5;
    }
}
void bgr555_to_xrgb8888_512_to_320(void *dst, const void *src, int dpixels) {
    const uint16_t *s = (const uint16_t *)src; uint32_t *d = (uint32_t *)dst;
    while (dpixels >= 5) {
        d[0] = pp_bgr555_to_xrgb8888_one(s[0]);
        d[1] = pp_bgr555_to_xrgb8888_one(s[2]);
        d[2] = pp_bgr555_to_xrgb8888_one(s[4]);
        d[3] = pp_bgr555_to_xrgb8888_one(s[5]);
        d[4] = pp_bgr555_to_xrgb8888_one(s[7]);
        s += 8; d += 5; dpixels -= 5;
    }
}
void bgr888_to_xrgb8888_512_to_320(void *dst, const void *src, int dpixels) {
    const uint8_t *s = (const uint8_t *)src; uint32_t *d = (uint32_t *)dst;
    while (dpixels >= 5) {
        d[0] = pp_bgr888_to_xrgb8888_one(s + 0 * 3);
        d[1] = pp_bgr888_to_xrgb8888_one(s + 2 * 3);
        d[2] = pp_bgr888_to_xrgb8888_one(s + 4 * 3);
        d[3] = pp_bgr888_to_xrgb8888_one(s + 5 * 3);
        d[4] = pp_bgr888_to_xrgb8888_one(s + 7 * 3);
        s += 8 * 3; d += 5; dpixels -= 5;
    }
}

/* --- dfsound --- */
void SetupSound(void) { }
int16_t *out_current = NULL;

/* --- gpulib color conversion: implementazioni reali sopra (v101.109) --- */

/* --- pad stubs --- */
void PAD1_poll(void) { }
void PAD2_poll(void) { }
void PAD1_startPoll(void) { }
void PAD2_startPoll(void) { }
void padReset(void) { }

/* --- gte --- */
void gteDispatch(void) { }

/* --- irq --- */
void irq_test(void) { }

/* --- sys --- */
void SysMessage(const char *fmt, ...) { (void)fmt; }

/* --- gte coprocessor --- */
void MFC2(void) { }
void MTC2(void) { }
void CTC2(void) { }
void gteCheckStall(void) { }

/* --- dynarec --- */
void ndrc_freeze(void) { }

/* v101.120: build lightrec — new_dynarec non compilato, ma database.c
 * legge/scrive ndrc_g.hacks_pergame: storage stub (i flag ndrc sono
 * semplicemente ignorati dal dynarec lightrec). */
#include "libpcsxcore/new_dynarec/new_dynarec.h"
struct ndrc_globals ndrc_g;

/* --- cdrom hacks --- */
void Apply_Hacks_Cdrom(void) { }

/* --- pad freeze --- */
void padFreeze(void) { }

/* --- events --- */
void schedule_timeslice(void) { }

/* --- sys library --- */
void SysCloseLibrary(void) { }
void SysLibError(void) { }
void SysLoadLibrary(void) { }
void SysLoadSym(void) { }

/* --- cdra init --- */
void events_restore(void) { }
void DIVIDE(void) { }
