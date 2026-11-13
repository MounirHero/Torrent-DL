#include "emu_core.h"
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>

/* v101.57: BIOS scelto dall'utente nella pagina ponte */
static char g_emu_bios_choice[512] = "";
static int  g_emu_bios_override_ready = 0;
#define EMU_BIOS_SEL_DIR "/data/ps_play/bios/.sel"

void emu_set_bios_choice(const char *path) {
    if (path && path[0]) snprintf(g_emu_bios_choice, sizeof(g_emu_bios_choice), "%s", path);
    else g_emu_bios_choice[0] = 0;
    g_emu_bios_override_ready = 0;
}
const char *emu_bios_choice_path(void) { return g_emu_bios_choice[0] ? g_emu_bios_choice : NULL; }

static const char *emu_bios_canonical_name(void) {
    switch (g_emu_current_sys) {
    case EMU_SYS_PS1:  return "scph5501.bin";
    case EMU_SYS_NES:  return "disksys.rom";
    case EMU_SYS_SMS:  return "BIOS.sms";
    case EMU_SYS_A7800: {
        char low[320]; size_t i;
        const char *c = g_emu_bios_choice;
        for (i = 0; c[i] && i < sizeof(low) - 1; i++)
            low[i] = (char)tolower((unsigned char)c[i]);
        low[i] = 0;
        if (strstr(low, "pal") || strstr(low, "(e)") || strstr(low, "eur"))
            return "7800 BIOS (E).rom";
        return "7800 BIOS (U).rom";
    }
    default: return NULL;
    }
}

const char *emu_bios_override_dir(void) {
    return g_emu_bios_override_ready ? EMU_BIOS_SEL_DIR : NULL;
}

int emu_prepare_bios_override(void) {
    if (!g_emu_bios_choice[0]) return 0;
    if (g_emu_current_sys == EMU_SYS_GB || g_emu_current_sys == EMU_SYS_MD)
        return 0;  /* GB: path diretto nel glue; MD: nessun BIOS */
    {
        const char *canon = emu_bios_canonical_name();
        char dst[640];
        if (!canon) return 0;
        mkdir("/data/ps_play/bios", 0755);
        mkdir(EMU_BIOS_SEL_DIR, 0755);
        snprintf(dst, sizeof(dst), "%s/%s", EMU_BIOS_SEL_DIR, canon);
        unlink(dst);
        if (symlink(g_emu_bios_choice, dst) != 0) {
            FILE *in = fopen(g_emu_bios_choice, "rb");
            FILE *out;
            char buf[16384]; size_t n;
            if (!in) return -1;
            out = fopen(dst, "wb");
            if (!out) { fclose(in); return -1; }
            while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
                if (fwrite(buf, 1, n, out) != n) break;
            fclose(in); fclose(out);
        }
        g_emu_bios_override_ready = 1;
        return 0;
    }
}

#define PS5_PAD_BUTTON_CROSS     0x4000
#define PS5_PAD_BUTTON_CIRCLE    0x2000
#define PS5_PAD_BUTTON_SQUARE    0x8000
#define PS5_PAD_BUTTON_TRIANGLE  0x1000
#define PS5_PAD_BUTTON_L1        0x0400
#define PS5_PAD_BUTTON_R1        0x0800
#define PS5_PAD_BUTTON_L2        0x0100
#define PS5_PAD_BUTTON_R2        0x0200
#define PS5_PAD_BUTTON_OPTIONS   0x0008
#define PS5_PAD_BUTTON_L3        0x0002
#define PS5_PAD_BUTTON_R3        0x0004
#define PS5_PAD_BUTTON_UP        0x0010
#define PS5_PAD_BUTTON_DOWN      0x0040
#define PS5_PAD_BUTTON_LEFT      0x0080
#define PS5_PAD_BUTTON_RIGHT     0x0020

EmuSystem g_emu_current_sys = EMU_SYS_NONE;
int g_emu_fb_w = 0, g_emu_fb_h = 0;
uint32_t g_emu_screen[1920 * 1080];
static int16_t g_input_state[2][16] = {{0}};

void pp_emu_log(const char *msg) { printf("[EMU] %s\n", msg); }
void arena_reset(void) { }

#ifdef EMU_HAVE_GB
#include "gb_glue.h"
extern int gb_load_rom(const char *path);
extern void gb_run_frame(void);
extern int gb_is_loaded(void);
extern const char *gb_title(void);
extern void gb_set_input(uint8_t mask);
extern uint32_t gb_textureImage[0x5A00];
#define GB_BTN_A      (1<<0)
#define GB_BTN_B      (1<<1)
#define GB_BTN_SELECT (1<<2)
#define GB_BTN_START  (1<<3)
#define GB_BTN_UP     (1<<4)
#define GB_BTN_DOWN   (1<<5)
#define GB_BTN_LEFT   (1<<6)
#define GB_BTN_RIGHT  (1<<7)
#endif

#ifdef EMU_HAVE_MD
#include "md_glue.h"
extern int md_load_rom(const char *path);
extern void md_run_frame(void);
extern int md_is_loaded(void);
extern const char *md_title(void);
extern void md_set_input(uint16_t mask);
extern uint32_t md_textureImage[320 * 224];
extern int md_fb_w, md_fb_h;
#endif

