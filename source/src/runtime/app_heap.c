// ps5-homebrew-ui - Process-lifetime heap for the OpenGL runtime.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Adapted from ps5-opengl native-app/app_heap.c. tools/build.sh links with
// --wrap for the malloc family whenever this file exists, routing allocations
// into a fixed 128 MiB sceLibcMspace that is never unmapped.

#include <time.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *address, size_t size);
void __real_free(void *address);
int __real_posix_memalign(void **address, size_t alignment, size_t size);
size_t __real_malloc_usable_size(const void *address);

void *sceLibcMspaceCreate(const char *name, void *base, size_t size, unsigned flags);
void *sceLibcMspaceMalloc(void *mspace, size_t size);
void *sceLibcMspaceCalloc(void *mspace, size_t count, size_t size);
void *sceLibcMspaceRealloc(void *mspace, void *address, size_t size);
void sceLibcMspaceFree(void *mspace, void *address);
int sceLibcMspacePosixMemalign(void *mspace, void **address, size_t alignment, size_t size);
size_t sceLibcMspaceMallocUsableSize(const void *address);

/* v7.25 (PS Play): heap a aree. Ogni area e' un sceLibcMspace da 128 MB, mai liberato; le aree
 * si aggiungono quando le precedenti sono piene (prima: un'area sola, poi NULL/abort). */
#define HUI_HEAP_SIZE (128u * 1024u * 1024u)
#define HUI_HEAP_MAX_ARENAS 96 /* v9.98: 96 x 128 MB = 12 GB - no ceiling below what the console gives apps (was 12 = 1.5 GB) */
#define HUI_BIG_MIN (16u * 1024u * 1024u) /* v8.99: blocks this big get their own mmap */
#define HUI_BIG_MAX 512 /* v9.98: was 64 */

#include <pthread.h>
#include <string.h>

static atomic_int hui_heap_state;
static void *hui_arena_base[HUI_HEAP_MAX_ARENAS];
static void *hui_arena_ms[HUI_HEAP_MAX_ARENAS];
static size_t hui_arena_size[HUI_HEAP_MAX_ARENAS]; /* v8.99: areas may be smaller than 128 MB */
static atomic_size_t hui_heap_total_bytes, hui_heap_grow_failures, hui_big_live_bytes;
static struct { void *p; size_t len; off_t phys; } hui_big[HUI_BIG_MAX]; /* v9.96: phys != 0 = a direct-memory block */
/* v9.96: the last allocation that failed everywhere - printed by the crash report (a library that cannot get memory
 * usually calls abort(), and the report then said nothing about why) */
volatile size_t hui_last_fail_size;
volatile long long hui_last_fail_ms;
static void hui_note_failure(size_t size)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    hui_last_fail_size = size;
    hui_last_fail_ms = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static pthread_mutex_t hui_big_mu = PTHREAD_MUTEX_INITIALIZER;
static atomic_int hui_arena_count;
static pthread_mutex_t hui_grow_mu = PTHREAD_MUTEX_INITIALIZER;
/* Owned-heap usable bytes only; relaxed counters are observations, not fences. */
static atomic_size_t hui_heap_live_bytes, hui_heap_peak_bytes, hui_heap_blocks;
static atomic_size_t hui_heap_failures, hui_heap_sys_fallbacks;
static atomic_int hui_heap_direct_areas; /* v9.64 */
int sceKernelAllocateMainDirectMemory(size_t len, size_t alignment, int type, off_t *phys);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, off_t phys, size_t alignment);
int sceKernelReleaseDirectMemory(off_t start, size_t len);
int sceKernelAvailableFlexibleMemorySize(size_t *size);
size_t sceKernelGetDirectMemorySize(void);
int hui_heap_direct_count(void) { return atomic_load_explicit(&hui_heap_direct_areas, memory_order_relaxed); }
/* v9.64: budgets for the boot log */
void hui_mem_budgets(size_t *flex_free, size_t *direct_total)
{
    *flex_free = 0;
    sceKernelAvailableFlexibleMemorySize(flex_free);
    *direct_total = sceKernelGetDirectMemorySize();
}

