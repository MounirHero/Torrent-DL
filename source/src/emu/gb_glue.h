/* gb_glue.h - Game Boy glue header */
#ifndef GB_GLUE_H
#define GB_GLUE_H

#include <stdint.h>
#include <stdbool.h>

/* Preleva i campioni prodotti dall'ultimo fotogramma. Sostituisce la
 * scrittura diretta su sceAudioOut dell'originale: qui il dispositivo
 * audio appartiene al player. Ritorna i frame stereo copiati. */
int emu_gb_audio_pull(int16_t *dst, int max_frames);

#endif
