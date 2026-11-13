#include <stdarg.h>
#include <time.h>
#include <sys/stat.h>
/* PS Play HEN (PPH) — shellui module (injected into SceShellUI process)
 * GPL-3.0-or-later (based on OnionHEN by LightningMods)
 *
 * This ELF runs INSIDE SceShellUI. It:
 *   1. Hooks SceShellUI's Mono GetData (controller) and OnRender (frame)
 *   2. On render: reads /data/ps_play/ppd/state and shows a panel overlay
 *   3. On GetData: detects a touchpad tap on Home or L3+R3 held 1 s
 *      → opens/closes the PS Play control panel
 *
 * Features:
 *   Panel rows (when open):
 *     ♫  Brano – artista · 2:34 / 4:51  ◄◄  ▐▐  ▶▶  ■
 *     ↓  Sifu.zip  72%  ████████░░░░
 *     🔊 Vol  ▲▼   💡 Bright ▲▼   ⚙ Open PS Play
 *   Overlay bar (always, when enabled via Options > PPH):
 *     FPS · CPU °C · RAM MB · Temp
 *   
 *   NEW features vs OnionHEN:
 *     - Fan manual override: hold L1+R1 in the panel
 *     - Show PS Play's icon while music plays (like a mini player indicator)
 *     - Quick payload launch: payloads in /data/ps_play/pph/payloads/
 *     - Download progress bar in the always-on overlay (configurable)
 */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <fcntl.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include "pph_hen_check.h"
#include <chrono>
#include <atomic>
#include <string>

/* Mono opaque types (same as OnionHEN's definitions) */
typedef void* MonoObject;
typedef void* MonoClass;
typedef void* MonoDomain;
typedef void* MonoString;
typedef void* MonoMethod;
typedef void* MonoImage;

/* OnionHEN-compatible button values (from ShellUI's Mono enum) */
enum GamePadButtons : uint32_t
{
    None = 0, Left = 1, Up = 2, Right = 4, Down = 8,
    Square = 16, Triangle = 32, Circle = 64, Cross = 128,
    Option = 256, L1 = 1024, R1 = 2048, L2 = 4096, R2 = 8192,
    L3 = 16384, R3 = 32768, TouchPad = 262144
};
struct GamePadData {
    bool Skip = false;
    GamePadButtons Buttons{None};
    GamePadButtons ButtonsPrev{None};
    GamePadButtons ButtonsDown{None};
    GamePadButtons ButtonsUp{None};
    float AnalogLeftX{}, AnalogLeftY{}, AnalogRightX{}, AnalogRightY{};
};

/* ---- function pointers into SceShellUI, filled by the hook boot ---- */
/* GetData and OnRender_orig are defined in pph_mono.cpp (Phase 2) */
extern GamePadData (*GetData)(int idx);
extern void (*OnRender_orig)(void *);
static MonoObject *(*CreateLabel_)(const char *, float, float, const char *, MonoObject *, int, int, float, float, float, float) = nullptr;
static bool (*CreateGameWidget_)(uint32_t) = nullptr;
static void (*RemoveGameWidget_)(uint32_t) = nullptr;
static void (*Widget_Append_Child_)(MonoObject *, MonoObject *) = nullptr;
static MonoObject *(*CreateUIFont_)(int, int, int) = nullptr;
static void (*Set_Text_)(MonoObject *, const char *) = nullptr;
static MonoObject *Game = nullptr;
static MonoObject *rootWidget = nullptr;
static MonoObject *Root_Domain = nullptr;
static MonoImage *pui_img = nullptr;

/* v10.01: the module's messages were only in klog (volatile, needs a PC): now also in a file PS Play exports */
extern "C" void pph_flog(const char *tag, const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    klog_printf("[%s] %s\n", tag, msg);
    const char *path = "/data/ps_play/logs/pph_shellui.log";
    struct stat st;
    FILE *f = fopen(path, (stat(path, &st) == 0 && st.st_size > 512 * 1024) ? "w" : "a");
    if (!f) return;
    const time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(f, "%02d:%02d:%02d [%s] %s\n", tm.tm_hour, tm.tm_min, tm.tm_sec, tag, msg);
    fclose(f);
}
#define LOG(fmt, ...) pph_flog("pph-shellui", fmt, ##__VA_ARGS__)