#ifdef EMU_HAVE_PSX
#include "psx/psx_glue.h"
#ifdef EMU_HAVE_NES
#include "nes/nes_glue.h"
#endif
#ifdef EMU_HAVE_SMS
#include "sms/sms_glue.h"
/* ---- v8.84: new cores, chosen when a game starts ---- */
/* v1.005: Gearsystem (Master System / Game Gear / SG-1000, GPL-3.0-or-later) - in every build */
extern int gs_glue_init(void);
extern int gs_glue_load_game(const char *path);
extern int gs_glue_is_loaded(void);
extern void gs_glue_run_frame(void);
extern void gs_glue_shutdown(void);
extern int emu_gs_audio_pull(int16_t *dst, int max_frames);
extern size_t gs_retro_serialize_size(void);
extern bool gs_retro_serialize(void *data, size_t size);
extern bool gs_retro_unserialize(const void *data, size_t size);
/* v1.005: SameBoy (Game Boy / Color, Expat/MIT) - in every build */
extern int sb_glue_init(void);
extern int sb_glue_load_game(const char *path);
extern int sb_glue_is_loaded(void);
extern void sb_glue_run_frame(void);
extern void sb_glue_shutdown(void);
extern int emu_sb_audio_pull(int16_t *dst, int max_frames);
extern size_t sb_retro_serialize_size(void);
extern bool sb_retro_serialize(void *data, size_t size);
extern bool sb_retro_unserialize(const void *data, size_t size);
#if defined(PSPLAY_NONGPL_CORES)   /* v1.005: Genesis Plus GX + Gambatte only in private builds (licences not GPL-3.0 compatible) */
extern int gpgx_glue_init(void);
extern int gpgx_glue_load_game(const char *path);
extern int gpgx_glue_is_loaded(void);
extern void gpgx_glue_run_frame(void);
extern void gpgx_glue_shutdown(void);
extern int emu_gpgx_audio_pull(int16_t *dst, int max_frames);
extern size_t gpgx_retro_serialize_size(void);
extern bool gpgx_retro_serialize(void *data, size_t size);
extern bool gpgx_retro_unserialize(const void *data, size_t size);
extern int gbt_glue_init(void);
extern int gbt_load_rom(const char *path);
extern int gbt_is_loaded(void);
extern void gbt_run_frame(void);
extern void gbt_glue_shutdown(void);
extern int emu_gbt_audio_pull(int16_t *dst, int max_frames);
extern int gbt_state_file(const char *path, int save);
#else
static int gpgx_glue_init(void) { return -1; }
static int gpgx_glue_load_game(const char *p) { (void)p; return -1; }
static int gpgx_glue_is_loaded(void) { return 0; }
static void gpgx_glue_run_frame(void) {}
static void gpgx_glue_shutdown(void) {}
static int emu_gpgx_audio_pull(int16_t *d, int m) { (void)d; (void)m; return 0; }
static size_t gpgx_retro_serialize_size(void) { return 0; }
static bool gpgx_retro_serialize(void *d, size_t n) { (void)d; (void)n; return false; }
static bool gpgx_retro_unserialize(const void *d, size_t n) { (void)d; (void)n; return false; }
static int gbt_glue_init(void) { return -1; }
static int gbt_load_rom(const char *p) { (void)p; return 0; }
static int gbt_is_loaded(void) { return 0; }
static void gbt_run_frame(void) {}
static void gbt_glue_shutdown(void) {}
static int emu_gbt_audio_pull(int16_t *d, int m) { (void)d; (void)m; return 0; }
static int gbt_state_file(const char *p, int s) { (void)p; (void)s; return -1; }
#endif
/* v1.005: 1 when this build carries Genesis Plus GX + Gambatte (personal builds), so the credits only name them then */
int emu_personal_cores(void)
{
#if defined(PSPLAY_NONGPL_CORES)
    return 1;
#else
    return 0;
#endif
}
static int g_new_cores = -1;
static int g_core_kind = 0; /* 0 the previous cores, 1 Genesis Plus GX, 2 Gambatte (personal builds), 3 Gearsystem, 4 SameBoy */
void emu_set_new_cores(int on) { g_new_cores = on ? 1 : 0; }
int emu_new_cores(void)
{
    if (g_new_cores < 0) {
        g_new_cores = 1;
        FILE *f = fopen("/data/ps_play/config/emu_cores.txt", "rb");
        if (f) { if (fgetc(f) == '0') g_new_cores = 0; fclose(f); }
    }
    return g_new_cores;
}
static int emu_kind_for(EmuSystem s)
{
    if (!emu_new_cores()) return 0;   /* setting off: the previous cores (ClownMDEmu, SMS Plus, gb) */
#if defined(PSPLAY_NONGPL_CORES)   /* personal builds: as before */
    if (s == EMU_SYS_MD || s == EMU_SYS_SMS || s == EMU_SYS_GG) return 1;
    if (s == EMU_SYS_GB) return 2;
#else                              /* distributed builds: GPL-3.0-compatible cores */
    if (s == EMU_SYS_SMS || s == EMU_SYS_GG) return 3;   /* Gearsystem */
    if (s == EMU_SYS_GB) return 4;                        /* SameBoy */
#endif
    return 0;
}
#endif
#ifdef EMU_HAVE_A78
#include "a7800/a78_glue.h"
#endif
extern uint32_t g_psx_framebuf[1920 * 1080];
#endif

