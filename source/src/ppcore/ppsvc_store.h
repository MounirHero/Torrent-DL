#ifndef PPSVC_STORE_H
#define PPSVC_STORE_H
/* ppsvc_store.h - storage chiave/valore condiviso dei servizi.
 * Implementazione statica minimale: l'app puo' sostituirla mappando
 * get/set sul proprio layer di config (es. file in /data/ps_play/). */
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
int  ppsvc_store_set(const char *key, const char *value);
int  ppsvc_store_get(const char *key, char *out, size_t cap); /* PSPORT_OK, "" se assente */
int  ppsvc_store_del(const char *key);
#ifdef __cplusplus
}
#endif
#endif
