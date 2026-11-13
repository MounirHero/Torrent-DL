/* pp_autoextract.h — estrazione automatica post-download per PSPlay
 * Dopo ogni download completato: .7z/.zip -> estrai ISO+CUE, .chd -> ISO grezza,
 * poi elimina l'archivio. Richiede: 7z (o 7zz) e chdman nel PATH della sandbox/daemon. */
#ifndef PP_AUTOEXTRACT_H
#define PP_AUTOEXTRACT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PP_AX_OK_REMOVED   = 0, /* estratto, archivio eliminato */
    PP_AX_OK_RAW       = 1, /* gia' iso/img/bin: niente da fare */
    PP_AX_ERR_TOOL     = 2, /* 7z/chdman mancanti */
    PP_AX_ERR_EXTRACT  = 3, /* estrazione fallita, archivio conservato */
    PP_AX_ERR_OUTPUT   = 4, /* output vuoto/mancante, archivio conservato */
    PP_AX_ERR_ARGS     = 5
} pp_ax_result;

/* Processa un file appena scaricato.
 * src: path completo del file scaricato ("/mnt/usb0/ps play/downloads/x.7z")
 * dest_dir: directory di destinazione ISO (NULL = stessa di src)          */
pp_ax_result pp_autoextract_process(const char *src, const char *dest_dir);

/* Come sopra ma invoca lo script autoextract.sh (fallback se non hai 7z/chdman
 * linkati in-app: li chiama il daemon/PC). dst_status: buffer >=32B opzionale. */
pp_ax_result pp_autoextract_via_script(const char *script_path,
                                       const char *src,
                                       const char *dest_dir,
                                       char *dst_status /*out, opt*/);
#ifdef __cplusplus
}
#endif
#endif