EmuCoreInfo g_emu_info[EMU_SYS_COUNT] = {
#ifdef EMU_HAVE_GB
    [EMU_SYS_GB] = {.sys = EMU_SYS_GB, .sys_name = "Game Boy / Color", .rom_ext = {".gb",".gbc",".gbs",NULL}, .max_buttons = 8, .native_w = 160, .native_h = 144},
#endif
#ifdef EMU_HAVE_MD
    [EMU_SYS_MD] = {.sys = EMU_SYS_MD, .sys_name = "Mega Drive / Genesis", .rom_ext = {".bin",".md",".gen",".smd",NULL}, .max_buttons = 8, .native_w = 320, .native_h = 224},
#endif
#ifdef EMU_HAVE_PSX
    [EMU_SYS_PS1] = {.sys = EMU_SYS_PS1, .sys_name = "PlayStation", .rom_ext = {".bin",".iso",".img",".cue",NULL}, .max_buttons = 16, .native_w = 320, .native_h = 240},
    [EMU_SYS_NES] = {.sys = EMU_SYS_NES, .sys_name = "Nintendo NES / Famicom", .rom_ext = {".nes",".fds",".unf",".unif",NULL}, .max_buttons = 8, .native_w = 256, .native_h = 240},
    [EMU_SYS_SMS] = {.sys = EMU_SYS_SMS, .sys_name = "Master System / Game Gear", .rom_ext = {".sms",".gg",".sg",NULL}, .max_buttons = 8, .native_w = 256, .native_h = 192},
    /* v101.97: entry GG mancante — g_emu_info[EMU_SYS_GG] restava TUTTO a
     * zero (native 0x0, nessun nome) e avviare una ROM .gg = black screen */
    [EMU_SYS_GG] = {.sys = EMU_SYS_GG, .sys_name = "Game Gear", .rom_ext = {".gg",NULL}, .max_buttons = 8, .native_w = 256, .native_h = 192},
    [EMU_SYS_A7800] = {.sys = EMU_SYS_A7800, .sys_name = "Atari 7800", .rom_ext = {".a78",NULL}, .max_buttons = 8, .native_w = 320, .native_h = 240},
#endif
};

static void render_gb_screen(void) {
#ifdef EMU_HAVE_GB
    const uint32_t *src = gb_textureImage;
    int w = 160, h = 144;
    g_emu_fb_w = w; g_emu_fb_h = h;
    int sx = 1920 / w; if (sx < 1) sx = 1;
    int sy = 1080 / h; if (sy < 1) sy = 1;
    int sc = (sx < sy) ? sx : sy;
    int dw = w * sc, dh = h * sc;
    int ox = (1920 - dw) / 2, oy = (1080 - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int syi = y / sc;
        for (int x = 0; x < dw; x++) {
            int sxi = x / sc;
            /* La LUT del PPU Game Boy scrive ARGB (A<<24|R<<16|G<<8|B)
             * ma il framebuffer PS5 e' ABGR (A<<24|B<<16|G<<8|R):
             * swap R<->B o rossi e blu risultano invertiti. */
            uint32_t p = src[syi * w + sxi];
            g_emu_screen[(oy + y) * 1920 + (ox + x)] =
                (p & 0xFF00FF00u) | ((p & 0x00FF0000u) >> 16) |
                ((p & 0x000000FFu) << 16);
        }
    }
#endif
}

static void render_md_screen(void) {
#ifdef EMU_HAVE_MD
    const uint32_t *src = md_textureImage;
    int w = (md_fb_w > 0) ? md_fb_w : 320;
    int h = (md_fb_h > 0) ? md_fb_h : 224;
    g_emu_fb_w = w; g_emu_fb_h = h;
    int sx = 1920 / w; if (sx < 1) sx = 1;
    int sy = 1080 / h; if (sy < 1) sy = 1;
    int sc = (sx < sy) ? sx : sy;
    int dw = w * sc, dh = h * sc;
    int ox = (1920 - dw) / 2, oy = (1080 - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int syi = y / sc;
        for (int x = 0; x < dw; x++) {
            int sxi = x / sc;
            /* La palette di ClownMDEmu scrive (A<<24|R<<16|G<<8|B) (RGB)
             * ma il framebuffer PS5 usa BGRA (A<<24|B<<16|G<<8|R).
             * Swap R↔B per correggere i colori invertiti. */
            uint32_t p = src[syi * 320 + sxi];
            uint32_t r = (p >> 16) & 0xFF;
            uint32_t g = (p >>  8) & 0xFF;
            uint32_t b =  p        & 0xFF;
            uint32_t a = (p >> 24) & 0xFF;
            g_emu_screen[(oy + y) * 1920 + (ox + x)] =
                (a << 24) | (b << 16) | (g << 8) | r;
        }
    }
#endif
}

#ifdef EMU_HAVE_PSX
static void render_psx_screen(void) {
    memcpy(g_emu_screen, g_psx_framebuf, 1920 * 1080 * 4);
}
#endif

int emu_core_init(EmuSystem sys) {
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("emulatori", __func__, "init core sys=%d (%s)", (int)sys,
                   (sys >= 0 && sys < EMU_SYS_COUNT) ? g_emu_info[sys].sys_name : "?"); }
    if (sys < 0 || sys >= EMU_SYS_COUNT) return -1;
    if (g_emu_current_sys != EMU_SYS_NONE) emu_core_deinit();
    g_emu_current_sys = sys;
    memset(g_emu_screen, 0, sizeof(g_emu_screen));
    g_emu_fb_w = g_emu_info[sys].native_w;
    g_emu_fb_h = g_emu_info[sys].native_h;

    g_core_kind = emu_kind_for(sys); /* v8.84 */
    if (g_core_kind) {
        if (g_core_kind == 1) gpgx_glue_init(); else if (g_core_kind == 3) gs_glue_init(); else if (g_core_kind == 4) sb_glue_init(); else gbt_glue_init();
        { extern void pp_log_write(const char*, const char*, const char*, ...);
          pp_log_write("emulatori", __func__, "core per %s: %s", g_emu_info[sys].sys_name, g_core_kind == 1 ? "Genesis Plus GX" : g_core_kind == 3 ? "Gearsystem" : g_core_kind == 4 ? "SameBoy" : "Gambatte"); }
        return 0;
    }
    /* Inizializza i callback del glue layer.
     * md_glue_init / gb_glue_init assegnano i function pointer a runtime
     * (linker.ld scarta .rela.* quindi non si possono inizializzare
     * staticamente). Senza questa chiamata i cb restano a NULL e il core
     * non disegna nulla — schermo nero anche con la ROM caricata. */
