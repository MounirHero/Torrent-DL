/* pp_http_request_ex - a full HTTP request for the ppweb browser engine (b47): any method, the caller's headers
 * (Cookie, Content-Type, fetch() headers), the body, redirects followed, and back: the status, the body, the RAW
 * response headers (Set-Cookie for the cookie jar) and the final url after redirects. libcurl (already linked by the app,
 * OpenSSL + the CA bundle PS Play ships); gzip / deflate answers are decoded. 1 = an HTTP answer (any status), 0 = none. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <curl/curl.h>
static __thread long pphx_body_len = -1;   /* b51 */
#include "pp_http.h"

#define PPHX_MAX_BODY (32u << 20)
struct pphx_buf { char *p; size_t n, cap; int over; };
static size_t pphx_put(struct pphx_buf *b, const char *d, size_t n) {
    if (b->over) return n;
    if (b->n + n + 1 > PPHX_MAX_BODY) { b->over = 1; return 0; }   /* too big: stop */
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 65536;
        while (nc < b->n + n + 1) nc *= 2;
        char *np = (char *)realloc(b->p, nc);
        if (!np) return 0;
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->n, d, n); b->n += n; b->p[b->n] = 0;
    return n;
}
static size_t pphx_on_body(char *d, size_t s, size_t n, void *u) { return pphx_put((struct pphx_buf *)u, d, s * n); }
static size_t pphx_on_head(char *d, size_t s, size_t n, void *u) { pphx_put((struct pphx_buf *)u, d, s * n); return s * n; }

static int pphx_once(const char *method, const char *url, const char *extra_headers, const char *body,
                     pp_http_response *resp, char *err, size_t errsz, char *final_url, size_t final_sz, int verify) {
    CURL *c = curl_easy_init();
    if (!c) { if (err && errsz) snprintf(err, errsz, "curl init"); return -1; }
    struct pphx_buf bb = {0}, hb = {0};
    struct curl_slist *hl = NULL;
    if (extra_headers) {   /* "Name: value\r\n..." -> one entry each */
        const char *p = extra_headers;
        while (*p) {
            const char *e = strstr(p, "\r\n");
            size_t n = e ? (size_t)(e - p) : strlen(p);
            if (n) { char line[2048]; snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p); hl = curl_slist_append(hl, line); }
            if (!e) break;
            p = e + 2;
        }
    }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");   /* gzip / deflate, decoded */
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/1");
    if (access("/app0/assets/browser/res/ca-bundle.pem", R_OK) == 0) curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    if (method && strcmp(method, "GET") && strcmp(method, "POST")) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    if (body && (*body || pphx_body_len > 0)) { curl_easy_setopt(c, CURLOPT_POSTFIELDS, body); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, pphx_body_len >= 0 ? pphx_body_len : (long)strlen(body)); }   /* b51: binary bodies have a length */
    else if (method && !strcmp(method, "POST")) { curl_easy_setopt(c, CURLOPT_POSTFIELDS, ""); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, 0L); }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, pphx_on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &bb);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, pphx_on_head);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &hb);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0; char *eff = NULL; char *ct = NULL;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
    curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &ct);
    if (final_url && final_sz) snprintf(final_url, final_sz, "%s", eff ? eff : url);
    if (ct) snprintf(resp->ct, sizeof resp->ct, "%s", ct);
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK && !(rc == CURLE_WRITE_ERROR && bb.over)) {
        if (err && errsz) snprintf(err, errsz, "%s", curl_easy_strerror(rc));
        free(bb.p); free(hb.p);
        return (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE) ? -2 : -1;
    }
    resp->status = (int)code;
    resp->body = bb.p ? bb.p : (char *)calloc(1, 1);
    resp->body_len = bb.n;
    resp->headers = hb.p;
    resp->headers_len = hb.n;
    return 1;
}
/* b51: the next request's body length on this thread (a binary body - an uploaded file - can hold zero bytes) */
void pp_http_set_body_len(long n) { pphx_body_len = n; }
int pp_http_request_ex(const char *method, const char *url, const char *extra_headers, const char *body,
                       pp_http_response *resp, char *err, size_t errsz, char *final_url, size_t final_sz) {
    if (!resp || !url) return 0;
    memset(resp, 0, sizeof *resp);
    int r = pphx_once(method, url, extra_headers, body, resp, err, errsz, final_url, final_sz, 1);
    if (r == -2) {   /* the console's CA set does not know this site's chain: once more without verification (logged) */
        extern void pp_log_write(const char *, const char *, const char *, ...);
        pp_log_write("browser", "tls", "certificate not verified for %.120s - loaded without verification", url);
        memset(resp, 0, sizeof *resp);
        r = pphx_once(method, url, extra_headers, body, resp, err, errsz, final_url, final_sz, 0);
    }
    return r == 1 ? 1 : 0;
}

/* b47: timingsafe_bcmp (BSD) - the WebRTC data-channel library (libpsdc / usrsctp) needs it; the Northstar libraries that
 * provided it are gone */
int timingsafe_bcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    unsigned char d = 0;
    for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i];
    return d != 0;
}
