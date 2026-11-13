#include "a78_glue.h"
#include "../emu_core.h"
extern const char *emu_bios_override_dir(void);

extern void a78_retro_init(void);
extern void a78_retro_deinit(void);
extern bool a78_retro_load_game(const struct retro_game_info *info);
extern void a78_retro_unload_game(void);
extern void a78_retro_run(void);
extern void a78_retro_get_system_av_info(struct retro_system_av_info *info);
extern void a78_retro_set_environment(retro_environment_t cb);
extern void a78_retro_set_video_refresh(retro_video_refresh_t cb);
extern void a78_retro_set_audio_sample(retro_audio_sample_t cb);
extern void a78_retro_set_audio_sample_batch(retro_audio_sample_batch_t cb);
extern void a78_retro_set_input_poll(retro_input_poll_t cb);
extern void a78_retro_set_input_state(retro_input_state_t cb);

static char g_a78_bios_path[1024] = "/data/ps_play/bios";
static char g_a78_save_path[1024] = "/data/ps_play/saves/a7800";
static uint32_t g_a78_rate = 48000;

static bool a78_env_cb(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format *fmt = (enum retro_pixel_format *)data;
        /* Accettiamo solo RGB565: i core che preferiscono XRGB8888
         * (fceumm, prosystem) fanno automaticamente fallback a RGB565. */
        return (*fmt == RETRO_PIXEL_FORMAT_RGB565);
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = emu_bios_override_dir() ? emu_bios_override_dir() : g_a78_bios_path;
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = g_a78_save_path;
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
static void a78_video_refresh(const void *data, unsigned width,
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
#define A78_RING_FRAMES 8192
static int16_t  g_a78_ring[A78_RING_FRAMES * 2];
static uint32_t g_a78_rw, g_a78_rr, g_a78_rfill;
static uint32_t g_a78_phase;
static int32_t  g_a78_accL, g_a78_accR;
static uint32_t g_a78_accN;
static int16_t  g_a78_lastL, g_a78_lastR;

static void a78_ring_push(int32_t l, int32_t r)
{
    if (l >  32767) l =  32767; else if (l < -32768) l = -32768;
    if (r >  32767) r =  32767; else if (r < -32768) r = -32768;
    g_a78_ring[g_a78_rw * 2]     = (int16_t)l;
    g_a78_ring[g_a78_rw * 2 + 1] = (int16_t)r;
    g_a78_rw = (g_a78_rw + 1) % A78_RING_FRAMES;
    if (g_a78_rfill < A78_RING_FRAMES) g_a78_rfill++;
    else g_a78_rr = (g_a78_rr + 1) % A78_RING_FRAMES;
}

static size_t a78_audio_batch(const int16_t *data, size_t frames)
{
    if (!data || !frames) return frames;
    uint32_t in_rate = g_a78_rate ? g_a78_rate : 48000;
    for (size_t i = 0; i < frames; i++) {
        g_a78_accL += data[i * 2];
        g_a78_accR += data[i * 2 + 1];
        g_a78_accN++;
        g_a78_phase += 48000;
        if (g_a78_phase >= in_rate) {
            g_a78_phase -= in_rate;
            if (g_a78_accN) {
                g_a78_lastL = (int16_t)(g_a78_accL / (int32_t)g_a78_accN);
                g_a78_lastR = (int16_t)(g_a78_accR / (int32_t)g_a78_accN);
                g_a78_accL = g_a78_accR = 0;
                g_a78_accN = 0;
            }
            a78_ring_push(g_a78_lastL, g_a78_lastR);
        }
    }
    return frames;
}

int emu_a78_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;
    if (!dst || max_frames <= 0) return 0;
    while (g_a78_rfill > 0 && n < max_frames) {
        dst[n * 2]     = g_a78_ring[g_a78_rr * 2];
        dst[n * 2 + 1] = g_a78_ring[g_a78_rr * 2 + 1];
        g_a78_rr = (g_a78_rr + 1) % A78_RING_FRAMES;
        g_a78_rfill--;
        n++;
    }
    return n;
}

static void a78_input_poll(void) { }

static int16_t a78_input_state(unsigned port, unsigned device,
                               unsigned index, unsigned id)
{
    (void)device; (void)index;
    return emu_get_input_state(port, 0, 0, id);
}

int a78_glue_init(void)
{
    mkdir("/data/ps_play/saves", 0777);
    mkdir(g_a78_save_path, 0777);
    a78_retro_set_environment(a78_env_cb);
    a78_retro_set_video_refresh(a78_video_refresh);
    a78_retro_set_audio_sample(NULL);
    a78_retro_set_audio_sample_batch(a78_audio_batch);
    a78_retro_set_input_poll(a78_input_poll);
    a78_retro_set_input_state(a78_input_state);
    a78_retro_init();
    return 0;
}

int a78_glue_load_game(const char *path)
{
    if (!path) return -1;
    struct retro_game_info info;
    memset(&info, 0, sizeof(info));
    info.path = path;
    if (!a78_retro_load_game(&info)) return -1;
    struct retro_system_av_info av;
    memset(&av, 0, sizeof(av));
    a78_retro_get_system_av_info(&av);
    int rate = (int)(av.timing.sample_rate + 0.5);
    if (rate < 8000 || rate > 96000) rate = 48000;
    g_a78_rate = (uint32_t)rate;
    return 0;
}

void a78_glue_run_frame(void) { a78_retro_run(); }

void a78_glue_shutdown(void)
{
    a78_retro_unload_game();
    a78_retro_deinit();
}