#ifdef EMU_HAVE_GB
    if (sys == EMU_SYS_GB) {   /* v101.97: era "GB || GB" (condizione duplicata) */
        extern void gb_glue_init(void);
        gb_glue_init();
    }
#endif
#ifdef EMU_HAVE_MD
    if (sys == EMU_SYS_MD) {   /* v101.97: era "MD || MD" */
        extern void md_glue_init(void);
        md_glue_init();
    }
#endif
#ifdef EMU_HAVE_PSX
    if (sys == EMU_SYS_PS1) {
        psx_glue_init();
    }
#endif
#ifdef EMU_HAVE_NES
    if (sys == EMU_SYS_NES) nes_glue_init();
#endif
#ifdef EMU_HAVE_SMS
    /* v101.97: GG condivide il core smsplus-gx — prima nessun glue init per
     * GG -> callback NULL -> black screen */
    if (sys == EMU_SYS_SMS || sys == EMU_SYS_GG) sms_glue_init();
#endif
#ifdef EMU_HAVE_A78
    if (sys == EMU_SYS_A7800) a78_glue_init();
#endif

    printf("[EMU] %s initialized\n", g_emu_info[sys].sys_name);
    return 0;
}

void emu_core_deinit(void) {
    if (g_core_kind) { /* v8.84 */
        if (g_core_kind == 1) gpgx_glue_shutdown(); else if (g_core_kind == 3) gs_glue_shutdown(); else if (g_core_kind == 4) sb_glue_shutdown(); else gbt_glue_shutdown();
        g_core_kind = 0;
        g_emu_current_sys = EMU_SYS_NONE;
        memset(g_emu_screen, 0, sizeof(g_emu_screen));
        g_emu_fb_w = 0; g_emu_fb_h = 0;
        return;
    }
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1) {
        psx_glue_shutdown();
    }
#endif
#ifdef EMU_HAVE_NES
    if (g_emu_current_sys == EMU_SYS_NES) nes_glue_shutdown();
#endif
#ifdef EMU_HAVE_SMS
    if (g_emu_current_sys == EMU_SYS_SMS || g_emu_current_sys == EMU_SYS_GG) sms_glue_shutdown();  /* v101.97: +GG */
#endif
#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800) a78_glue_shutdown();
#endif
    g_emu_current_sys = EMU_SYS_NONE;
    memset(g_emu_screen, 0, sizeof(g_emu_screen));
    g_emu_fb_w = 0; g_emu_fb_h = 0;
}

int emu_core_loaded(void) { return g_emu_current_sys != EMU_SYS_NONE; }

/* v7.39 (PS Play): .cue/.m3u -> primo file dati indicato (FILE "..." o riga del .m3u) */
static int emu_cue_data_ok(const char *path)
{
    char line[1024], dir[1024], data[2048];
    const char *slash = strrchr(path, '/');
    size_t dl = slash ? (size_t)(slash - path + 1) : 0;
    FILE *f = fopen(path, "rb");
    struct stat st;
    int is_m3u = strlen(path) > 4 && strcasecmp(path + strlen(path) - 4, ".m3u") == 0;
    if (!f) return 0;
    if (dl >= sizeof dir) dl = sizeof dir - 1;
    memcpy(dir, path, dl); dir[dl] = 0;
    while (fgets(line, sizeof line, f)) {
        char *a = line, *b;
        while (*a == ' ' || *a == '\t') a++;
        if (is_m3u) {
            if (*a == '#' || *a == '\r' || *a == '\n' || !*a) continue;
            b = a + strcspn(a, "\r\n"); *b = 0;
        } else {
            if (strncasecmp(a, "FILE", 4) != 0) continue;
            a = strchr(a, '"'); if (!a) continue; a++;
            b = strchr(a, '"'); if (!b) continue; *b = 0;
        }
        if (a[0] == '/') snprintf(data, sizeof data, "%s", a);
        else snprintf(data, sizeof data, "%s%s", dir, a);
        fclose(f);
        if (stat(data, &st) != 0) {
            extern void pp_log_write(const char*, const char*, const char*, ...);
            pp_log_write("emulatori", "cue", "file dati mancante: %.200s", data);
            return 0;
        }
        return st.st_size >= 0x8000;
    }
    fclose(f);
    return 0;
}

static int emu_validate_rom(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (g_emu_current_sys == EMU_SYS_PS1) {
        size_t n = strlen(path);
        if (n > 4 && (strcasecmp(path + n - 4, ".cue") == 0 || strcasecmp(path + n - 4, ".m3u") == 0))
            return emu_cue_data_ok(path);
    }
    switch (g_emu_current_sys) {
    case EMU_SYS_GB:   return st.st_size >= 0x8000;
    case EMU_SYS_MD:   return st.st_size >= 0x8000 && (st.st_size % 512) == 0;
    case EMU_SYS_SMS:
    case EMU_SYS_GG:   return st.st_size >= 0x2000 && st.st_size <= 0x80000;   /* v1.005: SG-1000 ROMs can be 8 KB */
    case EMU_SYS_NES:  return st.st_size >= 0x10;
    case EMU_SYS_A7800:return st.st_size >= 0x1000;
    case EMU_SYS_PS1:  return st.st_size >= 0x8000;
    default:           return 1;
    }
}
int emu_load_rom(const char *path) {
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("emulatori", __func__, "load rom sys=%d path=%.200s",
                   (int)g_emu_current_sys, path ? path : "(null)"); }
    if (g_emu_current_sys == EMU_SYS_NONE || !path) return -1;
    emu_prepare_bios_override();
    g_emu_frame_count = 0;
    if (!emu_validate_rom(path)) {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        pp_log_write("emulatori", __func__, "ROM NON VALIDA sys=%d %.160s", g_emu_current_sys, path);
        fprintf(stderr,"[EMU] ROM non valida sys=%d %s\n", g_emu_current_sys, path);
        return -2;
    } /* v101.57: applica BIOS scelto nella pagina ponte */
    int ok = 0;
    if (g_core_kind) { /* v8.84 */
        ok = g_core_kind == 1 ? (gpgx_glue_load_game(path) == 0) : g_core_kind == 3 ? (gs_glue_load_game(path) == 0) : g_core_kind == 4 ? (sb_glue_load_game(path) == 0) : gbt_load_rom(path);
        goto loaded;
    }
