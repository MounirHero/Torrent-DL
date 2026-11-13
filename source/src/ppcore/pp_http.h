/*
 * pp_http.h — minimal blocking HTTP/1.1 client for ProsperoPlayer.
 *
 * http:// e https:// (TLS via mbedtls). Body risposta max 4 MB.
 * All functions are blocking and must be called from a worker thread.
 */
#ifndef PP_HTTP_H
#define PP_HTTP_H

#include <stddef.h>

typedef struct {
    int status;        /* HTTP status code, 0 on transport error */
    char *body;        /* malloc'd, NUL-terminated (may contain binary) */
    size_t body_len;
    char  *headers;     /* v100.40: header grezzi di risposta (malloc'd) */
    char   ct[128];     /* v101.75: content-type risposta (proxy analyzer) */
    size_t headers_len;
} pp_http_response;

/* v100.40: cerca un header di risposta (case-insensitive); 1 = trovato */
int pp_http_resp_header(const pp_http_response *resp, const char *name,
                        char *out, size_t outsz);

/*
 * Perform an HTTP request.
 *   method         "GET" or "POST"
 *   url            absolute http:// o https:// URL
 *   extra_headers  optional, e.g. "SOAPACTION: \"...\"\r\n" (may be NULL)
 *   body           optional request body (may be NULL)
 *   resp           output; body must be freed with pp_http_response_free()
 *   err/errsz      human readable error on failure
 * Returns 1 on HTTP-level success (any status), 0 on transport failure.
 */
int pp_http_request(const char *method, const char *url,
                    const char *extra_headers, const char *body,
                    pp_http_response *resp, char *err, size_t errsz);

/* v101.114: variante con URL finale post-redirect (final_url puo' essere NULL) */
int pp_http_request_ex(const char *method, const char *url,
                    const char *extra_headers, const char *body,
                    pp_http_response *resp, char *err, size_t errsz,
                    char *final_url, size_t final_sz);

void pp_http_response_free(pp_http_response *resp);

/* Streaming HTTP/HTTPS download straight to a file (no memory cap,
 * redirects followed). Blocking: call from a worker thread only.
 * Returns 0 on success, -1 on error (err optional). */
int pp_http_download_file(const char *url, const char *dest_path,
                          char *err, size_t errsz);

/* v77: fetch HTTP in buffer malloc dinamico (browser JS).
 * Ritorna 1 con *out/*out_len validi, -1 errore. Caller free(*out). */
int pp_web_fetch_dyn(const char *url, char **out, size_t *out_len);

/* v101.102: cookie jar (usato dal browser integrato) */
void pp_http_cookies_enable(int on);
int  pp_http_cookies_enabled(void);
int  pp_http_cookies_count(void);
void pp_http_cookies_clear(void);

/* Resolve possibly-relative ref against base URL into out (out_sz). */
void pp_http_resolve_url(const char *base, const char *ref,
                         char *out, size_t out_sz);

/* Parse "http://host[:port]/path" — port defaults to 80, path to "/". */
int pp_http_parse_url(const char *url, char *host, size_t host_sz,
                      int *port, char *path, size_t path_sz);

#endif
