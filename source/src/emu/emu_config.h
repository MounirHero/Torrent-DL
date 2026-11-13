#ifndef EMU_CONFIG_H
#define EMU_CONFIG_H
#include <stdint.h>
#include <stdio.h>
#define SAMPLE_RATE     48000
#define SAMPLES_PER_BUF 512
#define GB_APU_RATE     262144
#define MD_FM_RATE      53267
#define MD_PSG_RATE     223721
#define MD_FB_W         320
#define MD_FB_H         224
#define SAVE_DIR        "/data/ps_play/saves/"
#define ROM_DIR         "/data/ps_play/roms/"
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define klog(fmt, ...) printf(fmt, ##__VA_ARGS__)
#endif
