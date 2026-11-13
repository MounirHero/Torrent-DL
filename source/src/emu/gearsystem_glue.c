/* v1.005: Gearsystem glue - Master System, Game Gear and SG-1000 (Gearsystem by Ignacio Sanchez, GPL-3.0-or-later).
 * Derived from PS Play's generic libretro glue (gpgx_glue.c). The core is built with its own libretro frontend
 * (platforms/libretro/libretro.cpp) with every retro_* renamed gs_retro_* and all its other symbols made local (see
 * tools/build.sh), so its C++ classes and miniz cannot clash with SMS Plus or the app.
 * Same frame/audio/input contract as the other glues: RGB565 -> g_emu_screen (integer scale, centred), audio resampled
 * to 48 kHz into a ring read by emu_gs_audio_pull(), buttons from emu_get_input_state(). Cartridge save RAM:
 * /data/ps_play/saves/<rom>.srm, loaded with the game, written every minute when it changed and when the game closes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "libretro.h"
#include "emu_core.h"
extern const char *emu_bios_override_dir(void);
extern void pp_log_write(const char *, const char *, const char *, ...);
extern void gs_retro_init(void);
extern void gs_retro_deinit(void);
extern bool gs_retro_load_game(const struct retro_game_info *info);
extern void gs_retro_unload_game(void);
extern void gs_retro_run(void);
extern void gs_retro_get_system_av_info(struct retro_system_av_info *info);
extern void gs_retro_get_system_info(struct retro_system_info *info);
extern void gs_retro_set_environment(retro_environment_t cb);
extern void gs_retro_set_video_refresh(retro_video_refresh_t cb);
extern void gs_retro_set_audio_sample(retro_audio_sample_t cb);
extern void gs_retro_set_audio_sample_batch(retro_audio_sample_batch_t cb);
extern void gs_retro_set_input_poll(retro_input_poll_t cb);
extern void gs_retro_set_input_state(retro_input_state_t cb);
extern void *gs_retro_get_memory_data(unsigned id);
extern size_t gs_retro_get_memory_size(unsigned id);

static char g_gp_bios[256] = "/data/ps_play/bios";
static char g_gp_saves[256] = "/data/ps_play/saves";
static uint32_t g_gp_rate = 44100;
static int g_gp_loaded = 0;
static char g_gp_srm[600];
static unsigned char *g_gp_srm_copy = NULL;
static size_t g_gp_srm_size = 0;
static unsigned g_gp_frames = 0;
static void *g_gp_rom = NULL;   /* v1.005: the game in memory when the core does not want a path (need_fullpath false) */

