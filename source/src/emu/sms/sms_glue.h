#ifndef SMS_GLUE_H
#define SMS_GLUE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include "libretro.h"

int  sms_glue_init(void);
void sms_glue_shutdown(void);
int  sms_glue_load_game(const char *path);
void sms_glue_run_frame(void);
int  emu_sms_audio_pull(int16_t *dst, int max_frames);

#endif
