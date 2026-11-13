#include "psx_glue.h"
#include "../emu_core.h"
extern const char *emu_bios_override_dir(void);
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>
#include <ctype.h>

extern void retro_init(void);
extern void retro_deinit(void);
extern bool retro_load_game(const struct retro_game_info *info);
extern void retro_unload_game(void);
extern void retro_run(void);
extern void retro_get_system_av_info(struct retro_system_av_info *info);
extern void retro_set_environment(retro_environment_t cb);
extern void retro_set_video_refresh(retro_video_refresh_t cb);
extern void retro_set_audio_sample(retro_audio_sample_t cb);
extern void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb);
extern void retro_set_input_poll(retro_input_poll_t cb);
extern void retro_set_input_state(retro_input_state_t cb);

char g_psx_rom_path[1024]  = "/data/ps_play/roms/psx/game.bin";
char g_psx_bios_path[1024] = "/data/ps_play/bios";
char g_psx_save_path[1024] = "/data/ps_play/saves/psx";

static int  g_psx_loaded = 0;
static char g_psx_last_error[256] = "";

int psx_glue_is_loaded(void) { return g_psx_loaded; }
const char *psx_last_error(void) { return g_psx_last_error; }

/* PCSX-ReARMed cerca il BIOS (scph5500/5501/5502.bin, case-insensitive)
 * nella system directory. Senza BIOS passa in HLE: molti giochi
 * partono comunque, altri danno schermo nero. */
int psx_bios_present(void)
{
    static const char *names[] = {
        "scph5501.bin", "scph5500.bin", "scph5502.bin",
        "psxonpsp660.bin", "scph101.bin", "scph7001.bin", "scph1001.bin",
        "SCPH5501.BIN", "SCPH5500.BIN", "SCPH5502.BIN",
        "SCPH101.BIN", "SCPH7001.BIN", "SCPH1001.BIN",
        "SCPH5501.bin", "SCPH5500.bin", "SCPH5502.bin", NULL
    };
    for (int i = 0; names[i]; i++) {
        char p[1200];
        snprintf(p, sizeof(p), "%s/%s", g_psx_bios_path, names[i]);
        struct stat st;
        if (stat(p, &st) == 0 && st.st_size == 524288) return 1;
    }
    {
        DIR *d = opendir(g_psx_bios_path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                const char *dot = strrchr(de->d_name, '.');
                if (!dot || strcasecmp(dot, ".bin") != 0) continue;
                {
                    char low[256]; size_t li;
                    for (li = 0; de->d_name[li] && li < sizeof(low)-1; li++)
                        low[li] = (char)tolower((unsigned char)de->d_name[li]);
                    low[li] = 0;
                    if (!strstr(low, "scph")) continue;
                }
                char p[1200];
                snprintf(p, sizeof(p), "%s/%s", g_psx_bios_path, de->d_name);
                struct stat st;
                if (stat(p, &st) == 0 && st.st_size == 524288) { closedir(d); return 1; }
            }
            closedir(d);
        }
    }
    return 0;
}

uint32_t g_psx_framebuf[1920 * 1080];

