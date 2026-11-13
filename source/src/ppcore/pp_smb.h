/* v8.49: PC and NAS shared folders over SMB2/3 (libsmb2). URL: smb://[user[:pass]@]host/share[/path] */
#ifndef PP_SMB_H
#include <stddef.h>
#define PP_SMB_H
#ifdef __cplusplus
extern "C" {
#endif
int pp_smb_list(const char *url, char *json, size_t cap);                       /* entries as JSON */
int pp_smb_size(const char *url, long long *size_out);                         /* file size */
int pp_smb_send(const char *url, int sock, long long r0, long long r1);       /* stream a byte range */
int pp_smb_put(const char *url, const char *local, volatile long long *done); /* v8.71: write a file */
#ifdef __cplusplus
}
#endif
#endif
