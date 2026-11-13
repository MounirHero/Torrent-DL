#ifndef PSX_GLUE_H
#define PSX_GLUE_H

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>

#include "libretro.h"

extern char g_psx_rom_path[1024];
extern char g_psx_bios_path[1024];
extern char g_psx_save_path[1024];

int  psx_glue_init(void);
void psx_glue_shutdown(void);
int  psx_glue_load_game(const char *path);
void psx_glue_run_frame(void);
int  psx_glue_is_loaded(void);
int  psx_bios_present(void);
const char *psx_last_error(void);

void   psx_video_refresh(const void *data, unsigned width,
                         unsigned height, size_t pitch);
size_t psx_audio_sample_batch(const int16_t *data, size_t frames);
int    emu_psx_audio_pull(int16_t *dst, int max_frames);
void   psx_input_poll(void);
int16_t psx_input_state(unsigned port, unsigned device,
                        unsigned index, unsigned id);

extern uint32_t g_psx_framebuf[1920 * 1080];

#endif
