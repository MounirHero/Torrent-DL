#ifndef EMU_CORE_H
#define EMU_CORE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef enum {
    EMU_SYS_NONE = -1,
    EMU_SYS_GB = 0,   /* Game Boy (unificato: GB + GBC) */
    EMU_SYS_MD,       /* Sega (unificato: Genesis + MD) */
    EMU_SYS_PS1,      /* PlayStation 1 */
    EMU_SYS_NES,      /* Nintendo NES / Famicom (fceumm) */
    EMU_SYS_SMS,      /* Sega Master System / Game Gear (smsplus-gx) */
    EMU_SYS_A7800,    /* Atari 7800 (prosystem) */
    EMU_SYS_PS5,      /* v100.88: pseudo-sistema per cover PS5 dal catalogo */
    EMU_SYS_GG,       /* Game Gear — v101.97: SPOSTATO in coda. Prima stava
                        * al posto 1 e shiftava MD/PS1/NES/SMS/A7800 di +1:
                        * la UI mappa l'indice lista -> (EmuSystem) diretto,
                        * quindi ogni sistema oltre GB avviava il core
                        * sbagliato (o GG, senza glue -> black screen). */
    EMU_SYS_COUNT     /* = 8 */
} EmuSystem;
typedef struct {
    EmuSystem sys;
    const char *sys_name;
    const char *rom_ext[6];
    int max_buttons;
    int native_w;
    int native_h;
} EmuCoreInfo;
int emu_core_init(EmuSystem sys);
void emu_core_deinit(void);
int emu_core_loaded(void);
int emu_load_rom(const char *path);
/* v101.57: scelta BIOS per-lancio (pagina ponte) */
void emu_set_bios_choice(const char *path);  /* NULL = default automatico */
const char *emu_bios_choice_path(void);      /* path scelto o NULL */
const char *emu_bios_override_dir(void);     /* dir .sel attiva o NULL */
int emu_prepare_bios_override(void);         /* 0 ok, <0 errore */
void emu_unload_rom(void);
int emu_rom_loaded(void);
void emu_run_frame(void);
extern int g_emu_frame_count; /* v101.57e: 0 = nessun frame prodotto */
void emu_reset(void);
void emu_save_state(const char *path);
void emu_load_state(const char *path);
/* Memory card virtuale per-sistema: /data/ps_play/states/<sys>/<rom>.slotN.st */
int  emu_save_state_slot(const char *rom_path, int slot); /* 0 ok, -1 errore, -2 non supportato */
int  emu_load_state_slot(const char *rom_path, int slot);
void emu_set_button(int port, unsigned id, bool pressed);
int16_t emu_get_input_state(unsigned port, unsigned device, unsigned index, unsigned id);
void emu_handle_ps5_pad(uint32_t buttons, int lx, int ly, int rx, int ry);
void emu_draw_screen(uint32_t *fb);
void emu_get_screen_size(int *w, int *h);
int emu_audio_pull(int16_t *dst, int max_frames);
/* v8.84: new cores (Genesis Plus GX for MD/SMS/GG, Gambatte for GB) - 1 on (default), 0 the previous cores */
int emu_new_cores(void);
int emu_personal_cores(void);   /* v1.005: 1 = Genesis Plus GX + Gambatte built in (personal build) */
void emu_set_new_cores(int on);
extern EmuCoreInfo g_emu_info[EMU_SYS_COUNT];
extern EmuSystem g_emu_current_sys;
extern int g_emu_fb_w, g_emu_fb_h;
extern uint32_t g_emu_screen[1920 * 1080];
#endif