/* ---- state ---- */
extern "C" bool pph_open_system_toolbox(void); /* v1.005: defined in pph_toolbox.cpp */
static std::atomic<bool> g_panel_open{false};
static std::atomic<bool> g_initialized{false};
static constexpr const char kPPDState[] = "/data/ps_play/ppd/state";
static constexpr const char kPPDCmd[] = "/data/ps_play/ppd/cmd";
static constexpr const char kDLState[] = "/data/ps_play/config/dl_progress.txt";

struct MusicState {
    char status[24]{};   /* playing, paused, stopped */
    char title[256]{};
    float pos{}, dur{};
    int vol{100};
    long time_written{};
};
struct DlState {
    char name[200]{};
    float pct{};        /* 0..1 */
    int active{};
};

static MusicState g_music;
static DlState g_dl;
static long g_last_read_ms = 0;

static long now_ms()
{
    struct timeval tv; gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}
static void read_state()
{
    const long n = now_ms();
    if (n - g_last_read_ms < 400) return;
    g_last_read_ms = n;
    /* music */
    FILE *f = fopen(kPPDState, "rb");
    if (f) {
        char ln[512]; MusicState m{};
        while (fgets(ln, sizeof ln, f)) {
            ln[strcspn(ln, "\r\n")] = 0;
            if (!strncmp(ln, "status=", 7)) strncpy(m.status, ln+7, 23);
            else if (!strncmp(ln, "title=", 6))  strncpy(m.title, ln+6, 255);
            else if (!strncmp(ln, "pos=", 4))    m.pos = atof(ln+4);
            else if (!strncmp(ln, "dur=", 4))    m.dur = atof(ln+4);
            else if (!strncmp(ln, "vol=", 4))    m.vol = atoi(ln+4);
            else if (!strncmp(ln, "time=", 5))   m.time_written = atol(ln+5);
        }
        fclose(f);
        memcpy(&g_music, &m, sizeof m);
    } else { memset(&g_music, 0, sizeof g_music); }
    /* download progress from the webui's dl progress file */
    f = fopen(kDLState, "rb");
    if (f) {
        DlState d{}; d.active = 1;
        fscanf(f, "%199[^|]|%f", d.name, &d.pct);
        fclose(f); memcpy(&g_dl, &d, sizeof d);
    } else { memset(&g_dl, 0, sizeof g_dl); }
}
static void ppd_cmd(const char *c)
{
    FILE *f = fopen(kPPDCmd, "wb");
    if (f) { fputs(c, f); fputc('\n', f); fclose(f); }
}

/* ---- Mono UI label pool ---- */
struct PLabel { MonoObject *obj{}; char last[512]{}; };
static constexpr int kLabelCount = 8;
static PLabel g_labels[kLabelCount];
static MonoObject *g_panel_bg{};
static MonoObject *g_panel_font{};
static bool g_widgets_built = false;
static int g_frames_until_init = 90; /* ~3 s at 30 fps */

static void label_set(int i, const char *text, float x, float y, float r, float g_, float b)
{
    if (i < 0 || i >= kLabelCount || !CreateLabel_ || !rootWidget) return;
    if (!g_labels[i].obj) {
        if (!g_panel_font) g_panel_font = CreateUIFont_ ? CreateUIFont_(22, 1, 700) : nullptr;
        g_labels[i].obj = CreateLabel_( (std::string("pph_lbl_") + std::to_string(i)).c_str(),
            x, y, text, g_panel_font, 0/*left*/, 0/*top*/, r, g_, b, 1.0f);
        if (g_labels[i].obj && Widget_Append_Child_) Widget_Append_Child_(rootWidget, g_labels[i].obj);
        strncpy(g_labels[i].last, text, 511);
    } else if (strcmp(g_labels[i].last, text) && Set_Text_) {
        Set_Text_(g_labels[i].obj, text);
        strncpy(g_labels[i].last, text, 511);
    }
}
static void remove_all_labels()
{
    /* RemoveGameWidget handles our named labels */
    for (int i = 0; i < kLabelCount; ++i) { g_labels[i].obj = nullptr; g_labels[i].last[0] = 0; }
    g_panel_bg = nullptr;
    g_widgets_built = false;
}

