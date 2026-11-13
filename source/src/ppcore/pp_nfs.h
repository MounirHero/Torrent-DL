/* v8.52: NAS folders over NFS (libnfs). root = "nfs://host[:port]/export", rel = path inside it */
#ifndef PP_NFS_H
#define PP_NFS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int pp_nfs_list(const char *root, const char *rel, char *json, size_t cap);
int pp_nfs_size(const char *root, const char *rel, long long *size_out);
int pp_nfs_send(const char *root, const char *rel, int sock, long long r0, long long r1);
int pp_nfs_put(const char *root, const char *rel, const char *local, volatile long long *done); /* v8.71 */
#ifdef __cplusplus
}
#endif
#endif