#ifdef EMU_HAVE_GB
    if (g_emu_current_sys == EMU_SYS_GB || g_emu_current_sys == EMU_SYS_GB)
        ok = gb_load_rom(path);
#endif
#ifdef EMU_HAVE_MD
    if (g_emu_current_sys == EMU_SYS_MD)   /* v101.97: era "MD || MD" (duplicata) */
        ok = md_load_rom(path);
#endif
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1)
        /* psx_glue_load_game ritorna 0=ok, -1=errore: prima il -1 (truthy)
         * veniva letto come successo -> schermo nero senza alcun errore */
        ok = (psx_glue_load_game(path) == 0);
#endif
#ifdef EMU_HAVE_NES
    if (g_emu_current_sys == EMU_SYS_NES)
        ok = (nes_glue_load_game(path) == 0);
#endif
#ifdef EMU_HAVE_SMS
    if (g_emu_current_sys == EMU_SYS_SMS || g_emu_current_sys == EMU_SYS_GG)  /* v101.97: +GG */
        ok = (sms_glue_load_game(path) == 0);
#endif
#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800)
        ok = (a78_glue_load_game(path) == 0);
#endif
loaded:
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("emulatori", __func__, "caricamento %s sys=%d", ok ? "OK" : "FALLITO", (int)g_emu_current_sys); }
    return ok ? 0 : -1;
}

void emu_unload_rom(void) { }

int emu_rom_loaded(void) {
    if (g_core_kind) return g_core_kind == 1 ? gpgx_glue_is_loaded() : g_core_kind == 3 ? gs_glue_is_loaded() : g_core_kind == 4 ? sb_glue_is_loaded() : gbt_is_loaded(); /* v8.84 */
#ifdef EMU_HAVE_GB
    if (g_emu_current_sys == EMU_SYS_GB)   /* v101.97: era "GB || GB" */
        return gb_is_loaded();
#endif
#ifdef EMU_HAVE_MD
    if (g_emu_current_sys == EMU_SYS_MD)
        return md_is_loaded();
#endif
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1) {
        extern int psx_glue_is_loaded(void);
        return psx_glue_is_loaded();
    }
#endif
#ifdef EMU_HAVE_NES
    if (g_emu_current_sys == EMU_SYS_NES) return 1;
#endif
#ifdef EMU_HAVE_SMS
    if (g_emu_current_sys == EMU_SYS_SMS || g_emu_current_sys == EMU_SYS_GG) return 1;  /* v101.97 */
#endif
#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800) return 1;
#endif
    return 0;
}

int g_emu_frame_count = 0; /* v101.57e: watchdog primo frame */
void emu_run_frame(void) {
    g_emu_frame_count++;
    if (g_core_kind == 1) { gpgx_glue_run_frame(); return; } /* v8.84: the glue writes g_emu_screen */
    if (g_core_kind == 2) { gbt_run_frame(); return; }
    if (g_core_kind == 3) { gs_glue_run_frame(); return; }
    if (g_core_kind == 4) { sb_glue_run_frame(); return; }
#ifdef EMU_HAVE_GB
    if (g_emu_current_sys == EMU_SYS_GB) {   /* v101.97: era "GB || GB" */
        gb_run_frame();
        render_gb_screen();
    }
#endif
#ifdef EMU_HAVE_MD
    if (g_emu_current_sys == EMU_SYS_MD) {   /* v101.97: era "MD || MD" */
        md_run_frame();
        render_md_screen();
    }
#endif
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1) {
        psx_glue_run_frame();
        render_psx_screen();
    }
#endif
#ifdef EMU_HAVE_NES
    if (g_emu_current_sys == EMU_SYS_NES)
        nes_glue_run_frame();   /* video_refresh scrive diretto su g_emu_screen */
#endif
#ifdef EMU_HAVE_SMS
    if (g_emu_current_sys == EMU_SYS_SMS || g_emu_current_sys == EMU_SYS_GG)  /* v101.97: +GG */
        sms_glue_run_frame();
#endif
#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800)
        a78_glue_run_frame();
#endif
}

void emu_reset(void) { }
static const char *emu_state_dir(EmuSystem s)
{
    switch (s) {
    case EMU_SYS_GB: return "gb";
    case EMU_SYS_MD: return "md";
    case EMU_SYS_PS1: return "psx";
    case EMU_SYS_NES: return "nes";
    case EMU_SYS_SMS: return "sms";
    case EMU_SYS_GG:  return "sms";   /* v101.97: GG condivide core e stati SMS */
    case EMU_SYS_A7800: return "a7800";
    default: return "misc";
    }
}

static void emu_state_path(char *out, size_t outsz, const char *rom_path, int slot)
{
    char stem[256];
    const char *base = strrchr(rom_path, '/');
    base = base ? base + 1 : rom_path;
    snprintf(stem, sizeof(stem), "%s", base);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = '\0';
    char dir[320];
    mkdir("/data/ps_play/states", 0755);
    snprintf(dir, sizeof(dir), "/data/ps_play/states/%s", emu_state_dir(g_emu_current_sys));
    mkdir(dir, 0755);
    snprintf(out, outsz, "%s/%s.slot%d.st", dir, stem, slot);
}