static void hui_heap_resize_stats(size_t before, size_t after)
{
    size_t live = after >= before ? atomic_fetch_add_explicit(&hui_heap_live_bytes, after - before,
                                                              memory_order_relaxed) +
                                        after - before
                                  : atomic_fetch_sub_explicit(&hui_heap_live_bytes, before - after,
                                                              memory_order_relaxed) -
                                        (before - after);
    size_t peak = atomic_load_explicit(&hui_heap_peak_bytes, memory_order_relaxed);
    while (live > peak &&
           !atomic_compare_exchange_weak_explicit(&hui_heap_peak_bytes, &peak, live,
                                                  memory_order_relaxed, memory_order_relaxed))
    {
    }
}

static void *hui_heap_record_allocation(void *address, int nonzero)
{
    if (address)
    {
        hui_heap_resize_stats(0, sceLibcMspaceMallocUsableSize(address));
        atomic_fetch_add_explicit(&hui_heap_blocks, 1, memory_order_relaxed);
    }
    else if (nonzero)
    {
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
    }
    return address;
}

/* crea l'area n (chiamare con hui_grow_mu preso); 1 ok */
static int hui_arena_create(int n)
{
    if (n >= HUI_HEAP_MAX_ARENAS)
        return 0;
    /* v9.32: after a failed growth, do not retry (4 mmap attempts under the lock) for 2 s - meanwhile allocations go
     * straight to the system heap, which works */
    static long long last_fail_ms = -100000;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const long long now_ms = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    if (now_ms - last_fail_ms < 100) /* v9.98: was 2 s - allocations meanwhile fell to the tiny flexible budget */
        return 0;
    static const size_t kTry[] = {HUI_HEAP_SIZE, 64u << 20, 32u << 20, 16u << 20}; /* v8.99: smaller when 128 MB fails */
    void *base = MAP_FAILED, *ms = NULL;
    size_t size = 0;
    /* v9.98: DIRECT memory first - the ~11 GB pool the console gives apps. The flexible budget (~100 MB) is what the
     * system libraries and the GPU driver allocate from; PS Play used to take it first and leave them short. */
    for (int k = 0; k < 4 && !ms; k++)
    {
        off_t phys = 0;
        void *addr = NULL;
        size = kTry[k];
        if (sceKernelAllocateMainDirectMemory(size, 64u * 1024u, 0 /* WB_ONION */, &phys) != 0)
            continue;
        if (sceKernelMapDirectMemory(&addr, size, 0x01 | 0x02 /* CPU read/write */, 0, phys, 64u * 1024u) != 0 || !addr)
        {
            sceKernelReleaseDirectMemory(phys, size);
            continue;
        }
        base = addr;
        ms = sceLibcMspaceCreate("ps5-homebrew-ui-direct", base, size, 0);
        if (ms) atomic_fetch_add_explicit(&hui_heap_direct_areas, 1, memory_order_relaxed);
    }
    for (int k = 0; k < 4 && !ms; k++) /* the flexible budget only when direct memory is exhausted */
    {
        size = kTry[k];
        base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (base == MAP_FAILED)
            continue;
        ms = sceLibcMspaceCreate("ps5-homebrew-ui", base, size, 0);
        if (ms == NULL)
            munmap(base, size);
    }
    if (ms == NULL)
    {
        atomic_fetch_add_explicit(&hui_heap_grow_failures, 1, memory_order_relaxed);
        last_fail_ms = now_ms;
        return 0;
    }
    hui_arena_base[n] = base;
    hui_arena_ms[n] = ms;
    hui_arena_size[n] = size;
    atomic_fetch_add_explicit(&hui_heap_total_bytes, size, memory_order_relaxed);
    atomic_store_explicit(&hui_arena_count, n + 1, memory_order_release);
    return 1;
}

static int hui_heap_ready(void)
{
    int state = atomic_load_explicit(&hui_heap_state, memory_order_acquire);
    if (state == 2)
        return 1;
    if (state != 0)
        return 0;

    int expected = 0;
    if (!atomic_compare_exchange_strong_explicit(&hui_heap_state, &expected, 1,
                                                 memory_order_acq_rel, memory_order_acquire))
        return expected == 2;

    pthread_mutex_lock(&hui_grow_mu);
    const int ok = hui_arena_create(0);
    pthread_mutex_unlock(&hui_grow_mu);
    atomic_store_explicit(&hui_heap_state, ok ? 2 : -1, memory_order_release);
    return ok;
}

