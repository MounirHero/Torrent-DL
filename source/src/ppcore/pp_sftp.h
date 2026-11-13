/* v8.53: SFTP folders (libssh2). URL: sftp://user[:pass]@host[:port][/path] */
#ifndef PP_SFTP_H
#define PP_SFTP_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int pp_sftp_parse(const char *url, char *user, char *pass, char *host, int *port, char *path);
int pp_sftp_list(const char *url, char *json, size_t cap);
int pp_sftp_size(const char *url, long long *size_out);
int pp_sftp_send(const char *url, int sock, long long r0, long long r1);
int pp_sftp_put(const char *url, const char *local, volatile long long *done); /* v8.71 */
#ifdef __cplusplus
}
#endif
#endif
