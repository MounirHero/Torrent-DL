/* pp_resolver.h - API pubbliche del resolver mirror (v100.94) */
#ifndef PP_RESOLVER_H
#define PP_RESOLVER_H

/* v101.107: ordine ALLINEATO a pp_resolver.c (prima CAPTCHA/NEEDSBROWSER
 * erano scambiati rispetto all'implementazione: i caller interpretavano
 * male l'esito). PP_RES_ERR resta come alias legacy. */
typedef enum {
    PP_RES_OK = 0,
    PP_RES_CAPTCHA,
    PP_RES_NEEDSBROWSER,
    PP_RES_ERROR,
    PP_RES_DEAD
} pp_res_t;
#define PP_RES_ERR PP_RES_ERROR

pp_res_t pp_resolve(const char *url, char *out_direct, size_t ocap,
                    char *err, size_t ecap);
int pp_api_resolve(char *body, size_t blen, char *out, size_t ocap);


/* pp_fetch: HTTP GET in memoria (definita in pp_resolver.c, usa pp_http_request) */
pp_res_t pp_fetch(const char *url, char **out_body, size_t *out_len,
                  char *ctype, size_t ctcap);

#endif