/* indice dell'area che contiene address, -1 se non e' nostro */
static int hui_heap_arena_of(const void *address)
{
    if (atomic_load_explicit(&hui_heap_state, memory_order_acquire) != 2 || address == NULL)
        return -1;
    const int n = atomic_load_explicit(&hui_arena_count, memory_order_acquire);
    uintptr_t value = (uintptr_t)address;
    for (int i = 0; i < n; i++)
    {
        uintptr_t base = (uintptr_t)hui_arena_base[i];
        if (value >= base && value - base < hui_arena_size[i])
            return i;
    }
    return -1;
}
/* v8.99: big blocks with their own mapping */
static int hui_big_find(const void *address, size_t *len)
{
    if (address == NULL) return -1;
    pthread_mutex_lock(&hui_big_mu);
    int found = -1;
    for (int i = 0; i < HUI_BIG_MAX; i++)
        if (hui_big[i].p == address) { found = i; if (len) *len = hui_big[i].len; break; }
    pthread_mutex_unlock(&hui_big_mu);
    return found;
}
/* v9.98: freed direct blocks kept for reuse (video frames and decode buffers come and go at the same sizes) */
#define HUI_BIG_SPARE 16
static struct { void *p; size_t len; off_t phys; } hui_spare[HUI_BIG_SPARE];
static int hui_spare_take(size_t need, void **p, size_t *len, off_t *phys)
{
    int best = -1;
    for (int i = 0; i < HUI_BIG_SPARE; i++)
        if (hui_spare[i].p && hui_spare[i].len >= need && hui_spare[i].len <= need + need / 2 &&
            (best < 0 || hui_spare[i].len < hui_spare[best].len))
            best = i;
    if (best < 0) return 0;
    *p = hui_spare[best].p; *len = hui_spare[best].len; *phys = hui_spare[best].phys;
    hui_spare[best].p = NULL; hui_spare[best].len = 0; hui_spare[best].phys = 0;
    return 1;
}
static int hui_spare_put(void *p, size_t len, off_t phys)
{
    for (int i = 0; i < HUI_BIG_SPARE; i++)
        if (!hui_spare[i].p) { hui_spare[i].p = p; hui_spare[i].len = len; hui_spare[i].phys = phys; return 1; }
    return 0;
}
static void *hui_big_alloc_z(size_t size, int zero);
static void *hui_big_alloc(size_t size) { return hui_big_alloc_z(size, 0); }
static void *hui_big_alloc_z(size_t size, int zero)
{
    const size_t len = (size + 4095u) & ~(size_t)4095u;
    if (len < size) return NULL;
    /* v9.98: DIRECT memory first, exactly this block (64 KB units); the flexible budget only as the fallback */
    void *p = MAP_FAILED;
    off_t phys = 0;
    size_t maplen = (len + 0xFFFFu) & ~(size_t)0xFFFFu;
    {
        void *sp = NULL;
        size_t sl = 0;
        off_t sph = 0;
        pthread_mutex_lock(&hui_big_mu);
        const int reused = hui_spare_take(maplen, &sp, &sl, &sph);
        pthread_mutex_unlock(&hui_big_mu);
        if (reused) { p = sp; maplen = sl; phys = sph; }
    }
    if (p == MAP_FAILED)
    {
        void *addr = NULL;
        if (sceKernelAllocateMainDirectMemory(maplen, 64u * 1024u, 0, &phys) == 0)
        {
            if (sceKernelMapDirectMemory(&addr, maplen, 0x01 | 0x02, 0, phys, 64u * 1024u) == 0 && addr)
                p = addr;
            else
            {
                sceKernelReleaseDirectMemory(phys, maplen);
                phys = 0;
            }
        }
    }
    if (p != MAP_FAILED && phys && zero) memset(p, 0, len); /* only calloc needs zeros (mmap blocks come zeroed) */
    if (p == MAP_FAILED)
    {
        maplen = len;
        p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) return NULL;
    }
    pthread_mutex_lock(&hui_big_mu);
    int slot = -1;
    for (int i = 0; i < HUI_BIG_MAX && slot < 0; i++)
        if (hui_big[i].p == NULL) slot = i;
    if (slot >= 0) { hui_big[slot].p = p; hui_big[slot].len = phys ? maplen : len; hui_big[slot].phys = phys; }
    pthread_mutex_unlock(&hui_big_mu);
    if (slot < 0) { munmap(p, maplen); if (phys) sceKernelReleaseDirectMemory(phys, maplen); return NULL; }
    atomic_fetch_add_explicit(&hui_big_live_bytes, len, memory_order_relaxed);
    return p; /* anonymous mappings are zero-filled: fine for calloc too */
}
static void hui_big_release(int i)
{
    pthread_mutex_lock(&hui_big_mu);
    void *p = hui_big[i].p;
    const size_t len = hui_big[i].len;
    const off_t phys = hui_big[i].phys;
    hui_big[i].p = NULL;
    hui_big[i].len = 0;
    hui_big[i].phys = 0;
    pthread_mutex_unlock(&hui_big_mu);
    if (p)
    {
        int kept = 0;
        if (phys)
        {
            pthread_mutex_lock(&hui_big_mu);
            kept = hui_spare_put(p, len, phys); /* v9.98: reused by the next block of a similar size */
            pthread_mutex_unlock(&hui_big_mu);
        }
        if (!kept)
        {
            munmap(p, len);
            if (phys) sceKernelReleaseDirectMemory(phys, len); /* v9.96 */
        }
        atomic_fetch_sub_explicit(&hui_big_live_bytes, len, memory_order_relaxed);
    }
}
static int hui_heap_owns(const void *address)
{
    return hui_heap_arena_of(address) >= 0 || hui_big_find(address, NULL) >= 0;
}

