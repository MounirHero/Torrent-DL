/*
 * Game Boy / Game Boy Color per PS Play
 */
#define GB_BTN_A      (1<<0)
#define GB_BTN_B      (1<<1)
#define GB_BTN_SELECT (1<<2)
#define GB_BTN_START  (1<<3)
#define GB_BTN_UP     (1<<4)
#define GB_BTN_DOWN   (1<<5)
#define GB_BTN_LEFT   (1<<6)
#define GB_BTN_RIGHT  (1<<7)
extern void arena_reset(void);
extern void gb_save_store(void);
extern uint8_t *apuGetBuf(void);
extern uint32_t apuGetBufSize(void);
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdint.h>
#include <stdbool.h>

/* Fornita da PS Play: finisce nel log di avvio. */
void pp_emu_log(const char *msg);
#include "gb_glue.h"
#include "savedata.h"

/* mem.h must precede mbc.h: mbc.h's include guard mistakenly defines _mem_h_,
   so including it first would silently swallow mem.h. */
#include "cpu.h"
#include "mem.h"
#include "mbc.h"
#include "ppu.h"
#include "apu.h"
#include "input.h"

/* Declared inside apu.c's __LIBRETRO__ block rather than a header. */
void apuFrameEnd(void);

/* Defined in the core but never exported through a header -- fixGB's own
   files reach them with file-local extern declarations, so we do the same. */
extern size_t  extTotalSize;   /* mbc.c: cartridge RAM size, 0 if none */
extern bool    rtcUsed;        /* mbc.c: true for MBC3 carts with an RTC */
extern uint8_t inValReads[8];  /* input.c: one byte per button */

/* ------------------------------------------------ globals main.c owned --- */

volatile bool emuRenderFrame;
uint8_t  *emuGBROM;
uint32_t  emuGBROMsize;
char      emuSaveName[1024];
bool      emuSaveEnabled;
uint32_t gb_textureImage[0x5A00];

bool      gbEmuGBSPlayback;
bool      gbsTimerMode;
uint16_t  gbsLoadAddr, gbsInitAddr, gbsPlayAddr, gbsSP;
uint32_t  gbsRomSize;
uint8_t   gbsTracksTotal, gbsTMA, gbsTAC;

uint8_t   cpuTimer;
bool      gbCgbGame, gbCgbMode, gbCgbBootrom;
bool      gbAllowInvVRAM, gbIsMulticart;
bool      emuSkipVsync, emuSkipFrame;

/* ------------------------------------------------------- glue-local ------ */

/* static struct gb_audio_iface A; removed */
static int  rom_loaded;

/* Set by main.c for the opening frames; see gb_run_frame. */
int gb_trace;
static char title_buf[40];

static uint8_t mainClock;
static uint8_t memClock;

/* --------------------------------------------------------- audio path ---- */

/* fixGB's APU runs at 262144Hz; sceAudioOut is opened at 48000. One output
   frame is emitted every time the phase accumulator crosses the input rate,
   averaging the input frames consumed since the previous emit. That average
   is a box filter, which is the anti-aliasing this 5.46:1 decimation wants,
   on top of the 20kHz low-pass fixGB already applies. */
#define RING_FRAMES 4096                 /* whole multiple of SAMPLES_PER_BUF */

static s16 ring[RING_FRAMES * 2];
static u32 ring_w, ring_r, ring_fill;

static u32 phase;
static s32 accL, accR;
static u32 accN;

static void ring_push(s32 l, s32 r) {
    if (l >  32767) l =  32767;
    if (l < -32768) l = -32768;
    if (r >  32767) r =  32767;
    if (r < -32768) r = -32768;

    ring[ring_w * 2 + 0] = (s16)l;
    ring[ring_w * 2 + 1] = (s16)r;
    ring_w = (ring_w + 1) % RING_FRAMES;

    if (ring_fill < RING_FRAMES) {
        ring_fill++;
    } else {
        /* Full: drop the oldest frame rather than corrupt the read cursor. */
        ring_r = (ring_r + 1) % RING_FRAMES;
    }
}

