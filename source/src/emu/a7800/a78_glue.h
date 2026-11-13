#ifndef A78_GLUE_H
#define A78_GLUE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include "libretro.h"

int  a78_glue_init(void);
void a78_glue_shutdown(void);
int  a78_glue_load_game(const char *path);
void a78_glue_run_frame(void);
int  emu_a78_audio_pull(int16_t *dst, int max_frames);

#endif