/* prova tutte le aree (dall'ultima), poi ne aggiunge una; NULL se impossibile */
static void *hui_arena_alloc(size_t count, size_t size, size_t align)
{
    for (int round = 0; round < 2; round++)
    {
        const int n = atomic_load_explicit(&hui_arena_count, memory_order_acquire);
        for (int i = n - 1; i >= 0; i--)
        {
            void *p = NULL;
            if (align)
            {
                if (sceLibcMspacePosixMemalign(hui_arena_ms[i], &p, align, size) != 0)
                    p = NULL;
            }
            else if (count)
                p = sceLibcMspaceCalloc(hui_arena_ms[i], count, size);
            else
                p = sceLibcMspaceMalloc(hui_arena_ms[i], size);
            if (p)
                return p;
        }
        if (round == 1)
            break;
        pthread_mutex_lock(&hui_grow_mu);
        if (atomic_load_explicit(&hui_arena_count, memory_order_acquire) == n)
            hui_arena_create(n); /* se fallisce, il giro seguente riprova le aree e poi esce */
        pthread_mutex_unlock(&hui_grow_mu);
    }
    return NULL;
}

void *__wrap_malloc(size_t size)
{
    if (!hui_heap_ready())
        return __real_malloc(size);
    void *p = size >= HUI_BIG_MIN ? hui_big_alloc(size) : NULL; /* v8.99 */
    if (p)
        return p;
    p = hui_arena_alloc(0, size, 0);
    if (p)
        return hui_heap_record_allocation(p, 1);
    p = __real_malloc(size); /* ultima risorsa: heap di sistema */
    if (p)
        atomic_fetch_add_explicit(&hui_heap_sys_fallbacks, 1, memory_order_relaxed);
    else if (size)
    {
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
        hui_note_failure(size);
    }
    return p;
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (!hui_heap_ready())
        return __real_calloc(count, size);
    if (count && size > (size_t)-1 / count)
        return NULL;
    void *p = count * size >= HUI_BIG_MIN ? hui_big_alloc_z(count * size, 1) : NULL; /* v8.99; v9.98: zeroed */
    if (p)
        return p;
    p = hui_arena_alloc(count ? count : 1, count ? size : 0, 0);
    if (p)
        return hui_heap_record_allocation(p, 1);
    p = __real_calloc(count, size);
    if (p)
        atomic_fetch_add_explicit(&hui_heap_sys_fallbacks, 1, memory_order_relaxed);
    else if (count && size)
    {
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
        hui_note_failure(count * size);
    }
    return p;
}

void __wrap_free(void *address)
{
    const int a = hui_heap_arena_of(address);
    if (a >= 0)
    {
        hui_heap_resize_stats(sceLibcMspaceMallocUsableSize(address), 0);
        atomic_fetch_sub_explicit(&hui_heap_blocks, 1, memory_order_relaxed);
        sceLibcMspaceFree(hui_arena_ms[a], address);
    }
    else
    {
        const int b = hui_big_find(address, NULL); /* v8.99 */
        if (b >= 0)
            hui_big_release(b);
        else
            __real_free(address);
    }
}