#ifdef EMU_HAVE_NES
extern size_t nes_retro_serialize_size(void);
extern bool nes_retro_serialize(void *data, size_t size);
extern bool nes_retro_unserialize(const void *data, size_t size);
#endif
#ifdef EMU_HAVE_SMS
extern size_t sms_retro_serialize_size(void);
extern bool sms_retro_serialize(void *data, size_t size);
extern bool sms_retro_unserialize(const void *data, size_t size);
#endif
#ifdef EMU_HAVE_A78
extern size_t a78_retro_serialize_size(void);
extern bool a78_retro_serialize(void *data, size_t size);
extern bool a78_retro_unserialize(const void *data, size_t size);
#endif
#ifdef EMU_HAVE_MD
extern int md_save_state_file(const char *path);
extern int md_load_state_file(const char *path);
#endif
#ifdef EMU_HAVE_PSX
extern int SaveState(const char *file);
extern int LoadState(const char *file);
#endif

static int libretro_state_file(const char *path, int save,
    size_t (*sizefn)(void), bool (*serfn)(void*, size_t), bool (*unserfn)(const void*, size_t))
{
    if (save) {
        size_t n = sizefn();
        void *buf = malloc(n);
        if (!buf) return -1;
        if (!serfn(buf, n)) { free(buf); return -1; }
        FILE *f = fopen(path, "wb");
        if (!f) { free(buf); return -1; }
        fwrite(buf, 1, n, f); fclose(f); free(buf);
        return 0;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n > 0 ? (size_t)n : 1);
    if (!buf) { fclose(f); return -1; }
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return -1; }
    fclose(f);
    int rc = unserfn(buf, (size_t)n) ? 0 : -1;
    free(buf);
    return rc;
}

int emu_save_state_slot(const char *rom_path, int slot)
{
    char path[560];
    emu_state_path(path, sizeof(path), rom_path, slot);
    if (g_core_kind == 1) return libretro_state_file(path, 1, gpgx_retro_serialize_size, gpgx_retro_serialize, gpgx_retro_unserialize); /* v8.84 */
    if (g_core_kind == 2) return gbt_state_file(path, 1);
    if (g_core_kind == 3) return libretro_state_file(path, 1, gs_retro_serialize_size, gs_retro_serialize, gs_retro_unserialize);
    if (g_core_kind == 4) return libretro_state_file(path, 1, sb_retro_serialize_size, sb_retro_serialize, sb_retro_unserialize);
    switch (g_emu_current_sys) {
#ifdef EMU_HAVE_MD
    case EMU_SYS_MD: return md_save_state_file(path);
#endif
#ifdef EMU_HAVE_PSX
    case EMU_SYS_PS1: return SaveState(path) == 0 ? 0 : -1;
#endif
#ifdef EMU_HAVE_NES
    case EMU_SYS_NES: return libretro_state_file(path, 1, nes_retro_serialize_size, nes_retro_serialize, nes_retro_unserialize);
#endif
#ifdef EMU_HAVE_SMS
    case EMU_SYS_SMS:
    case EMU_SYS_GG:  return libretro_state_file(path, 1, sms_retro_serialize_size, sms_retro_serialize, sms_retro_unserialize);  /* v101.97: +GG */
#endif
#ifdef EMU_HAVE_A78
    case EMU_SYS_A7800: return libretro_state_file(path, 1, a78_retro_serialize_size, a78_retro_serialize, a78_retro_unserialize);
#endif
    case EMU_SYS_GB: return -2; /* fixGB: nessuna API savestate */
    default: return -1;
    }
}

int emu_load_state_slot(const char *rom_path, int slot)
{
    char path[560];
    emu_state_path(path, sizeof(path), rom_path, slot);
    if (g_core_kind == 1) return libretro_state_file(path, 0, gpgx_retro_serialize_size, gpgx_retro_serialize, gpgx_retro_unserialize); /* v8.84 */
    if (g_core_kind == 2) return gbt_state_file(path, 0);
    if (g_core_kind == 3) return libretro_state_file(path, 0, gs_retro_serialize_size, gs_retro_serialize, gs_retro_unserialize);
    if (g_core_kind == 4) return libretro_state_file(path, 0, sb_retro_serialize_size, sb_retro_serialize, sb_retro_unserialize);
    switch (g_emu_current_sys) {
#ifdef EMU_HAVE_MD
    case EMU_SYS_MD: return md_load_state_file(path);
#endif
#ifdef EMU_HAVE_PSX
    case EMU_SYS_PS1: return LoadState(path) == 0 ? 0 : -1;
#endif
#ifdef EMU_HAVE_NES
    case EMU_SYS_NES: return libretro_state_file(path, 0, nes_retro_serialize_size, nes_retro_serialize, nes_retro_unserialize);
#endif
#ifdef EMU_HAVE_SMS
    case EMU_SYS_SMS:
    case EMU_SYS_GG:  return libretro_state_file(path, 0, sms_retro_serialize_size, sms_retro_serialize, sms_retro_unserialize);  /* v101.97: +GG */
#endif
#ifdef EMU_HAVE_A78
    case EMU_SYS_A7800: return libretro_state_file(path, 0, a78_retro_serialize_size, a78_retro_serialize, a78_retro_unserialize);
#endif
    case EMU_SYS_GB: return -2;
    default: return -1;
    }
}

void emu_set_button(int port, unsigned id, bool p) {
    if (port < 2 && id < 16) g_input_state[port][id] = p ? 1 : 0;
}

int16_t emu_get_input_state(unsigned p, unsigned d, unsigned i, unsigned id) {
    (void)d; (void)i;
    if (p < 2 && id < 16) return g_input_state[p][id];
    return 0;
}

