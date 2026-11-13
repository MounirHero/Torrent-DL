/*
 * pp_webui — telecomando web integrato.
 *
 * Un piccolo server HTTP sulla console: dal telefono apri l'indirizzo
 * mostrato in Impostazioni e incolli magnet o URL usando la tastiera del
 * telefono invece del pad. Da li' si controlla anche la riproduzione.
 *
 * Volutamente su socket BSD e non su libmicrohttpd: la superficie usata e'
 * minima (una manciata di GET), e cosi' non si aggiunge una dipendenza al
 * link solo per servire una pagina.
 *
 * Il server gira su un thread proprio e non tocca mai lo stato del player:
 * accoda comandi che il ciclo principale ritira con pp_webui_poll().
 */
#ifndef PP_WEBUI_H
#define PP_WEBUI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PP_WEBUI_PORT 2124
/* v101.97: il secondo server (browser-remote) stava bindando la STESSA
 * porta 2124 del WebUI principale -> bind fallito in silenzio, server mai
 * attivo. Ora ha una porta dedicata. */
#define PP_WEBUI_BROWSER_PORT 2125

typedef enum {
    PP_WEBUI_CMD_NONE   = 0,
    PP_WEBUI_CMD_PLAY   = 1,   /* arg = url http/https                */
    PP_WEBUI_CMD_MAGNET = 2,   /* arg = magnet */
    PP_WEBUI_CMD_PAUSE  = 3,
    PP_WEBUI_CMD_STOP   = 4,
    PP_WEBUI_CMD_SEEK   = 5,   /* arg = secondi relativi, es. "-10"   */
    PP_WEBUI_CMD_HOME   = 6,
    PP_WEBUI_CMD_STREMIO_ADDON = 7,
    PP_WEBUI_CMD_M3U_URL = 9,
    PP_WEBUI_CMD_EPG_URL = 10,
    PP_WEBUI_CMD_OPENSUB_KEY = 11,
    PP_WEBUI_CMD_RELOAD_IPTV = 12,
    PP_WEBUI_CMD_RELOAD_ADDONS = 13,
    PP_WEBUI_CMD_DLNA_SCAN = 14,
    PP_WEBUI_CMD_SELF_RELAUNCH = 15   /* b65: close PS Play for a .ffpkg remount */
} pp_webui_cmd_type;

typedef struct {
    int  type;
    char arg[2048];
} pp_webui_cmd;

int  pp_webui_start(int port);
void pp_webui_stop(void);
int  pp_webui_running(void);
/* "http://192.168.1.20:2124" oppure stringa vuota se non attivo */
const char *pp_webui_url(void);

/* Ritira il prossimo comando in coda. 1 se ce n'era uno, 0 altrimenti. */
int  pp_webui_poll(pp_webui_cmd *out);

/* Stato mostrato nella pagina; va chiamata dal ciclo di disegno. */
void pp_webui_set_status(const char *title, int playing,
                         double position, double duration);

/* IP locale della console (per QR code / pagina /send). 0 = ok. */
int  pp_webui_local_ip(char *out, size_t outsz);

/* v101.97: coda comandi CONDIVISA — usata anche dal server browser-remote
 * (pp_webui_browser.c) cosi' i suoi comandi (magnet, m3u, addon...) vengono
 * ritirati dall'unico pp_webui_poll() del main loop. Prima il secondo
 * server accodava in una coda statica propria che nessuno svuotava. */
void pp_webui_push_cmd(int type, const char *arg);
/* Stato riproduzione corrente (per il /status del server secondario). */
void pp_webui_get_status(char *title, size_t tsz, int *playing,
                         double *position, double *duration);

/* Server secondario (browser-remote), porta PP_WEBUI_BROWSER_PORT. */
int  pp_webui_browser_start(int port);
void pp_webui_browser_stop(void);
int  pp_webui_browser_running(void);

/* v8.14: phone companion */
void pp_webui_set_now(const char *title, const char *url, int pos, int dur, int playing);
void pp_webui_push_event(const char *text);
int pp_webui_take_text(char *out, int cap);
void pp_webui_set_form(const char *json);  /* v10.02: the console's active sign-in form (JSON) for /login */
int pp_webui_take_form(char *out, int cap); /* v10.02: values sent from /login, separated by 0x1F */
void pp_webui_set_clip(const char *text); /* v8.24 */

#ifdef __cplusplus
}
#endif
#endif /* PP_WEBUI_H */
