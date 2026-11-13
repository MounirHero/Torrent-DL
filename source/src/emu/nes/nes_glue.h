#ifndef NES_GLUE_H
#define NES_GLUE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include "libretro.h"

int  nes_glue_init(void);
void nes_glue_shutdown(void);
int  nes_glue_load_game(const char *path);
void nes_glue_run_frame(void);
int  emu_nes_audio_pull(int16_t *dst, int max_frames);

#endif
