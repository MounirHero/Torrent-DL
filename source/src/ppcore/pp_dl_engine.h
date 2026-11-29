/*
 * pp_dl_engine.h — Motore download in background unificato (PSPlay 3.0)
 *
 * Coda globale di download HTTP/HTTPS con:
 *  - streaming su file (niente buffering in RAM)
 *  - pausa / resume (HTTP Range)
 *  - cancellazione con pulizia file parziale
 *  - persistenza coda su /data/ps_play/download/queue.db
 *    (i download interrotti ripartono al riavvio dell'app)
 *  - eventi di completamento per toast / rescan
 */
#ifndef PP_DL_ENGINE_H
#define PP_DL_ENGINE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PP_DL_MAX_ITEMS 12

enum {
    PP_DL_QUEUED = 0,
    PP_DL_ACTIVE = 1,
    PP_DL_PAUSED = 2,
    PP_DL_DONE = 3,
    PP_DL_ERROR = 4,
    PP_DL_CANCELED = 5
};

typedef struct {
    int   id;
    int   state;
    char  url[1024];
    char  dest[512];       /* path completo del file di destinazione */
    char  label[128];      /* nome mostrato nell'overlay */
    long  total;           /* -1 = sconosciuto */
    long  have;            /* byte scaricati */
    float kbps;            /* velocita' istantanea */
    char  err[96];
    char  source[16];      /* STORE/CATALOG/TORRENT/BROWSER/PHONE/CONSOLE... */
    long long elapsed_s;   /* Torrent & DL: time spent downloading it, over restarts too */
} pp_dl_info;

void pp_dl_set_speed_cap(int kbps);
void pp_dl_set_max_active(int n);

void pp_dl_engine_init(void);
/* Torrent & DL: the queue file of this engine (before pp_dl_engine_init); import_from, if given, is read once - only
 * the downloads added from the web panel or the app - while the file does not exist yet. */
void pp_dl_set_queue_file(const char *path, const char *import_from);
/* Torrent & DL: connections per file (1-16): a big file from a server that answers ranges comes down in that many parts at once */
void pp_dl_set_connections(int n);
void pp_dl_engine_shutdown(void);

/* Aggiunge un download. dest_dir deve esistere (viene creata se possibile).
 * Ritorna id >= 0 oppure -1 se la coda e' piena / URL invalido. */
int  pp_dl_add(const char *url, const char *dest_dir, const char *label);
int  pp_dl_add_named(const char *url, const char *dest_dir, const char *fname, const char *label);
/* API master: source = badge sorgente mostrato nella pagina Downloads;
 * resolve_page = 1 se l'URL e' una pagina di hosting da cui estrarre
 * automaticamente il link diretto al file finale prima di scaricare. */
int  pp_dl_add_ex(const char *url, const char *dest_dir, const char *fname,
                  const char *label, const char *source, int resolve_page);

/* Torrent & DL: every link is a download, whatever its name or type. With this on, a link is a hosting page to
 * resolve only when its server answers with a web page (the extension in the URL decides nothing), a page nobody
 * can turn into a file is saved as the page it is, and a full list drops its oldest finished entry instead of
 * refusing a new download. Off by default: PS Play keeps its behaviour. */
void pp_dl_set_accept_any(int on);
/* Torrent & DL: who unlocks a hoster's page before anything else (its cloud accounts); NULL = nobody. 0 = out is the file. */
void pp_dl_set_unlocker(int (*fn)(const char *, char *, size_t));
/* A file that reached the console another way (sent from the web panel), listed as a finished download.
 * dest = the complete file. Returns its id, or -1 when the list has no place. */
int  pp_dl_add_finished(const char *dest, const char *label, const char *source);

void pp_dl_pause(int id);
void pp_dl_resume(int id);
void pp_dl_cancel(int id);   /* ferma ed elimina il file parziale */
void pp_dl_remove(int id);   /* rimuove dalla lista (solo done/error/canceled) */
void pp_dl_clear_finished(void);

/* Copia lo snapshot della coda. Ritorna il numero di elementi. */
int  pp_dl_list(pp_dl_info *out, int max);

int  pp_dl_active_count(void);   /* queued + active */

/* v7.78: download di un servizio esterno (ppdl, in background) mostrati e comandati come i
 * locali. list riempie out con id gia' spostati di PP_DL_REMOTE_BASE; cmd riceve il verbo
 * (PAUSE, RESUME, CANCEL, REMOVE, CLEAR) e l'id del servizio; active conta in coda + attivi.
 * Le funzioni devono essere rapide (dati in cache): si chiamano dal thread dell'interfaccia. */
#define PP_DL_REMOTE_BASE 100000
void pp_dl_set_remote(int (*list)(pp_dl_info *out, int max), void (*cmd)(const char *verb, int id),
                      int (*active)(void));
int  pp_dl_busy(void);           /* 1 se almeno un download attivo */

/* Eventi per toast: ritorna 1 e riempie msg se c'e' un evento nuovo
 * ("DONE: label" / "FAIL: label"). Da chiamare nel main loop. */
int  pp_dl_poll_event(char *msg, size_t msg_sz);

/* Cartella download di default dell'app */
const char *pp_dl_default_dir(void);

#ifdef __cplusplus
}
#endif

#endif