static void audio_reset(void) {
    ring_w = ring_r = ring_fill = 0;
    phase = 0;
    accL = accR = 0;
    accN = 0;
    memset(ring, 0, sizeof(ring));
}

/* Called by apuFrameEnd() with the frame's stereo frame count. */
void audioFrameEnd(int samples) {
    const s16 *src = (const s16 *)apuGetBuf();
    if (!src || samples <= 0) return;

    for (int i = 0; i < samples; i++) {
        accL += src[i * 2 + 0];
        accR += src[i * 2 + 1];
        accN++;

        phase += SAMPLE_RATE;
        if (phase >= GB_APU_RATE) {
            phase -= GB_APU_RATE;
            ring_push(accL / (s32)accN, accR / (s32)accN);
            accL = accR = 0;
            accN = 0;
        }
    }
}

/*
 * L'originale spingeva i campioni direttamente in sceAudioOutOutput, che
 * era anche il suo orologio: la chiamata bloccante scandiva l'emulazione.
 * In PS Play il dispositivo audio appartiene al player, quindi qui i
 * campioni si mettono a disposizione e chi li consuma detta il ritmo.
 *
 * Ritorna il numero di frame stereo copiati in dst.
 */
int emu_gb_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;

    if (!dst || max_frames <= 0)
        return 0;

    while (ring_fill > 0 && n < max_frames) {
        dst[n * 2]     = ring[ring_r * 2];
        dst[n * 2 + 1] = ring[ring_r * 2 + 1];
        ring_r = (ring_r + 1) % RING_FRAMES;
        ring_fill--;
        n++;
    }
    return n;
}

void gb_audio_flush(void) { /* niente: i campioni restano nel ring */ }

/* ------------------------------------------------------------- host cbs -- */

/* mem.c calls this instead of fopen("gbc_bios.bin") when __LIBRETRO__ is set.
   Returning NULL simply means "no boot ROM", which is not an error. */
extern const char *emu_bios_choice_path(void);
FILE *doOpenCGBBootrom(void) {
    /* v101.57: 1) BIOS scelto nella pagina ponte 2) system dir 3) ROM_DIR */
    const char *choice = emu_bios_choice_path();
    if (choice && choice[0]) {
        FILE *cf = fopen(choice, "rb");
        if (cf) return cf;
    }
    FILE *f = fopen("/data/ps_play/bios/gbc_bios.bin", "rb");
    if (f) return f;
    return fopen(ROM_DIR "gbc_bios.bin", "rb");
}

/* mem.c's own definition is compiled out under __LIBRETRO__, but mem.h still
   declares it, so this is where a save actually gets written. */
void memSaveGame(void) {
    gb_save_store();
}

/* ------------------------------------------------------------ save data -- */

/* Saves live in SAVE_DIR, inside the savedata image alongside the ROMs, so a
   backup of the image captures the games too. Nothing is written outside it. */
static void build_save_name(const char *rom_path) {
    memset(emuSaveName, 0, sizeof(emuSaveName));
    strcpy(emuSaveName, SAVE_DIR);

    const char *base = rom_path;
    for (const char *p = rom_path; *p; p++)
        if (*p == '/') base = p + 1;

    size_t used = strlen(emuSaveName);
    size_t room = sizeof(emuSaveName) - used - 8;
    size_t n = strlen(base);
    if (n > room) n = room;
    memcpy(emuSaveName + used, base, n);
    emuSaveName[used + n] = 0;

    char *dot = strrchr(emuSaveName + used, '.');
    if (dot) *dot = 0;

    strcat(emuSaveName, ".sav");
}

/* Byte copy through the shim, used to move a prepared save into the container
   while the read-write window is open. */