static bool gp_env(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = emu_bios_override_dir() ? emu_bios_override_dir() : g_gp_bios;
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = g_gp_saves;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
        ((struct retro_variable *)data)->value = NULL; /* every option at its default */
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

static void gp_video(const void *data, unsigned width, unsigned height, size_t pitch)
{
    if (!data || !width || !height) return; /* dupe: keep the last picture */
    const uint16_t *src = (const uint16_t *)data;
    int scale = 1080 / (int)height;
    if ((int)width * scale > 1920) scale = 1920 / (int)width;
    if (scale < 1) scale = 1;
    const int dw = (int)width * scale, dh = (int)height * scale;
    const int ox = (1920 - dw) / 2, oy = (1080 - dh) / 2;
    if (g_emu_fb_w != (int)width || g_emu_fb_h != (int)height) memset(g_emu_screen, 0, 1920 * 1080 * 4); /* size changed: clear the borders */
    g_emu_fb_w = (int)width;
    g_emu_fb_h = (int)height;
    for (unsigned y = 0; y < height; y++) {
        const uint16_t *row = src + y * (pitch / 2);
        uint32_t *dst0 = g_emu_screen + (size_t)(oy + (int)y * scale) * 1920 + ox;
        for (unsigned x = 0; x < width; x++) {
            const uint16_t p = row[x];
            const uint32_t r = (uint32_t)((p >> 11) & 0x1F) << 3, g = (uint32_t)((p >> 5) & 0x3F) << 2, b = (uint32_t)(p & 0x1F) << 3;
            const uint32_t px = 0xFF000000u | (b << 16) | (g << 8) | r;
            for (int sx = 0; sx < scale; sx++) dst0[x * scale + sx] = px;
        }
        for (int sy = 1; sy < scale; sy++) memcpy(dst0 + (size_t)sy * 1920, dst0, (size_t)dw * 4);
    }
}

#define GP_RING 8192
static int16_t g_gp_ring[GP_RING * 2];
static uint32_t g_gp_rw, g_gp_rr, g_gp_fill, g_gp_phase, g_gp_n;
static int32_t g_gp_al, g_gp_ar;
static int16_t g_gp_ll, g_gp_lr;
static void gp_push(int16_t l, int16_t r)
{
    g_gp_ring[g_gp_rw * 2] = l;
    g_gp_ring[g_gp_rw * 2 + 1] = r;
    g_gp_rw = (g_gp_rw + 1) % GP_RING;
    if (g_gp_fill < GP_RING) g_gp_fill++;
    else g_gp_rr = (g_gp_rr + 1) % GP_RING;
}
static size_t gp_audio(const int16_t *data, size_t frames)
{
    if (!data) return frames;
    const uint32_t in = g_gp_rate ? g_gp_rate : 48000;
    for (size_t i = 0; i < frames; i++) {
        g_gp_al += data[i * 2];
        g_gp_ar += data[i * 2 + 1];
        g_gp_n++;
        g_gp_phase += 48000;
        if (g_gp_phase >= in) {
            g_gp_phase -= in;
            if (g_gp_n) { g_gp_ll = (int16_t)(g_gp_al / (int32_t)g_gp_n); g_gp_lr = (int16_t)(g_gp_ar / (int32_t)g_gp_n); g_gp_al = g_gp_ar = 0; g_gp_n = 0; }
            gp_push(g_gp_ll, g_gp_lr);
        }
    }
    return frames;
}
int emu_gs_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;
    if (!dst || max_frames <= 0) return 0;
    while (g_gp_fill > 0 && n < max_frames) {
        dst[n * 2] = g_gp_ring[g_gp_rr * 2];
        dst[n * 2 + 1] = g_gp_ring[g_gp_rr * 2 + 1];
        g_gp_rr = (g_gp_rr + 1) % GP_RING;
        g_gp_fill--;
        n++;
    }
    return n;
}
static void gp_poll(void) { }
static int16_t gp_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)device; (void)index;
    return emu_get_input_state(port, 0, 0, id);
}

/* cartridge save RAM */
static void gp_srm_write(int force)
{
    void *mem = gs_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t sz = gs_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!mem || !sz || !g_gp_srm[0]) return;
    if (!force && g_gp_srm_copy && g_gp_srm_size == sz && memcmp(g_gp_srm_copy, mem, sz) == 0) return;
    FILE *f = fopen(g_gp_srm, "wb");
    if (!f) { pp_log_write("emulatori", __func__, "Gearsystem: salvataggio non scrivibile %s", g_gp_srm); return; }
    fwrite(mem, 1, sz, f);
    fclose(f);
    unsigned char *c = (unsigned char *)realloc(g_gp_srm_copy, sz);
    if (c) { memcpy(c, mem, sz); g_gp_srm_copy = c; g_gp_srm_size = sz; }
    pp_log_write("emulatori", __func__, "Gearsystem: salvataggio scritto %s (%u B)", g_gp_srm, (unsigned)sz);
}
static void gp_srm_read(void)
{
    void *mem = gs_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t sz = gs_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!mem || !sz) return;
    FILE *f = fopen(g_gp_srm, "rb");
    if (f) {
        const size_t got = fread(mem, 1, sz, f);
        fclose(f);
        pp_log_write("emulatori", __func__, "Gearsystem: salvataggio letto %s (%u B)", g_gp_srm, (unsigned)got);
    }
    unsigned char *c = (unsigned char *)realloc(g_gp_srm_copy, sz);
    if (c) { memcpy(c, mem, sz); g_gp_srm_copy = c; g_gp_srm_size = sz; }
}