void emu_handle_ps5_pad(uint32_t buttons, int lx, int ly, int rx, int ry) {
    (void)rx; (void)ry;

    /* Levetta analogica sinistra: stessa soglia usata nel player.
     * I valori PS5 vanno 0-255 con 128 al centro; la deadzone e' ±48. */
    const int STICK_DEAD = 48;
    int stick_up    = (ly < 128 - STICK_DEAD);
    int stick_down  = (ly > 128 + STICK_DEAD);
    int stick_left  = (lx < 128 - STICK_DEAD);
    int stick_right = (lx > 128 + STICK_DEAD);

#ifdef EMU_HAVE_GB
    if (g_emu_current_sys == EMU_SYS_GB || g_emu_current_sys == EMU_SYS_GB) {
        /*
         * Game Boy / Game Boy Color
         *
         *  PS5 X (cross)   → B
         *  PS5 O (circle)  → A
         *  PS5 Options     → Start
         *  PS5 Triangolo   → Select
         *  D-pad / stick sx → frecce direzionali
         */
        uint8_t mask = 0;
        if (buttons & PS5_PAD_BUTTON_CIRCLE)   mask |= GB_BTN_A;
        if (buttons & PS5_PAD_BUTTON_CROSS)    mask |= GB_BTN_B;
        if (buttons & PS5_PAD_BUTTON_OPTIONS)  mask |= GB_BTN_START;
        if (buttons & PS5_PAD_BUTTON_TRIANGLE) mask |= GB_BTN_SELECT;
        if ((buttons & PS5_PAD_BUTTON_UP)    || stick_up)    mask |= GB_BTN_UP;
        if ((buttons & PS5_PAD_BUTTON_DOWN)  || stick_down)  mask |= GB_BTN_DOWN;
        if ((buttons & PS5_PAD_BUTTON_LEFT)  || stick_left)  mask |= GB_BTN_LEFT;
        if ((buttons & PS5_PAD_BUTTON_RIGHT) || stick_right) mask |= GB_BTN_RIGHT;
        gb_set_input(mask);
    }
#endif
#ifdef EMU_HAVE_MD
    if (g_emu_current_sys == EMU_SYS_MD || g_emu_current_sys == EMU_SYS_MD) {
        /*
         * Sega Genesis / Mega Drive (ClownMDEmu, pad 3 pulsanti + Start)
         *
         *  bit 0  CLOWNMDEMU_BUTTON_UP    → D-pad Up / stick sx su
         *  bit 1  CLOWNMDEMU_BUTTON_DOWN  → D-pad Down / stick sx giu
         *  bit 2  CLOWNMDEMU_BUTTON_LEFT  → D-pad Left / stick sx sx
         *  bit 3  CLOWNMDEMU_BUTTON_RIGHT → D-pad Right / stick sx dx
         *  bit 4  CLOWNMDEMU_BUTTON_A     → PS5 □ (Square)
         *  bit 5  CLOWNMDEMU_BUTTON_B     → PS5 X (Cross)
         *  bit 6  CLOWNMDEMU_BUTTON_C     → PS5 O (Circle)
         *  bit 10 CLOWNMDEMU_BUTTON_START → PS5 Options
         */
        uint16_t mask = 0;
        if ((buttons & PS5_PAD_BUTTON_UP)    || stick_up)    mask |= (1u << 0);
        if ((buttons & PS5_PAD_BUTTON_DOWN)  || stick_down)  mask |= (1u << 1);
        if ((buttons & PS5_PAD_BUTTON_LEFT)  || stick_left)  mask |= (1u << 2);
        if ((buttons & PS5_PAD_BUTTON_RIGHT) || stick_right) mask |= (1u << 3);
        if (buttons & PS5_PAD_BUTTON_SQUARE)  mask |= (1u << 4); /* A */
        if (buttons & PS5_PAD_BUTTON_CROSS)   mask |= (1u << 5); /* B */
        if (buttons & PS5_PAD_BUTTON_CIRCLE)  mask |= (1u << 6); /* C */
        if (buttons & PS5_PAD_BUTTON_OPTIONS) mask |= (1u << 10); /* Start */
        md_set_input(mask);
    }
#endif
    /* v10.02: the new cores (Gambatte for Game Boy, Genesis Plus GX for Mega Drive / Master System / Game Gear) read the
     * libretro pad (g_input_state) - only the PlayStation branch filled it, so with the new cores (the default) the Game
     * Boy and the Sega consoles got no buttons at all. Same layout as the previous cores. */
#if defined(EMU_HAVE_PSX) && defined(EMU_HAVE_SMS)
    if (g_core_kind != 0) {
        for (int i = 0; i < 16; i++) g_input_state[0][i] = 0;
        if (g_core_kind == 2 || g_core_kind == 4) {               /* Game Boy (Gambatte, SameBoy): Circle A, Cross B, Triangle Select, Options Start */
            if (buttons & PS5_PAD_BUTTON_CIRCLE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_A] = 1;
            if (buttons & PS5_PAD_BUTTON_CROSS)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_B] = 1;
            if (buttons & PS5_PAD_BUTTON_SQUARE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_B] = 1;
            if (buttons & PS5_PAD_BUTTON_TRIANGLE) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_SELECT] = 1;
        } else {                                                  /* Sega: Square A, Cross B, Circle C, Triangle/L1/R1 X/Y/Z */
            if (buttons & PS5_PAD_BUTTON_SQUARE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_Y] = 1;
            if (buttons & PS5_PAD_BUTTON_CROSS)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_B] = 1;
            if (buttons & PS5_PAD_BUTTON_CIRCLE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_A] = 1;
            if (buttons & PS5_PAD_BUTTON_TRIANGLE) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_X] = 1;
            if (buttons & PS5_PAD_BUTTON_L1)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_L] = 1;
            if (buttons & PS5_PAD_BUTTON_R1)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_R] = 1;
        }
        if (buttons & PS5_PAD_BUTTON_OPTIONS) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_START] = 1;
        if ((buttons & PS5_PAD_BUTTON_UP)    || stick_up)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_UP] = 1;
        if ((buttons & PS5_PAD_BUTTON_DOWN)  || stick_down)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_DOWN] = 1;
        if ((buttons & PS5_PAD_BUTTON_LEFT)  || stick_left)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_LEFT] = 1;
        if ((buttons & PS5_PAD_BUTTON_RIGHT) || stick_right) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_RIGHT] = 1;
    }