static bool ps5_environment_cb(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format *fmt = (enum retro_pixel_format *)data;
        *fmt = RETRO_PIXEL_FORMAT_RGB565;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: {
        const char **dir = (const char **)data;
        *dir = emu_bios_override_dir() ? emu_bios_override_dir() : g_psx_bios_path;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: {
        const char **dir = (const char **)data;
        *dir = g_psx_save_path;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *var = (struct retro_variable *)data;
        if (!var->key) return false;
        if (!strcmp(var->key, "pcsx_rearmed_bios"))
            var->value = "auto";
        else if (!strcmp(var->key, "pcsx_rearmed_region"))
            var->value = "auto";
        else if (!strcmp(var->key, "pcsx_rearmed_drc"))
            var->value = "enabled";   /* v101.120: lightrec dynarec ON */
        else if (!strcmp(var->key, "pcsx_rearmed_frameskip_type"))
            var->value = "disabled";
        else if (!strcmp(var->key, "pcsx_rearmed_multitap"))
            var->value = "disabled";
        else if (!strcmp(var->key, "pcsx_rearmed_vibration"))
            var->value = "enabled";
        else if (!strcmp(var->key, "pcsx_rearmed_dithering"))
            var->value = "enabled";
        else if (!strcmp(var->key, "pcsx_rearmed_spu_reverb"))
            var->value = "enabled";
        else if (!strcmp(var->key, "pcsx_rearmed_spu_interpolation"))
            var->value = "simple";
        else if (!strcmp(var->key, "pcsx_rearmed_psxclock"))
            var->value = "auto";
        else if (!strcmp(var->key, "pcsx_rearmed_noxadecoding"))
            var->value = "disabled";
        else if (!strcmp(var->key, "pcsx_rearmed_nocdaudio"))
            var->value = "disabled";
        else if (!strcmp(var->key, "pcsx_rearmed_show_bios_bootlogo"))
            var->value = "enabled";
        else
            var->value = NULL;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: {
        bool *upd = (bool *)data;
        *upd = false;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: {
        bool *dup = (bool *)data;
        *dup = true;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: {
        struct retro_log_callback *cb = (struct retro_log_callback *)data;
        cb->log = NULL;
        return false;
    }
    default:
        return false;
    }
}

void psx_video_refresh(const void *data, unsigned width, unsigned height,
                       size_t pitch)
{
    if (!data) return;
    uint32_t *dst = g_psx_framebuf;
    const uint16_t *src = (const uint16_t *)data;
    int scale = 1080 / (int)height;
    if ((int)width * scale > 1920) scale = 1920 / (int)width; /* v7.39 (PS Play): come gli altri glue */
    if (scale < 1) scale = 1;
    int draw_w = (int)width  * scale;
    int draw_h = (int)height * scale;
    int off_x  = (1920 - draw_w) / 2;
    int off_y  = (1080 - draw_h) / 2;

    memset(dst, 0, 1920 * 1080 * 4);

    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < width; x++) {
            uint16_t p = src[y * (pitch / 2) + x];
            uint8_t r = (uint8_t)(((p >> 11) & 0x1F) << 3);
            uint8_t g = (uint8_t)(((p >>  5) & 0x3F) << 2);
            uint8_t b = (uint8_t)((p & 0x1F) << 3);
            /* Framebuffer PS5 = ABGR (A<<24|B<<16|G<<8|R): prima R e B
             * erano scambiati (colori invertiti nel core PSX). */
            uint32_t px = (0xFFu << 24) | ((uint32_t)b << 16)
                        | ((uint32_t)g << 8) | r;
            for (int sy = 0; sy < scale; sy++) {
                for (int sx = 0; sx < scale; sx++) {
                    int dx = off_x + (int)x * scale + sx;
                    int dy = off_y + (int)y * scale + sy;
                    if (dx >= 0 && dx < 1920 && dy >= 0 && dy < 1080)
                        dst[dy * 1920 + dx] = px;
                }
            }
        }
    }
}

/* Ring audio con resampling accumulatore g_psx_rate -> 48000 Hz
 * (stesso pattern del glue GB). Prima i campioni erano scartati. */
#define PSX_RING_FRAMES 8192
static uint32_t g_psx_rate = 44100;
static int16_t  g_psx_ring[PSX_RING_FRAMES * 2];
static uint32_t g_psx_rw, g_psx_rr, g_psx_rfill;
static uint32_t g_psx_phase;
static int32_t  g_psx_accL, g_psx_accR;
static uint32_t g_psx_accN;
static int16_t  g_psx_lastL, g_psx_lastR;

static void psx_ring_push(int32_t l, int32_t r)
{
    if (l >  32767) l =  32767; else if (l < -32768) l = -32768;
    if (r >  32767) r =  32767; else if (r < -32768) r = -32768;
    g_psx_ring[g_psx_rw * 2]     = (int16_t)l;
    g_psx_ring[g_psx_rw * 2 + 1] = (int16_t)r;
    g_psx_rw = (g_psx_rw + 1) % PSX_RING_FRAMES;
    if (g_psx_rfill < PSX_RING_FRAMES) g_psx_rfill++;
    else g_psx_rr = (g_psx_rr + 1) % PSX_RING_FRAMES;
}

size_t psx_audio_sample_batch(const int16_t *data, size_t frames)
{
    if (!data || !frames) return frames;
    uint32_t in_rate = g_psx_rate ? g_psx_rate : 44100;
    for (size_t i = 0; i < frames; i++) {
        g_psx_accL += data[i * 2];
        g_psx_accR += data[i * 2 + 1];
        g_psx_accN++;
        g_psx_phase += 48000;
        if (g_psx_phase >= in_rate) {
            g_psx_phase -= in_rate;
            if (g_psx_accN) {
                g_psx_lastL = (int16_t)(g_psx_accL / (int32_t)g_psx_accN);
                g_psx_lastR = (int16_t)(g_psx_accR / (int32_t)g_psx_accN);
                g_psx_accL = g_psx_accR = 0;
                g_psx_accN = 0;
            }
            psx_ring_push(g_psx_lastL, g_psx_lastR);
        }
    }
    return frames;
}

int emu_psx_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;
    if (!dst || max_frames <= 0) return 0;
    while (g_psx_rfill > 0 && n < max_frames) {
        dst[n * 2]     = g_psx_ring[g_psx_rr * 2];
        dst[n * 2 + 1] = g_psx_ring[g_psx_rr * 2 + 1];
        g_psx_rr = (g_psx_rr + 1) % PSX_RING_FRAMES;
        g_psx_rfill--;
        n++;
    }
    return n;
}