int gs_glue_init(void)
{
    mkdir("/data/ps_play/saves", 0777);
    g_gp_rw = g_gp_rr = g_gp_fill = g_gp_phase = g_gp_n = 0;
    g_gp_al = g_gp_ar = 0;
    g_gp_loaded = 0;
    gs_retro_set_environment(gp_env);
    gs_retro_set_video_refresh(gp_video);
    gs_retro_set_audio_sample(NULL);
    gs_retro_set_audio_sample_batch(gp_audio);
    gs_retro_set_input_poll(gp_poll);
    gs_retro_set_input_state(gp_input);
    gs_retro_init();
    return 0;
}
int gs_glue_load_game(const char *path)
{
    if (!path) return -1;
    struct retro_game_info info;
    memset(&info, 0, sizeof(info));
    info.path = path;
    struct retro_system_info si;
    memset(&si, 0, sizeof(si));
    gs_retro_get_system_info(&si);
    free(g_gp_rom); g_gp_rom = NULL;
    if (!si.need_fullpath) {   /* libretro: the core expects data + size, valid until the game is unloaded */
        FILE *f = fopen(path, "rb");
        if (!f) { pp_log_write("emulatori", __func__, "Gearsystem: cannot open %s", path); return -1; }
        fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n <= 0 || n > (64L << 20) || !(g_gp_rom = malloc((size_t)n)) || fread(g_gp_rom, 1, (size_t)n, f) != (size_t)n) {
            fclose(f); free(g_gp_rom); g_gp_rom = NULL;
            pp_log_write("emulatori", __func__, "Gearsystem: cannot read %s", path); return -1;
        }
        fclose(f);
        info.data = g_gp_rom; info.size = (size_t)n;
    }
    if (!gs_retro_load_game(&info)) {
        free(g_gp_rom); g_gp_rom = NULL;
        pp_log_write("emulatori", __func__, "Gearsystem: il gioco non si carica: %s", path);
        return -1;
    }
    struct retro_system_av_info av;
    memset(&av, 0, sizeof(av));
    gs_retro_get_system_av_info(&av);
    const int rate = (int)(av.timing.sample_rate + 0.5);
    g_gp_rate = (rate >= 8000 && rate <= 4194304) ? (uint32_t)rate : 44100;   /* v1.005: any core rate, resampled to 48 kHz */
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(g_gp_srm, sizeof(g_gp_srm), "%s/%s", g_gp_saves, base);
    char *dot = strrchr(g_gp_srm + strlen(g_gp_saves) + 1, '.');
    if (dot) *dot = 0;
    strncat(g_gp_srm, ".srm", sizeof(g_gp_srm) - strlen(g_gp_srm) - 1);
    gp_srm_read();
    g_gp_loaded = 1;
    g_gp_frames = 0;
    pp_log_write("emulatori", __func__, "Gearsystem: %s caricato, audio %u Hz, %.2f fps", base, g_gp_rate, av.timing.fps);
    return 0;
}
int gs_glue_is_loaded(void) { return g_gp_loaded; }
void gs_glue_run_frame(void)
{
    if (!g_gp_loaded) return;
    gs_retro_run();
    if (++g_gp_frames % 3600 == 0) gp_srm_write(0); /* about once a minute, only when it changed */
}
void gs_glue_shutdown(void)
{
    if (g_gp_loaded) { gp_srm_write(0); gs_retro_unload_game(); }
    g_gp_loaded = 0;
    gs_retro_deinit();
    free(g_gp_rom); g_gp_rom = NULL;
    free(g_gp_srm_copy);
    g_gp_srm_copy = NULL;
    g_gp_srm_size = 0;
}
