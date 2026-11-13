/*
 * pp_subtrans.h — traduzione automatica sottotitoli (v101.134).
 * Motore: endpoint HTTP pubblico Google Translate (client=gtx), nessuna
 * chiave. Richieste asincrone su worker thread: il draw del player resta
 * realtime e mostra l'originale finche' la traduzione non e' pronta.
 */
#ifndef PP_SUBTRANS_H
#define PP_SUBTRANS_H

#include <stddef.h>

/* indice della voce SET_ENUM "sub_trans" -> codice lingua ("" = OFF) */
const char *pp_subtrans_lang_code(void);
int         pp_subtrans_enabled(void);

/* accoda una richiesta di traduzione (no-op se OFF/gia' in cache) */
void pp_subtrans_request(const char *text);

/* 1 = traduzione pronta in out; 0 = non pronta (richiesta accodata) */
int  pp_subtrans_lookup(const char *text, char *out, size_t cap);

/* svuota cache e coda (cambio lingua / nuovo media) */
void pp_subtrans_reset(void);

#endif
