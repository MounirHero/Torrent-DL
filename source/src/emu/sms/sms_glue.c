#include "sms_glue.h"
#include "../emu_core.h"
extern const char *emu_bios_override_dir(void);

extern void sms_retro_init(void);
extern void sms_retro_deinit(void);
extern bool sms_retro_load_game(const struct retro_game_info *info);
extern void sms_retro_unload_game(void);
extern void sms_retro_run(void);
extern void sms_retro_get_system_av_info(struct retro_system_av_info *info);
extern void sms_retro_set_environment(retro_environment_t cb);
extern void sms_retro_set_video_refresh(retro_video_refresh_t cb);
extern void sms_retro_set_audio_sample(retro_audio_sample_t cb);
extern void sms_retro_set_audio_sample_batch(retro_audio_sample_batch_t cb);
extern void sms_retro_set_input_poll(retro_input_poll_t cb);
extern void sms_retro_set_input_state(retro_input_state_t cb);

static char g_sms_bios_path[1024] = "/data/ps_play/bios";
static char g_sms_save_path[1024] = "/data/ps_play/saves/sms";
static uint32_t g_sms_rate = 48000;

static bool sms_env_cb(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format *fmt = (enum retro_pixel_format *)data;
        /* Accettiamo solo RGB565: i core che preferiscono XRGB8888
         * (fceumm, prosystem) fanno automaticamente fallback a RGB565. */
        return (*fmt == RETRO_PIXEL_FORMAT_RGB565);
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = emu_bios_override_dir() ? emu_bios_override_dir() : g_sms_bios_path;
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = g_sms_save_path;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
        ((struct retro_variable *)data)->value = NULL;
        return false;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    default:
        return false;
    }
}

/* RGB565 del core -> framebuffer PS5 ABGR, scrittura diretta su
 * g_emu_screen con scaling intero centrato (stessa logica del glue PSX). */
static void sms_video_refresh(const void *data, unsigned width,
                               unsigned height, size_t pitch)
{
    if (!data || !width || !height) return;
    const uint16_t *src = (const uint16_t *)data;
    int scale = 1080 / (int)height;
    if ((int)width * scale > 1920) scale = 1920 / (int)width;
    if (scale < 1) scale = 1;
    int draw_w = (int)width * scale, draw_h = (int)height * scale;
    int off_x = (1920 - draw_w) / 2, off_y = (1080 - draw_h) / 2;
    g_emu_fb_w = (int)width;
    g_emu_fb_h = (int)height;
    memset(g_emu_screen, 0, 1920 * 1080 * 4);
    for (unsigned y = 0; y < height; y++) {
        const uint16_t *row = src + y * (pitch / 2);
        int dy = off_y + (int)y * scale;
        if (dy < 0 || dy >= 1080) continue;
        for (unsigned x = 0; x < width; x++) {
            uint16_t p = row[x];
            uint32_t r = (uint32_t)((p >> 11) & 0x1F) << 3;
            uint32_t g = (uint32_t)((p >>  5) & 0x3F) << 2;
            uint32_t b = (uint32_t)( p        & 0x1F) << 3;
            uint32_t px = 0xFF000000u | (b << 16) | (g << 8) | r;
            int dx = off_x + (int)x * scale;
            if (dx < 0 || dx >= 1920) continue;
            for (int sy = 0; sy < scale && dy + sy < 1080; sy++)
                for (int sx = 0; sx < scale && dx + sx < 1920; sx++)
                    g_emu_screen[(dy + sy) * 1920 + dx + sx] = px;
        }
    }
}

/* Ring audio con resampling accumulatore in_rate -> 48000 Hz
 * (pattern identico al glue GB). */
#define SMS_RING_FRAMES 8192
static int16_t  g_sms_ring[SMS_RING_FRAMES * 2];
static uint32_t g_sms_rw, g_sms_rr, g_sms_rfill;
static uint32_t g_sms_phase;
static int32_t  g_sms_accL, g_sms_accR;
static uint32_t g_sms_accN;
static int16_t  g_sms_lastL, g_sms_lastR;

static void sms_ring_push(int32_t l, int32_t r)
{
    if (l >  32767) l =  32767; else if (l < -32768) l = -32768;
    if (r >  32767) r =  32767; else if (r < -32768) r = -32768;
    g_sms_ring[g_sms_rw * 2]     = (int16_t)l;
    g_sms_ring[g_sms_rw * 2 + 1] = (int16_t)r;
    g_sms_rw = (g_sms_rw + 1) % SMS_RING_FRAMES;
    if (g_sms_rfill < SMS_RING_FRAMES) g_sms_rfill++;
    else g_sms_rr = (g_sms_rr + 1) % SMS_RING_FRAMES;
}

static size_t sms_audio_batch(const int16_t *data, size_t frames)
{
    if (!data || !frames) return frames;
    uint32_t in_rate = g_sms_rate ? g_sms_rate : 48000;
    for (size_t i = 0; i < frames; i++) {
        g_sms_accL += data[i * 2];
        g_sms_accR += data[i * 2 + 1];
        g_sms_accN++;
        g_sms_phase += 48000;
        if (g_sms_phase >= in_rate) {
            g_sms_phase -= in_rate;
            if (g_sms_accN) {
                g_sms_lastL = (int16_t)(g_sms_accL / (int32_t)g_sms_accN);
                g_sms_lastR = (int16_t)(g_sms_accR / (int32_t)g_sms_accN);
                g_sms_accL = g_sms_accR = 0;
                g_sms_accN = 0;
            }
            sms_ring_push(g_sms_lastL, g_sms_lastR);
        }
    }
    return frames;
}

int emu_sms_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;
    if (!dst || max_frames <= 0) return 0;
    while (g_sms_rfill > 0 && n < max_frames) {
        dst[n * 2]     = g_sms_ring[g_sms_rr * 2];
        dst[n * 2 + 1] = g_sms_ring[g_sms_rr * 2 + 1];
        g_sms_rr = (g_sms_rr + 1) % SMS_RING_FRAMES;
        g_sms_rfill--;
        n++;
    }
    return n;
}

static void sms_input_poll(void) { }

static int16_t sms_input_state(unsigned port, unsigned device,
                               unsigned index, unsigned id)
{
    (void)device; (void)index;
    return emu_get_input_state(port, 0, 0, id);
}

int sms_glue_init(void)
{
    mkdir("/data/ps_play/saves", 0777);
    mkdir(g_sms_save_path, 0777);
    sms_retro_set_environment(sms_env_cb);
    sms_retro_set_video_refresh(sms_video_refresh);
    sms_retro_set_audio_sample(NULL);
    sms_retro_set_audio_sample_batch(sms_audio_batch);
    sms_retro_set_input_poll(sms_input_poll);
    sms_retro_set_input_state(sms_input_state);
    sms_retro_init();
    return 0;
}

int sms_glue_load_game(const char *path)
{
    if (!path) return -1;
    struct retro_game_info info;
    memset(&info, 0, sizeof(info));
    info.path = path;
    if (!sms_retro_load_game(&info)) return -1;
    struct retro_system_av_info av;
    memset(&av, 0, sizeof(av));
    sms_retro_get_system_av_info(&av);
    int rate = (int)(av.timing.sample_rate + 0.5);
    if (rate < 8000 || rate > 96000) rate = 48000;
    g_sms_rate = (uint32_t)rate;
    return 0;
}

void sms_glue_run_frame(void) { sms_retro_run(); }

void sms_glue_shutdown(void)
{
    sms_retro_unload_game();
    sms_retro_deinit();
}
