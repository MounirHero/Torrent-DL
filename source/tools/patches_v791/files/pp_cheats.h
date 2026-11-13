/*
 * pp_cheats.h — motore cheat interno (stile etaHEN/GoldHEN)
 * Trova il processo del gioco dal Title ID, legge la base dell'eseguibile e applica i cheat
 * GoldHEN (offset dalla base) scrivendo in memoria con mdbg_memop (syscall 573). Niente helper.
 */
#ifndef PP_CHEATS_H
#define PP_CHEATS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int pp_cheats_find_game(const char *title_id);
unsigned long pp_cheats_game_base(int pid);
typedef struct {
    unsigned long offset;
    unsigned char bytes[16];
    int len;
} pp_cheat_poke;
int pp_cheats_apply(int pid, unsigned long base, const pp_cheat_poke *pokes, int n, int abs);
#ifdef __cplusplus
}
#endif
#endif
