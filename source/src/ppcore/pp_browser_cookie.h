/*
 * pp_browser_cookie.h — Cattura cookie cf_clearance dal processo WebKit PS5
 *
 * Meccanismo ispirato a Pegasus DL (reverse-engineered da pegasus_dl.elf):
 *   1. Trova il PID del processo WebKit via sysctl KERN_PROC
 *   2. Usa mdbg_memop (syscall 573) per leggere le regioni leggibili della RAM del browser
 *   3. Scansiona in cerca di "cf_clearance=", "__cf_bm=", User-Agent del browser
 *   4. Fa un auth-replay HTTPS verso l'host originale con quei cookie e quell'UA,
 *      seguendo i redirect, fino a una risposta con Content-Disposition o
 *      application/octet-stream -> URL finale del file
 *
 * C99 + pthread, mdbg_memop disponibile nel contesto payload PS5 (root).
 */
#ifndef PP_BROWSER_COOKIE_H
#define PP_BROWSER_COOKIE_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

void pp_bck_start(void);
void pp_bck_stop(void);
int  pp_bck_running(void);

int  pp_bck_get_cf_clearance(char *out, size_t cap);
int  pp_bck_get_cf_bm(char *out, size_t cap);
int  pp_bck_get_cookie_header(char *out, size_t cap);
int  pp_bck_get_user_agent(char *out, size_t cap);
int  pp_bck_get_link(char *out, size_t cap); /* v8.45: download link that appeared after the first pass */

/* auth replay: GET all'URL con i cookie del browser, segue i redirect fino al
 * link al file. Ritorna 0 e scrive out_url; <0 se fallisce. Max ~30 s. */
int  pp_bck_resolve_url(const char *url, char *out_url, size_t cap);
int  pp_bck_close_browser(void); /* v1.005: close the system browser after capturing the link */

typedef struct {
    unsigned long long passes;
    unsigned long long bytes_scanned;
    unsigned long long hits;
    unsigned long long failed_reads;
    int has_cf_clearance;
    int has_cf_bm;
    int has_cookie;
    int has_user_agent;
} pp_bck_stats_t;
void pp_bck_get_stats(pp_bck_stats_t *s);

#ifdef __cplusplus
}
#endif
#endif
