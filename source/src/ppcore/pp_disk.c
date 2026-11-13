/*
 * v8.32: disk space without statvfs().
 * statvfs() is declared by the SDK in libSceLibcInternal but is not there on the console: calling
 * it jumped to an invalid address (all the Shop crashes). statfs() is a kernel call: look it up at
 * runtime in the kernel libraries; if it is not found, say "unknown" instead of crashing.
 * struct statfs (FreeBSD 11 and 12 agree on the start): u32 version, u32 type, u64 flags,
 * u64 bsize @16, u64 iosize @24, u64 blocks @32, u64 bfree @40, i64 bavail @48.
 */
#include "pp_disk.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>

int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, void *opt, int *res);
int sceKernelDlsym(int handle, const char *symbol, void **addr);

typedef int (*statfs_fn)(const char *, void *);
static statfs_fn g_statfs;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void resolve(void)
{
    static const char *const libs[] = {"libkernel.sprx", "libkernel_sys.sprx", "libkernel_web.sprx",
                                       "/system/common/lib/libkernel_sys.sprx"};
    for (unsigned i = 0; i < sizeof(libs) / sizeof(libs[0]) && !g_statfs; ++i)
    {
        const int h = sceKernelLoadStartModule(libs[i], 0, NULL, 0, NULL, NULL);
        if (h < 0) continue;
        void *p = NULL;
        if (sceKernelDlsym(h, "statfs", &p) == 0 && p) g_statfs = (statfs_fn)p;
    }
}

int pp_disk_space(const char *path, unsigned long long *free_bytes, unsigned long long *total_bytes)
{
    /* v10.01 (fix): disabled again, as since v8.33. Re-enabled in the first v10.01 builds it froze the whole app on the
     * Home's File Manager tile (hero_disks asks /user, ext and USB on the UI thread): statfs looked up at runtime hangs
     * or ends the process on the PS5. Free space stays "unknown" until a call proven safe on the console replaces it. */
    (void)path; (void)free_bytes; (void)total_bytes; (void)resolve; (void)g_once;
    return -1;
    pthread_once(&g_once, resolve);
    if (!g_statfs || !path) return -1;
    _Alignas(16) unsigned char buf[4096];
    memset(buf, 0, sizeof(buf));
    if (g_statfs(path, buf) != 0) return -1;
    uint64_t bsize, blocks, bavail;
    memcpy(&bsize, buf + 16, 8);
    memcpy(&blocks, buf + 32, 8);
    memcpy(&bavail, buf + 48, 8);
    if (bsize < 512 || bsize > (1ULL << 24) || blocks == 0 || bavail > blocks) return -1;
    if (free_bytes) *free_bytes = bavail * bsize;
    if (total_bytes) *total_bytes = blocks * bsize;
    return 0;
}
