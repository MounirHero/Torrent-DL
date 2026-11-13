/*
 * pp_cfproxy.h — Reverse proxy locale per bypass Cloudflare/JS-wall
 *
 * Flusso (resolver shop lato console):
 *   1. pp_cfproxy_start(page_url): override nanodns per l'host ->
 *      127.0.0.1, listener reverse-proxy su 127.0.0.1:80.
 *   2. L'utente apre pp_cfproxy_open_url() nel browser di sistema PS5
 *      (WebKit): la pagina challenge Cloudflare viene inoltrata cosi'
 *      com'e' e il browser la risolve nativamente (JS reale).
 *   3. Il proxy osserva il traffico: Set-Cookie accumulati in un jar,
 *      User-Agent del browser memorizzato. Alla comparsa di
 *      cf_clearance -> stato PP_CFP_CLEARANCE.
 *   4. Le pagine successive (post-challenge) continuano a transitare:
 *      appena una risposta e' un file (Content-Disposition, octet-stream,
 *      estensione nota) l'URL completo (token firmati inclusi) viene
 *      catturato -> stato PP_CFP_DONE.
 *   5. Il download engine chiama pp_cfproxy_headers_for(host,...) per
 *      iniettare Cookie (cf_clearance ecc.) e User-Agent del browser
 *      nella richiesta HTTP diretta: il server vede la stessa sessione
 *      che ha superato la challenge.
 *
 * Listener solo su 127.0.0.1 (come pp_capture). Porta 80 richiede il
 * contesto payload (root), gia' vero per PSPlay.
 */
#ifndef PP_CFPROXY_H
#define PP_CFPROXY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PP_CFP_IDLE = 0,    /* non attivo */
    PP_CFP_WAIT,        /* attivo, in attesa che il browser apra la pagina */
    PP_CFP_CLEARANCE,   /* cf_clearance / cookie di clearance rilevato */
    PP_CFP_DONE,        /* URL file finale catturato */
    PP_CFP_ERROR        /* errore (bind, dns, spawn...) */
} pp_cfp_state_t;

/* Avvia il proxy per la pagina protetta indicata.
 * 0 ok; <0 errore (vedi log /data/ps_play/logs/webui_error.log). */
int pp_cfproxy_start(const char *page_url);

/* Stato corrente (thread-safe). */
pp_cfp_state_t pp_cfproxy_state(void);

/* Nome leggibile dello stato ("idle","wait","clearance","done","error"). */
const char *pp_cfproxy_state_name(void);

/* URL da aprire nel browser di sistema (http://host/path via override).
 * Buffer statico, valido finche' il proxy e' attivo. NULL se idle. */
const char *pp_cfproxy_open_url(void);

/* URL file catturato (stato DONE). Buffer statico. NULL se non catturato. */
const char *pp_cfproxy_captured_url(void);

/* Ferma il proxy e libera la porta 80. Gli override nanodns restano
 * fino al prossimo restart di nanodns (come pp_capture). */
void pp_cfproxy_stop(void);

int pp_cfproxy_running(void);

/* v101.101: titolo/label associato alla sessione (es. nome gioco shop),
 * usato come label del download quando il link viene catturato. */
void pp_cfproxy_set_title(const char *title);
const char *pp_cfproxy_title(void);
/* v101.135: destinazione download + titolo (shop) */
void pp_cfproxy_set_target(const char *dir, const char *title);
const char *pp_cfproxy_target_dir(void);

/* Compone gli header da iniettare nelle richieste dirette verso host:
 * "User-Agent: <ua browser>\r\nCookie: <jar>\r\n" (Cookie omesso se jar
 * vuoto). Ritorna 1 se ha scritto qualcosa, 0 se nessuna sessione per
 * quell'host (match esatto o sottodominio). */
int pp_cfproxy_headers_for(const char *host, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif /* PP_CFPROXY_H */
