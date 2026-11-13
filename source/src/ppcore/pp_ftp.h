/* v8.51: remote FTP folders (libcurl). Same JSON as pp_smb_list. */
#ifndef PP_FTP_H
#define PP_FTP_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int pp_ftp_list(const char *url, char *json, size_t cap);
void pp_ftp_url_escape(const char *in, char *out, size_t cap); /* path part: spaces -> %20 ... */
int pp_ftp_parse_line(const char *line, char *name, size_t ncap, int *is_dir, unsigned long long *size);
int pp_ftp_put(const char *url, const char *local, volatile long long *done); /* v8.71 */
int pp_ftp_get(const char *url, const char *local, volatile long long *done); /* v8.75: download a file */
#ifdef __cplusplus
}
#endif
#endif
