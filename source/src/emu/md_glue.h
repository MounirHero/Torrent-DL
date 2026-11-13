/* md_glue.h - Mega Drive glue header */
#ifndef MD_GLUE_H
#define MD_GLUE_H

#include <stdint.h>
#include <stdbool.h>

/* Preleva i campioni prodotti dall'ultimo fotogramma. Sostituisce la
 * scrittura diretta su sceAudioOut dell'originale: qui il dispositivo
 * audio appartiene al player. Ritorna i frame stereo copiati. */
int emu_md_audio_pull(int16_t *dst, int max_frames);

#endif

/* Save state file (v100.39) */
int md_save_state_file(const char *path);
int md_load_state_file(const char *path);