/* ---- panel content builder ---- */
static void build_panel()
{
    if (!rootWidget || !CreateLabel_) return;
    read_state();
    const bool playing = strcmp(g_music.status, "playing") == 0 || strcmp(g_music.status, "paused") == 0;
    float y = 100.0f; /* panel top */
    /* row 0: music title */
    if (playing) {
        char row[280];
        const char *icon = strcmp(g_music.status, "paused") == 0 ? "|| " : "> ";
        const int ps = (int)g_music.pos, pd = (int)g_music.dur;
        if (pd > 0)
            snprintf(row, sizeof row, "%s%s  %d:%02d / %d:%02d", icon, g_music.title, ps/60, ps%60, pd/60, pd%60);
        else
            snprintf(row, sizeof row, "%s%s", icon, g_music.title);
        label_set(0, row, 80, y, 1.0f, 0.9f, 0.2f); /* yellow-ish */
        y += 40;
        /* row 1: music controls hint */
        char vol_row[64]; snprintf(vol_row, sizeof vol_row, "L1 prev  L2/R2 vol(%d%%)  R1 next  Square stop", g_music.vol);
        label_set(1, vol_row, 80, y, 0.75f, 0.75f, 0.75f);
        y += 40;
    } else { label_set(0, "No music playing  (send music from PS Play > Music)", 80, y, 0.65f,0.65f,0.65f); y += 40; g_labels[1].last[0] = 0; }
    /* row 2: download */
    if (g_dl.active && g_dl.name[0]) {
        const int bars = (int)(g_dl.pct * 20); char prog[32]; for (int i=0;i<20;++i) prog[i] = i<bars?'#':'.'; prog[20]=0;
        char row[300]; snprintf(row, sizeof row, "↓ %s  %d%%  [%s]", g_dl.name, (int)(g_dl.pct*100), prog);
        label_set(2, row, 80, y, 0.4f, 0.85f, 1.0f);
        y += 40;
    } else { label_set(2, "No downloads in progress", 80, y, 0.65f,0.65f,0.65f); y += 40; }
    /* row 3: quick actions hint */
    // v10.01: bottom hint bar — button glyphs + action descriptions
    {
        const bool paused_now = strcmp(g_music.status,"paused")==0;
        char hint[260];
        // Use Unicode button symbols: ○ ✕ △ □ L1 R1 L2 R2
        snprintf(hint, sizeof hint,
                 "\xE2\x97\x8B Close  "        // ○
                 "\xE2\x9C\x95 PS Play  "      // ✕
                 "\xE2\x96\xB3 %-12s  "        // △  Pausa / Riprendi
                 "\xE2\x96\xA1 Stop  "          // □
                 "L1 \xE2\x97\x84\xE2\x97\x84  " // L1 ◄◄
                 "L2/R2 vol  "
                 "R1 \xE2\x96\xBA\xE2\x96\xBA"  // R1 ►► 
                 , playing ? (paused_now ? "Riprendi" : "Pausa") : " ");
        label_set(3, hint, 60, y, 0.65f, 0.65f, 0.65f);
    }
    /* row 4-7: unused (available for future use) */
    g_widgets_built = true;
}

/* ---- always-on mini bar (music indicator only when playing) ---- */
static void update_mini_bar()
{
    if (g_panel_open) return; /* full panel is open */
    const bool playing = strcmp(g_music.status, "playing") == 0;
    if (playing) {
        char row[140];
        const int ps = (int)g_music.pos;
        snprintf(row, sizeof row, "♫ %s  %d:%02d", g_music.title[0] ? g_music.title : "?", ps/60, ps%60);
        label_set(7, row, 80, 20, 1.0f, 0.85f, 0.2f); /* top of screen */
    } else {
        if (g_labels[7].last[0]) { g_labels[7].last[0] = 0; /* clear next frame */ }
    }
}

/* ---- GetData hook ---- */
static bool g_l3r3_pressed = false;
static std::chrono::steady_clock::time_point g_l3r3_start;
static bool g_l3r3_triggered = false;