static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return 0;

    FILE *out = fopen(to, "wb");
    if (!out) { fclose(in); return 0; }

    static u8 buf[8192];
    size_t n, total = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) break;
        total += n;
    }
    fclose(in);
    fclose(out);
    return total > 0;
}

static void gb_save_load(void) {
    if (!emuSaveName[0] || (!extTotalSize && !rtcUsed)) return;

    /* Reading needs no window -- the container is mounted read-only already. */
    FILE *f = fopen(emuSaveName, "rb");
    if (!f) return;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);

    if (extTotalSize && size >= (long)extTotalSize) {
        mbcExtRAMLoad(f);
        size -= (long)extTotalSize;
    }
    if (rtcUsed && size >= (long)mbcRTCSize())
        mbcRTCLoad(f);

    fclose(f);
    printf("Save: loaded %s\n", emuSaveName);
}

void gb_save_store(void) {
    if (!emuSaveName[0]) return;
    if (!((emuSaveEnabled && extTotalSize) || rtcUsed)) return;

    /* Build the save outside the container first. The read-write window
       unmounts and remounts savedata, so it must be held open for as little
       time as possible -- do the slow part here, then copy in. */
    const char *staging = "/av_contents/content_tmp/gb_tmp.sav";

    FILE *t = fopen(staging, "wb");
    if (!t) {
        printf("Save: cannot stage %s\n", staging);
        return;
    }
    if (emuSaveEnabled && extTotalSize) mbcExtRAMStore(t);
    if (rtcUsed) mbcRTCStore(t);
    fclose(t);

    if (savedata_begin_write() != 0) {
        printf("Save: no write window, progress left at %s\n", staging);
        return;
    }

    int ok = copy_file(staging, emuSaveName);

    /* The unmount inside this call is what actually commits the bytes. */
    savedata_end_write();

    printf(ok ? "Save: wrote %s\n" : "Save: copy into container failed for %s\n",
           emuSaveName);
}

/* ------------------------------------------------------------- loading --- */

void gb_glue_init(void) {
    /* A = *audio; removed */
    audio_reset();
}

static void reset_globals(void) {
    emuRenderFrame   = false;
    emuGBROM         = NULL;
    emuGBROMsize     = 0;
    emuSaveEnabled   = false;
    memset(emuSaveName, 0, sizeof(emuSaveName));
    memset(gb_textureImage, 0, sizeof(gb_textureImage));

    gbEmuGBSPlayback = false;
    gbsTimerMode     = false;
    gbsLoadAddr = gbsInitAddr = gbsPlayAddr = gbsSP = 0;
    gbsRomSize = 0;
    gbsTracksTotal = gbsTMA = gbsTAC = 0;

    cpuTimer      = 3;
    gbCgbGame     = false;
    gbCgbMode     = false;
    gbCgbBootrom  = false;
    gbAllowInvVRAM = false;
    gbIsMulticart = false;
    emuSkipVsync  = false;
    emuSkipFrame  = false;

    extTotalSize = 0;
    rtcUsed      = false;

    mainClock = 0;
    memClock  = 0;

    memset(title_buf, 0, sizeof(title_buf));
    audio_reset();
}

static int path_is_gbs(const char *p) {
    size_t n = strlen(p);
    if (n < 4) return 0;
    char a = p[n - 3], b = p[n - 2], c = p[n - 1];
    if (a >= 'A' && a <= 'Z') a += 32;
    if (b >= 'A' && b <= 'Z') b += 32;
    if (c >= 'A' && c <= 'Z') c += 32;
    return a == 'g' && b == 'b' && c == 's';
}

static void copy_title(const char *src, int max) {
    int i = 0;
    while (i < max && src[i] >= 0x20 && src[i] < 0x7F) {
        title_buf[i] = src[i];
        i++;
    }
    title_buf[i] = '\0';
}

