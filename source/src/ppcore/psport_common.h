#ifndef PSPORT_COMMON_H
#define PSPORT_COMMON_H
/* psport_common.h - modulo comune per i client PSPlay (C99, nessuna dipendenza
 * tranne cJSON per il parsing. L'HTTP e' fornito dall'app tramite vtable. */

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

typedef enum {
    PSPORT_OK       =  0,
    PSPORT_ERR_HTTP = -1,
    PSPORT_ERR_JSON = -2,
    PSPORT_ERR_AUTH = -3,
    PSPORT_ERR_MEM  = -4,
    PSPORT_ERR_ARG  = -5
} psport_err;

typedef struct {
    const char *key;
    const char *value;
} psport_hdr;

/* Backend HTTP: da implementare in PSPlay usando pp_fetch / httpGet oppure
 * libcurl. get/post allocano *out_body con malloc (NUL-terminated); il
 * chiamante libera sempre con free(). *http_status riceve il codice HTTP
 * (0 se connessione fallita). */
typedef struct psport_http psport_http;
struct psport_http {
    int (*get)(psport_http *h, const char *url,
               const psport_hdr *hdrs, int n_hdrs,
               long timeout_ms, char **out_body, long *http_status);
    int (*post)(psport_http *h, const char *url,
                const psport_hdr *hdrs, int n_hdrs,
                const char *body, long timeout_ms,
                char **out_body, long *http_status);
    void *userdata;
};

/* ---------- helper condivisi (implementati in psport_common.c) ---------- */

/* percent-encode per query string (RFC3986, safe = unreserved). malloc'd. */
char *psport_url_escape(const char *s);

/* costruisce "scheme://host[:port][/path][?query]". query gia' escaped o NULL. malloc'd. */
char *psport_url_build(const char *scheme, const char *host, int port,
                       const char *path, const char *query);

char *psport_strdup(const char *s);

/* accessori ""-safe / fallback-safe su cJSON (accettano void* per non
 * richiedere cJSON.h nelle API pubbliche) */
const char *psport_json_str(void *cjson_item);
long long   psport_json_num(void *cjson_item, long long fallback);

/* scrive in out l'header "Authorization: Basic <b64(user:pass)>". 0 = ok. */
int psport_basic_auth_hdr(char *out, size_t cap, const char *user, const char *pass);

/* ritorna 1 se la stringa e' vuota o NULL */
int psport_is_empty(const char *s);

#ifdef __cplusplus
}
#endif
#endif /* PSPORT_COMMON_H */
