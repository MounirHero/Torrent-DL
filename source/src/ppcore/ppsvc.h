#ifndef PPSVC_H
#define PPSVC_H
/* ppsvc.h - astrazione servizio streaming condivisa per PSPlay. C99.
 *
 * Tutte le piattaforme (Xtream, Nuvio/Stremio, Jellyfin, Emby, Kodi)
 * espongono la STESSA interfaccia: stesso layout UI (sidebar movies/series/
 * iptv, griglia poster, settings, login) popolato in base al servizio.
 *
 * Un servizio dichiara:
 *  - info: nome, capabilities (quali sezioni della sidebar mostrare)
 *  - settings_defs: schema voci settings (= anche campi del form login,
 *    quelli con in_login=1)
 *  - login / list / stream: logica di collegamento ai moduli pp_*
 */

#ifdef __cplusplus
extern "C" {
#endif

#include "psport_common.h"

/* sezioni sidebar */
#define PPSVC_CAP_MOVIES 1
#define PPSVC_CAP_SERIES 2
#define PPSVC_CAP_IPTV   4

typedef struct {
    const char *service_id;    /* "xtream", "nuvio", ... */
    const char *display_name;  /* "Xtream Codes" */
    unsigned caps;             /* bitmask PPSVC_CAP_* */
    int needs_login;           /* 1 = mostra pagina login prima della home */
} ppsvc_service_info;

/* item universale della griglia */
typedef struct {
    char id[80];
    char title[256];
    char poster_url[1600];
    char subtitle[256];      /* anno / genere / gruppo canale */
    int  is_container;       /* 1 = categoria/stagione: OK = apri */
    char description[1024];  /* trama/descrizione (pagina info) */
    long long resume_ms;     /* 0 = mai visto */
    long long duration_ms;
} ppsvc_item;

/* link riproducibile (popup "opzioni link") */
typedef struct {
    char label[256];         /* "1080p HLS", "TS", "Direct"... */
    char url[2048];
    int  is_torrent;         /* 1 = url e' magnet/hash, serve motore torrent */
    int  is_cast_only;       /* 1 = riproducibile solo dal backend remoto */
} ppsvc_link;

typedef enum {
    PPSVC_SET_STRING = 0,
    PPSVC_SET_INT,
    PPSVC_SET_BOOL,
    PPSVC_SET_CHOICE,
    PPSVC_SET_PASSWORD,   /* input mascherato */
    PPSVC_SET_ACTION      /* bottone (es "Disconnetti") */
} ppsvc_set_type;

#define PPSVC_MAX_CHOICES 8
typedef struct {
    const char *key;        /* es "host", "prefer_format" */
    const char *label;      /* es "Server" */
    ppsvc_set_type type;
    const char *choices[PPSVC_MAX_CHOICES];
    int n_choices;
    const char *def;
    int in_login;           /* 1 = campo richiesto anche nel form login */
} ppsvc_setting_def;

typedef struct ppsvc_service ppsvc_service;
struct ppsvc_service {
    ppsvc_service_info info;

    /* autenticazione: creds = oggetto JSON con i campi in_login compilati
     * ({"host":"...","port":"...","username":"...","password":"..."}).
     * Salva sessione internamente (settings "session_token" o statico). */
    int (*login)(ppsvc_service *svc, psport_http *http,
                 const char *creds_json, char *err, size_t err_cap);

    /* browse sezione: section = "movies"|"series"|"iptv".
     * parent_id NULL = radice. Convenzione id contenitori: "cat:<id>",
     * "view:<id>", "show:<id>", "season:<id>", "group:<id>".
     * Ritorna pagina di item; *has_more=1 se ne esistono altri (lazy fetch).
     * out malloc'd. */
    int (*list)(ppsvc_service *svc, psport_http *http,
                const char *section, const char *parent_id,
                const char *search, int start, int limit,
                ppsvc_item **out, int *count, int *has_more);

    /* elenco link riproducibili per un item foglia (popup opzioni link).
     * Puo' essere NULL: in tal caso l'UI usa stream_url direttamente.
     * out malloc'd. */
    int (*list_links)(ppsvc_service *svc, psport_http *http,
                      const ppsvc_item *item, ppsvc_link **out, int *count);

    /* URL diretto (fallback quando list_links e' NULL). */
    int (*stream_url)(ppsvc_service *svc, psport_http *http,
                      const ppsvc_item *item,
                      char *out, size_t cap, int *is_hls_hint);

    /* descrizione estesa per la pagina info (puo' essere NULL). */
    int (*meta)(ppsvc_service *svc, psport_http *http,
                const ppsvc_item *item,
                char *description, size_t desc_cap, long long *duration_ms);

    /* settings schema + storage (chiave/valore persistente, app-side) */
    const ppsvc_setting_def *(*settings_defs)(int *count);
    int (*get_setting)(const char *key, char *out, size_t cap);
    int (*set_setting)(const char *key, const char *value);
    int (*logout)(ppsvc_service *svc);

    void *userdata;
};

/* istanze built-in (una per piattaforma) */
ppsvc_service *ppsvc_get_xtream(void);
ppsvc_service *ppsvc_get_nuvio(void);
ppsvc_service *ppsvc_get_jellyfin(void);
ppsvc_service *ppsvc_get_emby(void);      /* stesso protocollo di Jellyfin */
ppsvc_service *ppsvc_get_kodi(void);

/* lista tutti i servizi registrati */
int ppsvc_registry(ppsvc_service ***out, int *count);

#ifdef __cplusplus
}
#endif
#endif /* PPSVC_H */
