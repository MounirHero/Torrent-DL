/*
 * pp_log.h — logcat di PSPlay: un file di log SEPARATO per ogni pagina
 * (schermata) e tracciamento per funzione, in /data/ps_play/logs/.
 *
 * Ogni pagina ha il suo file:  /data/ps_play/logs/<pagina>.log
 * Le transizioni di schermata finiscono in: ui_screens.log
 * Rotazione automatica: oltre 256KB il file diventa <pagina>.old.log.
 *
 * Uso:
 *   PLOG("iptv", "canale %d avviato", idx);          // log nella pagina
 *   PLOG_ENTER("iptv");  ...  PLOG_EXIT("iptv");     // trace funzione
 *   pp_log_screen("SCREEN_IPTV");                    // cambio schermata
 *
 * Thread-safe, mai bloccante oltre la scrittura del file (append).
 */
#ifndef PP_LOG_H
#define PP_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* pagine/schermate note (stringa libera comunque ammessa) */
#define PP_LOG_HOME      "home"
#define PP_LOG_MEDIA     "media"
#define PP_LOG_PLAYER    "player"
#define PP_LOG_IPTV      "iptv"
#define PP_LOG_DOWNLOADS "downloads"
#define PP_LOG_TORRENT   "torrent"
#define PP_LOG_EMU       "emulatori"
#define PP_LOG_SHOP      "shop"
#define PP_LOG_BROWSER   "browser"
#define PP_LOG_SETTINGS  "settings"
#define PP_LOG_WEBUI     "webui"
#define PP_LOG_RESOLVER  "resolver"
#define PP_LOG_CFPROXY   "cfproxy"
#define PP_LOG_DLNA      "dlna"
#define PP_LOG_PAYLOAD   "payload"
#define PP_LOG_FILES     "files"
#define PP_LOG_NET       "network"

/* scrive una riga: [HH:MM:SS.mmm] [funzione] messaggio */
void pp_log_write(const char *page, const char *fn, const char *fmt, ...);

/* v101.102: log con livello D/I/W/E: [HH:MM:SS.mmm] [L] [funzione] messaggio.
 * Le righe di livello E vengono duplicate anche in errors.log, così tutti
 * gli errori dell'app si leggono in un unico file. */
void pp_log_level(const char *page, const char *fn, char level, const char *fmt, ...);

/* trace entrata/uscita funzione */
void pp_log_fn_enter(const char *page, const char *fn);
void pp_log_fn_exit(const char *page, const char *fn);

/* transizione di schermata UI (log dedicato ui_screens.log) */
void pp_log_screen(const char *from, const char *to);

/* svuota tutti i log (chiamato da settings/clear) */
void pp_log_clear_all(void);

#define PLOG(page, ...)      pp_log_write(page, __func__, __VA_ARGS__)
#define PLOG_ENTER(page)     pp_log_fn_enter(page, __func__)
#define PLOG_EXIT(page)      pp_log_fn_exit(page, __func__)
#define PLOGD(page, ...)     pp_log_level(page, __func__, 'D', __VA_ARGS__)
#define PLOGI(page, ...)     pp_log_level(page, __func__, 'I', __VA_ARGS__)
#define PLOGW(page, ...)     pp_log_level(page, __func__, 'W', __VA_ARGS__)
#define PLOGE(page, ...)     pp_log_level(page, __func__, 'E', __VA_ARGS__)

#ifdef __cplusplus
}
#endif
#endif /* PP_LOG_H */