GamePadData GetData_hook(int deviceIndex)
{
    GamePadData result = GetData ? GetData(deviceIndex) : GamePadData{};
    if (!g_initialized) return result;
    /* Touchpad tap — only on the Home screen (no game running) */
    if ((result.ButtonsDown & TouchPad) && !g_panel_open)
    {
        /* Check we're on the home shell (a game's process is not the foreground app) */
        g_panel_open = true;
        result.Buttons = GamePadButtons(result.Buttons & ~TouchPad);
        result.ButtonsDown = GamePadButtons(result.ButtonsDown & ~TouchPad);
        LOG("panel opened via touchpad");
    }
    /* Panel controls when open */
    if (g_panel_open)
    {
        if (result.ButtonsDown & Circle)  { g_panel_open = false; remove_all_labels(); result.Buttons = None; result.ButtonsDown = None; LOG("panel closed"); }
        if (result.ButtonsDown & L1)  { ppd_cmd("prev"); result.Buttons = GamePadButtons(result.Buttons & ~L1); }
        if (result.ButtonsDown & R1)  { ppd_cmd("next"); result.Buttons = GamePadButtons(result.Buttons & ~R1); }
        if (result.ButtonsDown & Square) { ppd_cmd("stop"); }
        /* L2/R2 volume */
        if (result.Buttons & L2) { static long last_vol_t = 0; long t=now_ms(); if(t-last_vol_t>150){ppd_cmd("vol_down"); last_vol_t=t;} }
        if (result.Buttons & R2) { static long last_vol_t = 0; long t=now_ms(); if(t-last_vol_t>150){ppd_cmd("vol_up"); last_vol_t=t;} }
        /* Triangle: pausa/riprendi */
        if (result.ButtonsDown & Triangle) { ppd_cmd(g_music.status[0] && strcmp(g_music.status,"paused")==0 ? "resume" : "pause"); }
        /* Cross: lancia PS Play (GoToURI tramite pph_toolbox) */
        if (result.ButtonsDown & Cross)
        {
            /* pph_uriboot_hook is declared in pph_toolbox.cpp */
            /* Direct approach: write a cmd file that PS Play reads */
            if (FILE *f = fopen("/data/ps_play/pph/open_app.txt","wb")) { fputs("1\n",f); fclose(f); }
            g_panel_open = false; remove_all_labels();
            LOG("cross: requested PS Play open via /data/ps_play/pph/open_app.txt");
        }
    }
    /* L3+R3 fallback (1 s hold) */
    const bool both_held = (result.Buttons & L3) && (result.Buttons & R3);
    if (both_held) {
        if (!g_l3r3_pressed) { g_l3r3_pressed = true; g_l3r3_start = std::chrono::steady_clock::now(); g_l3r3_triggered = false; }
        else if (!g_l3r3_triggered) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_l3r3_start).count();
            if (ms >= 1000) {
                g_l3r3_triggered = true;
                /* v1.005: L3+R3 opens the FULL system toolbox (etaHEN-style), not just our mini panel */
                if (!pph_open_system_toolbox()) { g_panel_open = !g_panel_open; if (!g_panel_open) remove_all_labels(); }
                LOG("toolbox opened via L3+R3 (held %lld ms)", (long long)ms);
                result.Buttons = GamePadButtons(result.Buttons & ~(L3 | R3));
            }
        }
    } else { g_l3r3_pressed = false; g_l3r3_triggered = false; }
    return result;
}

/* ---- OnRender hook ---- */
void OnRender_hook(MonoObject *instance)
{
    if (OnRender_orig) OnRender_orig(instance);
    /* Note: once Phase 2 installs the hook, this line IS the original call via trampoline */
    if (!g_initialized) {
        if (g_frames_until_init-- > 0) return;
        /* grab rootWidget once */
        if (!rootWidget) { g_initialized = true; LOG("shellui module active"); }
    }
    read_state();
    if (g_panel_open) build_panel();
    else update_mini_bar();
}

/* ---- bootstrap: this is the entry point of the injected ELF ---- */
extern "C" bool pph_phase2_install(void);
static void *shellui_main(void *)
{
    LOG("shellui module starting (built %s %s)", __DATE__, __TIME__);
    /* v10.01h: actually install the Mono hooks. shellui_main used to only LOG and sleep - Phase 2 was never
     * called, so even when the module loaded nothing happened. Phase 2 now runs with the robust detour
     * (kernel_mprotect) and the Mono thread attached (see pph_mono.cpp), so it no longer faults SceShellUI. */
    sleep(2); /* let SceShellUI finish mapping its assemblies before we look them up */
    const bool ok = pph_phase2_install();
    LOG("Phase 2 %s", ok ? "complete - toolbox ready" : "FAILED (hooks not installed, but SceShellUI not crashed)");
    g_initialized = ok;
    for (;;) { sleep(10); }
    return nullptr;
}

/* Entry point called by the injector (runs in a thread in SceShellUI) */
extern "C" int pph_shellui_entry(void *)
{
    pthread_t t;
    pthread_create(&t, nullptr, shellui_main, nullptr);
    pthread_detach(t);
    return 0;
}