/* Reads the whole file into a fresh arena allocation. */
static uint8_t *read_whole_file(const char *path, uint32_t *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("Load: could not open %s\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);

    if (size <= 0) { fclose(f); return NULL; }

    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf) { fclose(f); printf("Load: no room for %s\n", path); return NULL; }

    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);

    if (got != (size_t)size) {
        printf("Load: short read (%i of %i)\n", (int)got, (int)size);
        return NULL;
    }

    *out_size = (uint32_t)size;
    return buf;
}

static int load_cartridge(const char *path) {
    emuGBROM = read_whole_file(path, &emuGBROMsize);
    if (!emuGBROM) return 0;

    /* Smallest real cartridge is 32KB. Anything under that is not a game --
       a stray boot ROM or a header fragment -- and running it produces a dead
       machine that the picker then happily reloads on every button repeat. */
    if (emuGBROMsize < 0x8000) {
        printf("Load: %s is only %i bytes, not a cartridge\n",
               path, (int)emuGBROMsize);
        return 0;
    }

    build_save_name(path);

    gbCgbBootrom = memInitCGBBootrom();

    /* Header checksum, exactly as fixGB's main.c does it. A bad one is only a
       warning, except under the CGB boot ROM which refuses to start unless it
       matches -- so patch it in that case. */
    uint8_t hdrcrc = 0;
    for (uint16_t p = 0x134; p < 0x14D; p++)
        hdrcrc = hdrcrc - emuGBROM[p] - 1;
    if (hdrcrc != emuGBROM[0x14D]) {
        printf("Load: header checksum mismatch\n");
        if (gbCgbBootrom) emuGBROM[0x14D] = hdrcrc;
    }

    gbCgbGame = (emuGBROM[0x143] == 0x80 || emuGBROM[0x143] == 0xC0);
    gbCgbMode = (gbCgbGame || gbCgbBootrom);

    /* fixGB's multicart heuristic. */
    gbIsMulticart = (emuGBROMsize == 0x200000 &&
                     strcmp((char *)(emuGBROM + 0x134), "QBILLION") == 0);

    copy_title((const char *)(emuGBROM + 0x134), gbCgbMode ? 11 : 16);

    if (!memInit(true, false)) {
        printf("Load: memInit failed\n");
        return 0;
    }

    gb_save_load();

    cpuSetSpeed(false);
    apuInitBufs();
    cpuInit();
    ppuInit();
    apuInit();
    inputInit();
    inputClear();
    return 1;
}

static int load_gbs(const char *path) {
    uint32_t tmp_size = 0;
    uint8_t *tmp = read_whole_file(path, &tmp_size);
    if (!tmp || tmp_size < 0x70) return 0;

    gbsTracksTotal = tmp[4];
    gbsLoadAddr = (uint16_t)(tmp[6]  | (tmp[7]  << 8));
    gbsInitAddr = (uint16_t)(tmp[8]  | (tmp[9]  << 8));
    gbsPlayAddr = (uint16_t)(tmp[0xA] | (tmp[0xB] << 8));
    gbsSP       = (uint16_t)(tmp[0xC] | (tmp[0xD] << 8));

    gbsRomSize = emuGBROMsize =
        (tmp_size - 0x70 + gbsLoadAddr + 0x7FFF) & (~0x7FFF);

    emuGBROM = (uint8_t *)malloc(emuGBROMsize);
    if (!emuGBROM) { printf("Load: no room for GBS image\n"); return 0; }
    memset(emuGBROM, 0xFF, emuGBROMsize);
    memcpy(emuGBROM + gbsLoadAddr, tmp + 0x70, tmp_size - 0x70);

    gbsTMA = tmp[0xE];
    gbsTAC = tmp[0xF];

    if (gbsTAC & 0x80) {
        cpuSetSpeed(true);
        gbCgbGame = gbCgbMode = true;
    } else {
        cpuSetSpeed(false);
        gbCgbGame = gbCgbMode = false;
    }
    gbsTimerMode = (gbsTAC & 4) != 0;

    copy_title((const char *)(tmp + 0x10), 32);

    memInit(true, true);
    apuInitBufs();
    inputClear();
    memStartGBS();          /* performs the remaining inits itself */
    gbEmuGBSPlayback = true;
    return 1;
}