void *__wrap_realloc(void *address, size_t size)
{
    if (address == NULL)
        return __wrap_malloc(size);
    const int a = hui_heap_arena_of(address);
    if (a < 0)
    {
        size_t blen = 0;
        if (hui_big_find(address, &blen) >= 0) /* v8.99: big block - move it */
        {
            if (size == 0) { __wrap_free(address); return NULL; }
            void *moved = __wrap_malloc(size);
            if (moved) { memcpy(moved, address, blen < size ? blen : size); __wrap_free(address); }
            return moved;
        }
        return __real_realloc(address, size);
    }
    if (size == 0)
    {
        __wrap_free(address);
        return NULL;
    }
    size_t before = sceLibcMspaceMallocUsableSize(address);
    void *result = sceLibcMspaceRealloc(hui_arena_ms[a], address, size);
    if (result)
    {
        hui_heap_resize_stats(before, sceLibcMspaceMallocUsableSize(result));
        return result;
    }
    /* l'area originale e' piena: si sposta il blocco altrove */
    result = __wrap_malloc(size);
    if (result)
    {
        memcpy(result, address, before < size ? before : size);
        __wrap_free(address);
    }
    return result;
}

int __wrap_posix_memalign(void **address, size_t alignment, size_t size)
{
    if (!hui_heap_ready())
        return __real_posix_memalign(address, alignment, size);
    void *p = size >= HUI_BIG_MIN && alignment <= 4096u ? hui_big_alloc(size) : NULL; /* v8.99: pages are 4 KB aligned */
    if (p)
    {
        *address = p;
        return 0;
    }
    p = hui_arena_alloc(0, size, alignment);
    if (p)
    {
        *address = p;
        hui_heap_record_allocation(p, size != 0);
        return 0;
    }
    int result = __real_posix_memalign(address, alignment, size);
    if (result == 0)
        atomic_fetch_add_explicit(&hui_heap_sys_fallbacks, 1, memory_order_relaxed);
    else
    {
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
        hui_note_failure(size);
    }
    return result;
}

size_t __wrap_malloc_usable_size(const void *address)
{
    size_t blen = 0;
    if (hui_big_find(address, &blen) >= 0) /* v8.99 */
        return blen;
    return hui_heap_arena_of(address) >= 0 ? sceLibcMspaceMallocUsableSize(address)
                                           : __real_malloc_usable_size(address);
}

/* Diagnostics: current heap counters for logs and the diagnostics screen. */
void hui_heap_stats(size_t *live_bytes, size_t *peak_bytes, size_t *blocks, size_t *failures)
{
    if (live_bytes)
        *live_bytes = atomic_load_explicit(&hui_heap_live_bytes, memory_order_relaxed);
    if (peak_bytes)
        *peak_bytes = atomic_load_explicit(&hui_heap_peak_bytes, memory_order_relaxed);
    if (blocks)
        *blocks = atomic_load_explicit(&hui_heap_blocks, memory_order_relaxed);
    if (failures)
        *failures = atomic_load_explicit(&hui_heap_failures, memory_order_relaxed);
}
/* v9.96: the big blocks (>= 16 MB, own mappings) - not in hui_heap_stats' live bytes */
size_t hui_big_live(void) { return atomic_load_explicit(&hui_big_live_bytes, memory_order_relaxed); }
/* v7.25 */
int hui_heap_arenas(void)
{
    return atomic_load_explicit(&hui_arena_count, memory_order_relaxed);
}
size_t hui_heap_sys_fallback_count(void)
{
    return atomic_load_explicit(&hui_heap_sys_fallbacks, memory_order_relaxed);
}
/* v8.99: heap size in MB, live big blocks in MB, failed growths */
void hui_heap_more(size_t *total_mb, size_t *big_mb, size_t *grow_failures)
{
    if (total_mb) *total_mb = atomic_load_explicit(&hui_heap_total_bytes, memory_order_relaxed) >> 20;
    if (big_mb) *big_mb = atomic_load_explicit(&hui_big_live_bytes, memory_order_relaxed) >> 20;
    if (grow_failures) *grow_failures = atomic_load_explicit(&hui_heap_grow_failures, memory_order_relaxed);
}
