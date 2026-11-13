/*
 * pp_nanodns.h — DNS responder embedded (v101.123, stile Pegasus DL)
 *
 * Sostituisce lo spawn esterno di nanodns.elf via elfldr:9021 (fragile:
 * falliva silenziosamente su setup senza loader in ascolto -> il resolver
 * dava errore e il browser di sistema non si apriva mai).
 *
 * Thread UDP :53 in-process:
 *   - domini in override  -> risposta A 127.0.0.1 (relay capture :80/:443)
 *   - tutto il resto      -> proxy trasparente verso 1.1.1.1 / 8.8.8.8
 * Se la porta 53 e' gia' occupata (nanodns esterno attivo) il capture
 * continua comunque: ensure() ritorna 1 e non e' fatale.
 */
#ifndef PP_NANODNS_H
#define PP_NANODNS_H

#ifdef __cplusplus
extern "C" {
#endif

#define PP_NANODNS_MAX_DOMAINS 16

/* Avvia il thread DNS se non gia' attivo.
 *  0 = bind ok, siamo noi il DNS
 *  1 = porta 53 occupata da altri (nanodns esterno): non fatale
 * -1 = errore grave */
int  pp_nanodns_ensure(void);

/* true se il thread e' attivo e in ascolto */
int  pp_nanodns_running(void);

/* Sostituisce l'insieme dei domini overriddati (case-insensitive;
 * match esatto o sottodominio). n <= PP_NANODNS_MAX_DOMAINS. */
void pp_nanodns_set_overrides(const char *const *domains, int n);

/* Svuota gli override (il forwarding resta attivo) */
void pp_nanodns_clear_overrides(void);

/* Ferma il thread (non necessario: vive quanto l'app, come Pegasus) */
void pp_nanodns_stop(void);

#ifdef __cplusplus
}
#endif
#endif /* PP_NANODNS_H */
