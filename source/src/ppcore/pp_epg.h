/*
 * pp_epg — guida programmi XMLTV per la sezione IPTV.
 *
 * Scarica un file XMLTV (anche .gz), tiene in memoria solo la finestra utile
 * (da due ore fa a due giorni avanti) e risponde alla domanda che serve alla
 * UI: cosa c'e' adesso su questo canale e cosa viene dopo.
 *
 * L'abbinamento canale-programmi usa l'attributo tvg-id dell'M3U, che e' lo
 * stesso identificatore usato in XMLTV. Se la playlist non lo espone si
 * ripiega sul nome del canale normalizzato.
 */
#ifndef PP_EPG_H
#define PP_EPG_H

#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0 mai caricata · 1 in corso · 2 pronta · 3 errore */
int  pp_epg_status(void);
void pp_epg_message(char *out, int cap);
int  pp_epg_programme_count(void);

/* Sorgente, persistita in /data/ps_play/epg.txt */
void pp_epg_load_config(void);
void pp_epg_set_url(const char *url);
const char *pp_epg_get_url(void);

/* Avvia scaricamento e parsing su un thread. 0 se e' partito. */
int  pp_epg_refresh(void);

/*
 * Programma in onda e successivo per un canale.
 * Ritorna 1 se ha trovato almeno il programma corrente.
 * progress_pct e mins_left valgono -1 quando non calcolabili.
 */
int  pp_epg_now_next(const char *tvg_id, const char *channel_name,
                     char *now_title, int now_cap,
                     char *next_title, int next_cap,
                     int *progress_pct, int *mins_left);

/* v8.17: programmes of a channel overlapping [from, to), sorted by start. Returns the count. */
typedef struct { long start, stop; char title[96]; } pp_epg_slot;
int pp_epg_schedule(const char *tvg_id, const char *channel_name, long from, long to,
                    pp_epg_slot *out, int max);

#ifdef __cplusplus
}
#endif
#endif /* PP_EPG_H */