void psx_input_poll(void) { }

int16_t psx_input_state(unsigned port, unsigned device,
                        unsigned index, unsigned id)
{
    (void)device; (void)index;
    return emu_get_input_state(port, 0, 0, id);
}

int psx_glue_init(void)
{
    mkdir(g_psx_save_path, 0777);
    retro_set_environment(ps5_environment_cb);
    retro_set_video_refresh(psx_video_refresh);
    retro_set_audio_sample(NULL);
    retro_set_audio_sample_batch(psx_audio_sample_batch);
    retro_set_input_poll(psx_input_poll);
    retro_set_input_state(psx_input_state);
    retro_init();
    return 0;
}

/* Se l'utente seleziona il .bin grezzo ma esiste il .cue con lo stesso
 * nome, carica il .cue: PCSX-ReARMed con il .bin diretto spesso non trova
 * la pista dati corretta -> schermo nero. */
static void psx_prefer_cue(char *path, size_t psz)
{
    size_t n = strlen(path);
    if (n < 4) return;
    const char *ext = path + n - 4;
    if (strcasecmp(ext, ".bin") != 0 && strcasecmp(ext, ".img") != 0) return;
    char cue[1200];
    snprintf(cue, sizeof(cue), "%s", path);
    strcpy(cue + strlen(cue) - 4, ".cue");
    struct stat st;
    if (stat(cue, &st) == 0) snprintf(path, psz, "%s", cue);
}

int psx_glue_load_game(const char *path)
{
    g_psx_last_error[0] = 0;
    g_psx_loaded = 0;
    if (path) {
        strncpy(g_psx_rom_path, path, sizeof(g_psx_rom_path) - 1);
        g_psx_rom_path[sizeof(g_psx_rom_path) - 1] = 0;
    }
    psx_prefer_cue(g_psx_rom_path, sizeof(g_psx_rom_path));
    struct retro_game_info info;
    memset(&info, 0, sizeof(info));
    info.path = g_psx_rom_path;
    if (!retro_load_game(&info)) {
        const char *ext = strrchr(g_psx_rom_path, '.');
        if (!psx_bios_present())
            snprintf(g_psx_last_error, sizeof(g_psx_last_error),
                     "BIOS PS1 mancante in /data/ps_play/bios (serve scph5501.bin da 512KB)");
        else if (ext && !strcasecmp(ext, ".iso"))
            snprintf(g_psx_last_error, sizeof(g_psx_last_error),
                     "Formato .iso non supportato: converti in .cue+.bin o .chd");
        else
            snprintf(g_psx_last_error, sizeof(g_psx_last_error),
                     "Disco non valido: usa .cue+.bin, .img+.ccd, .pbp o .chd");
        return -1;
    }
    g_psx_loaded = 1;
    {
        struct retro_system_av_info av;
        memset(&av, 0, sizeof(av));
        retro_get_system_av_info(&av);
        int rate = (int)(av.timing.sample_rate + 0.5);
        if (rate < 8000 || rate > 96000) rate = 44100;
        g_psx_rate = (uint32_t)rate;
    }
    return 0;
}

void psx_glue_run_frame(void)
{
    retro_run();
}

void psx_glue_shutdown(void)
{
    retro_unload_game();
    retro_deinit();
    g_psx_loaded = 0;
}