int gb_load_rom(const char *path) {
    rom_loaded = 0;
    arena_reset();
    reset_globals();

    int ok = path_is_gbs(path) ? load_gbs(path) : load_cartridge(path);
    if (!ok) {
        memDeinit();
        return 0;
    }

    rom_loaded = 1;
    printf("Load: %s ready\n", path);
    return 1;
}

int gb_is_loaded(void) { return rom_loaded; }
int gb_is_gbs(void)    { return gbEmuGBSPlayback ? 1 : 0; }

const char *gb_title(void) { return title_buf; }

/* --------------------------------------------------------- frame loop ---- */

void gb_set_input(u8 mask) {
    inValReads[BUTTON_A]      = (mask & GB_BTN_A)      ? 1 : 0;
    inValReads[BUTTON_B]      = (mask & GB_BTN_B)      ? 1 : 0;
    inValReads[BUTTON_SELECT] = (mask & GB_BTN_SELECT) ? 1 : 0;
    inValReads[BUTTON_START]  = (mask & GB_BTN_START)  ? 1 : 0;
    inValReads[BUTTON_UP]     = (mask & GB_BTN_UP)     ? 1 : 0;
    inValReads[BUTTON_DOWN]   = (mask & GB_BTN_DOWN)   ? 1 : 0;
    inValReads[BUTTON_LEFT]   = (mask & GB_BTN_LEFT)   ? 1 : 0;
    inValReads[BUTTON_RIGHT]  = (mask & GB_BTN_RIGHT)  ? 1 : 0;
}

/* ppuCycle() returns immediately while the LCD is disabled and never reports a
   completed frame, so a game that blanks the screen to rebuild VRAM would spin
   in here forever. The loop is therefore capped. Hitting the cap is not an
   error: the machine keeps running, the last picture stays on screen, and
   control returns to the caller so input and audio keep being serviced.

   The cap is exactly one Game Boy frame, 70224 ticks, because that is also
   precisely what fixGB's APU buffer holds (apuInitBufs sizes it 70224/16*2).
   Going even slightly over would wrap that buffer and throw the frame's audio
   away, starving the queue that paces the emulator. */
#define FRAME_TICK_BUDGET 70224

/* One turn of fixGB's gbEmuMainLoop, run until the PPU completes a frame.
   The component order matters and is kept as the original has it: APU first
   so it stays in sync, then DMA, then CPU with its memory clocks, then PPU. */
void gb_run_frame(void) {
    if (!rom_loaded) return;

    u32 ticks = 0;
    emuRenderFrame = false;

    do {
        if (!(mainClock & 15))
            apuCycle();

        apuClockTimers();
        memDmaClockTimers();

        if (!(mainClock & cpuTimer)) {
            cpuCycle();
            /* The memory clock is tied to the CPU clock, so it runs at double
               speed in CGB mode too. */
            if (!(memClock & 3))
                memClockTimers();
            memClock++;
        }

        ppuCycle();

        if (ppuDrawDone()) {
            emuRenderFrame = true;
            if (gbEmuGBSPlayback && !gbsTimerMode)
                cpuPlayGBS();
        }
        mainClock++;
    } while (!emuRenderFrame && ++ticks < FRAME_TICK_BUDGET);

    if (gb_trace) {
    pp_emu_log(emuRenderFrame ? "run: ppu completed frame\n"
                            : "run: hit tick budget (LCD off)\n");
    }

    emuRenderFrame = false;

    /* Note this is inside gb_run_frame: apuFrameEnd calls back into
       audioFrameEnd above, so a fault in the resampler looks exactly like a
       fault in the emulation loop from the caller's point of view. */
    apuFrameEnd();
    if (gb_trace) klog("run: audio resample ok\n");
}