#endif
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1) {
        for (int i = 0; i < 16; i++) g_input_state[0][i] = 0;

        if (buttons & PS5_PAD_BUTTON_CROSS)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_B] = 1;
        if (buttons & PS5_PAD_BUTTON_CIRCLE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_A] = 1;
        if (buttons & PS5_PAD_BUTTON_SQUARE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_Y] = 1;
        if (buttons & PS5_PAD_BUTTON_TRIANGLE) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_X] = 1;
        if (buttons & PS5_PAD_BUTTON_L1)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_L] = 1;
        if (buttons & PS5_PAD_BUTTON_R1)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_R] = 1;
        if (buttons & PS5_PAD_BUTTON_L2)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_L2] = 1;
        if (buttons & PS5_PAD_BUTTON_R2)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_R2] = 1;
        if (buttons & PS5_PAD_BUTTON_L3)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_L3] = 1;
        if (buttons & PS5_PAD_BUTTON_R3)       g_input_state[0][RETRO_DEVICE_ID_JOYPAD_R3] = 1;
        if (buttons & PS5_PAD_BUTTON_OPTIONS)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_START] = 1;
        if ((buttons & PS5_PAD_BUTTON_UP)    || stick_up)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_UP] = 1;
        if ((buttons & PS5_PAD_BUTTON_DOWN)  || stick_down)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_DOWN] = 1;
        if ((buttons & PS5_PAD_BUTTON_LEFT)  || stick_left)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_LEFT] = 1;
        if ((buttons & PS5_PAD_BUTTON_RIGHT) || stick_right) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_RIGHT] = 1;
    }
#endif
#if defined(EMU_HAVE_NES) || defined(EMU_HAVE_SMS) || defined(EMU_HAVE_A78)
    if (g_emu_current_sys == EMU_SYS_NES || g_emu_current_sys == EMU_SYS_SMS ||
        g_emu_current_sys == EMU_SYS_GG ||   /* v101.97: +GG (libretro joypad) */
        g_emu_current_sys == EMU_SYS_A7800) {
        /* NES / Master System / Atari 7800 (libretro joypad)
         *  PS5 X -> B,  PS5 O -> A,  PS5 [] -> Y (turbo),
         *  PS5 ^ -> Select,  PS5 Options -> Start/Pause */
        for (int i = 0; i < 16; i++) g_input_state[0][i] = 0;
        if (buttons & PS5_PAD_BUTTON_CROSS)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_B] = 1;
        if (buttons & PS5_PAD_BUTTON_CIRCLE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_A] = 1;
        if (buttons & PS5_PAD_BUTTON_SQUARE)   g_input_state[0][RETRO_DEVICE_ID_JOYPAD_Y] = 1;
        if (buttons & PS5_PAD_BUTTON_TRIANGLE) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_SELECT] = 1;
        if (buttons & PS5_PAD_BUTTON_OPTIONS)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_START] = 1;
        if ((buttons & PS5_PAD_BUTTON_UP)    || stick_up)    g_input_state[0][RETRO_DEVICE_ID_JOYPAD_UP] = 1;
        if ((buttons & PS5_PAD_BUTTON_DOWN)  || stick_down)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_DOWN] = 1;
        if ((buttons & PS5_PAD_BUTTON_LEFT)  || stick_left)  g_input_state[0][RETRO_DEVICE_ID_JOYPAD_LEFT] = 1;
        if ((buttons & PS5_PAD_BUTTON_RIGHT) || stick_right) g_input_state[0][RETRO_DEVICE_ID_JOYPAD_RIGHT] = 1;
    }
#endif
}

void emu_draw_screen(uint32_t *fb) {
    memcpy(fb, g_emu_screen, 1920 * 1080 * 4);
}

void emu_get_screen_size(int *w, int *h) {
    *w = g_emu_fb_w; *h = g_emu_fb_h;
}

int emu_audio_pull(int16_t *dst, int max_frames) {
    if (g_emu_current_sys == EMU_SYS_NONE || !dst || max_frames <= 0) return 0;
    if (g_core_kind == 1) return emu_gpgx_audio_pull(dst, max_frames); /* v8.84 */
    if (g_core_kind == 2) return emu_gbt_audio_pull(dst, max_frames);
    if (g_core_kind == 3) return emu_gs_audio_pull(dst, max_frames);
    if (g_core_kind == 4) return emu_sb_audio_pull(dst, max_frames);
#ifdef EMU_HAVE_GB
    if (g_emu_current_sys == EMU_SYS_GB)
        return emu_gb_audio_pull(dst, max_frames);
#endif
#ifdef EMU_HAVE_MD
    if (g_emu_current_sys == EMU_SYS_MD)
        return emu_md_audio_pull(dst, max_frames);
#endif
#ifdef EMU_HAVE_PSX
    if (g_emu_current_sys == EMU_SYS_PS1)
        return emu_psx_audio_pull(dst, max_frames);
#endif
#ifdef EMU_HAVE_NES
    if (g_emu_current_sys == EMU_SYS_NES)
        return emu_nes_audio_pull(dst, max_frames);
#endif
#ifdef EMU_HAVE_SMS
    if (g_emu_current_sys == EMU_SYS_SMS || g_emu_current_sys == EMU_SYS_GG)
        return emu_sms_audio_pull(dst, max_frames);
#endif
#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800)
        return emu_a78_audio_pull(dst, max_frames);
#endif
    return 0;
}
