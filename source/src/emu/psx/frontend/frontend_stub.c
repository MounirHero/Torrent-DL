/* frontend_stub.c - Stub minimale per PS5 build */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "../libpcsxcore/psxcommon.h"
#include "main.h"
#include "menu.h"
#include "plugin.h"
#include "plugin_lib.h"

/* Variabili da main.h */
int ready_to_go = 0;
int g_emu_want_quit = 0;
int g_emu_resetting = 0;
char hud_msg[64] = {0};
int hud_new_msg = 0;
unsigned long gpuDisp = 0;
char cfgfile_basename[MAXPATHLEN] = {0};
int state_slot = 0;

/* Logging */
void SysPrintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}
void SysDLog(const char *fmt, ...) { }
void LogErr(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}
void LogWarn(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}

/* Core init */
int emu_core_preinit(void) { return 0; }
int pcsx_fe_core_init(void) { return 0; }
void emu_core_ask_exit(void) { g_emu_want_quit = 1; }
void emu_set_default_config(void) { }
void emu_on_new_cd(int show_hud_msg) { (void)show_hud_msg; }
void emu_make_path(char *buf, size_t size, const char *dir, const char *fname) {
    snprintf(buf, size, "%s%s", dir, fname);
}
void emu_make_data_path(char *buff, const char *end, int size) {
    (void)buff; (void)end; (void)size;
}
int get_state_filename(char *buf, int size, int i) {
    return snprintf(buf, size, "state%02d", i);
}
int emu_check_state(int slot) { (void)slot; return 0; }
int emu_save_state(int slot) { (void)slot; return 0; }
int emu_load_state(int slot) { (void)slot; return 0; }

/* CD */
void set_cd_image(const char *fname) { (void)fname; }

/* Menu */
void menu(void) { }
void menu_init(void) { }
void menu_finish(void) { }
void menu_loop(void) { }
int show_menu(int id) { (void)id; return 0; }

/* Frame limiter */
void pl_frame_limit(void) { }
void pl_timing_prepare(int is_pal) { (void)is_pal; }

/* Plugin */
void plugin_call_rearmed_cbs(void) { }

/* Audio frontend */
void snd_init(void) { }
void snd_finish(void) { }
void snd_feed(void) { }
int snd_busy(void) { return 0; }

/* Video frontend */
void vout_open(void) { }
void vout_close(void) { }
void vout_flip(void) { }
void vout_set_mode(int w, int h, int bpp) { (void)w; (void)h; (void)bpp; }
void set_vout_fb(void *fb, int w, int h, int bpp) {
    (void)fb; (void)w; (void)h; (void)bpp;
}
void set_bgr_to_fb_func(int isrgb565) { (void)isrgb565; }
void bgr_to_fb(void *dst, const void *src, int w, int h) {
    (void)dst; (void)src; (void)w; (void)h;
}
void bgr_to_fb_empty(void *dst, int w, int h) {
    (void)dst; (void)w; (void)h;
}

/* Input */
void plat_trigger_vibrate(int pad, int low, int high) {
    (void)pad; (void)low; (void)high;
}
void dfinput_activate(void) { }

/* SPU */
void out_register_libretro(void (*cb)(int16_t *data, size_t frames)) {
    (void)cb;
}

/* Memory */
void *psxMap(unsigned long addr, size_t size) {
    (void)addr;
    return malloc(size);
}
void psxUnmap(void *addr, size_t size) {
    (void)size;
    free(addr);
}

/* Core options stub */
void libretro_set_core_options(void (*cb)(unsigned cmd, void *data), bool *cats) {
    (void)cb; (void)cats;
}
