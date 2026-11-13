/* v8.32: free/total space of a mount, without the statvfs() import that crashes on the PS5 */
#ifndef PP_DISK_H
#define PP_DISK_H
#ifdef __cplusplus
extern "C" {
#endif
/* 0 = ok; -1 = unknown (no statfs available, or implausible values) */
int pp_disk_space(const char *path, unsigned long long *free_bytes, unsigned long long *total_bytes);
#ifdef __cplusplus
}
#endif
#endif
