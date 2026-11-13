/*
 * pp_capture.h — Browser-assisted download capture per PSPlay (PS5)
 *
 * Flusso: registra override DNS su nanoDNS -> (ri)avvia nanoDNS ->
 * utente apre la pagina provider nel browser (sistema o WebKit PSPlay) ->
 * il click sul download risolve il dominio file verso 127.0.0.1 ->
 * listener locale cattura URL completo (path+token firmati) ->
 * PSPlay scarica il file col suo download manager.
 *
 * Indipendente dal resto del sorgente: unico punto di integrazione e'
 * pp_capture_spawn_payload() da collegare al payload manager esistente.
 */
#ifndef PP_CAPTURE_H
#define PP_CAPTURE_H

#ifdef __cplusplus
extern "C" {
#endif

#define PP_CAPTURE_MAX_DOMAINS   8
#define PP_CAPTURE_URL_MAX       2048
#define PP_CAPTURE_LOG           "/data/ps_play/logs/capture.log"
#define PP_CAPTURE_NANODNS_INI   "/data/nanodns/nanodns.ini"
#define PP_CAPTURE_NANODNS_ELF   "/data/ps_play/payloads/nanodns.elf"
#define PP_CAPTURE_LISTEN_PORT   80   /* richiede root (payloads: ok) */

/* Avvia il flusso di cattura per uno o piu' domini file-host.
 * Ferma nanoDNS se attivo, riscrive gli override, (ri)avvia nanoDNS,
 * avvia il listener locale. Restituisce 0 ok, <0 errore. */
int  pp_capture_start(const char *const *domains, int n_domains);

/* Restituisce URL catturato (static buffer) o NULL se ancora niente.
 * Chiamare a polling ogni 250-500ms dal thread UI. */
const char *pp_capture_poll(void);

/* Conclude il flusso: ferma listener, rimuove gli override da nanodns.ini.
 * Dopo stop() il download dell'URL catturato risolve DNS normalmente. */
void pp_capture_stop(void);

/* true se il listener e' attivo */
int  pp_capture_running(void);
void pp_capture_set_target(const char *dir, const char *title);
void pp_capture_launch_browser(const char *url);
/* v101.123: lancio browser di sistema stile Pegasus DL (user-service
 * guard + validazione + error log). Usare questo ovunque. */
int  pp_sysbrowser_open(const char *url);
const char *pp_capture_target_dir(void);
const char *pp_capture_target_title(void);

/* ---- unico hook da collegare al payload manager di PSPlay --------------
 * Deve lanciare l'ELF payload indicato (stesso meccanismo usato dalla
 * pagina Payload / autoloader esistente). Se gia' implementato altrove,
 * #define PP_CAPTURE_SPAWN_EXTERN per fornirla esternamente. */
#ifndef PP_CAPTURE_SPAWN_EXTERN
int  pp_capture_spawn_payload(const char *elf_path); /* da implementare: 0 ok */
#endif

/* kill helper: termina nanoDNS se in esecuzione (via shsrv/killall o
 * payload manager). Ritorna 0 anche se non attivo. */
int  pp_capture_kill_nanodns(void);

#ifdef __cplusplus
}
#endif
#endif /* PP_CAPTURE_H */
