# v7.25: HEAP CHE CRESCE - causa comune di gran parte dei crash.
# Tutta la memoria dinamica dell'app usciva da UN'area fissa da 128 MB (app_heap.c del kit),
# mai ampliata e mai controllata (statistiche stampate solo all'uscita). Riempita da cataloghi
# shop, immagini, copertine, corpi HTTPS, video, torrent: malloc -> NULL (SIGSEGV su indirizzo 0)
# e new -> abort() (SIGILL su PS5, sempre a 0x4001b9: stessa firma nei crash di payload_hub,
# shop_worker, cover_worker, galleria). v7.24 (HTTPS in parallelo) ha aumentato la pressione.
#  - aree da 128 MB create quando servono, fino a 12 (1,5 GB); se il sistema rifiuta nuova
#    memoria si prova il malloc di sistema prima di restituire NULL
#  - realloc tra aree; free/usable_size riconoscono l'area di appartenenza
#  - hui_heap_arenas(): numero di aree (per i log)
#  - watchdog: memoria usata/picco/aree/fallimenti nella riga di stato ogni minuto, e avviso
#    immediato quando il heap si amplia o un'allocazione fallisce
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

h = load('src/runtime/app_heap.c')
assert '#define HUI_HEAP_SIZE (128u * 1024u * 1024u)' in h
start = h.index('/* Fixed, process-lifetime heap')
h = h[:start] + r'''/* v7.25 (PS Play): heap a aree. Ogni area e' un sceLibcMspace da 128 MB, mai liberato; le aree
 * si aggiungono quando le precedenti sono piene (prima: un'area sola, poi NULL/abort). */
#define HUI_HEAP_SIZE (128u * 1024u * 1024u)
#define HUI_HEAP_MAX_ARENAS 12

#include <pthread.h>
#include <string.h>

static atomic_int hui_heap_state;
static void *hui_arena_base[HUI_HEAP_MAX_ARENAS];
static void *hui_arena_ms[HUI_HEAP_MAX_ARENAS];
static atomic_int hui_arena_count;
static pthread_mutex_t hui_grow_mu = PTHREAD_MUTEX_INITIALIZER;
/* Owned-heap usable bytes only; relaxed counters are observations, not fences. */
static atomic_size_t hui_heap_live_bytes, hui_heap_peak_bytes, hui_heap_blocks;
static atomic_size_t hui_heap_failures, hui_heap_sys_fallbacks;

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
    void *base = mmap(NULL, HUI_HEAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED)
        return 0;
    void *ms = sceLibcMspaceCreate("ps5-homebrew-ui", base, HUI_HEAP_SIZE, 0);
    if (ms == NULL)
    {
        munmap(base, HUI_HEAP_SIZE);
        return 0;
    }
    hui_arena_base[n] = base;
    hui_arena_ms[n] = ms;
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
        if (value >= base && value - base < HUI_HEAP_SIZE)
            return i;
    }
    return -1;
}
static int hui_heap_owns(const void *address)
{
    return hui_heap_arena_of(address) >= 0;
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
    void *p = hui_arena_alloc(0, size, 0);
    if (p)
        return hui_heap_record_allocation(p, 1);
    p = __real_malloc(size); /* ultima risorsa: heap di sistema */
    if (p)
        atomic_fetch_add_explicit(&hui_heap_sys_fallbacks, 1, memory_order_relaxed);
    else if (size)
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
    return p;
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (!hui_heap_ready())
        return __real_calloc(count, size);
    if (count && size > (size_t)-1 / count)
        return NULL;
    void *p = hui_arena_alloc(count ? count : 1, count ? size : 0, 0);
    if (p)
        return hui_heap_record_allocation(p, 1);
    p = __real_calloc(count, size);
    if (p)
        atomic_fetch_add_explicit(&hui_heap_sys_fallbacks, 1, memory_order_relaxed);
    else if (count && size)
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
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
        __real_free(address);
    }
}

void *__wrap_realloc(void *address, size_t size)
{
    if (address == NULL)
        return __wrap_malloc(size);
    const int a = hui_heap_arena_of(address);
    if (a < 0)
        return __real_realloc(address, size);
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
    void *p = hui_arena_alloc(0, size, alignment);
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
        atomic_fetch_add_explicit(&hui_heap_failures, 1, memory_order_relaxed);
    return result;
}

size_t __wrap_malloc_usable_size(const void *address)
{
    return hui_heap_owns(address) ? sceLibcMspaceMallocUsableSize(address)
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
/* v7.25 */
int hui_heap_arenas(void)
{
    return atomic_load_explicit(&hui_arena_count, memory_order_relaxed);
}
size_t hui_heap_sys_fallback_count(void)
{
    return atomic_load_explicit(&hui_heap_sys_fallbacks, memory_order_relaxed);
}
'''
save('src/runtime/app_heap.c', h)

# watchdog: memoria nella riga di stato + avvisi immediati
p = load('src/psplay/plog.cpp')
p = rep(p, '''        if (now - last_stats >= 60000)
        {
            last_stats = now;''', '''        {   // v7.25: heap - avviso immediato se si amplia o se un'allocazione fallisce
            static int last_ar = 0;
            static std::size_t last_fail = 0, last_sys = 0;
            std::size_t live = 0, peak = 0, blocks = 0, fail = 0;
            hui_heap_stats(&live, &peak, &blocks, &fail);
            const int ar = hui_heap_arenas();
            const std::size_t sys = hui_heap_sys_fallback_count();
            if (ar > last_ar && last_ar > 0)
                writef(Level::warn, "heap", "", "", 0, "heap ampliato: %d aree da 128 MB (in uso %zu MB, picco %zu MB)",
                       ar, live >> 20, peak >> 20);
            if (fail != last_fail || sys != last_sys)
                writef(Level::error, "heap", "", "", 0,
                       "MEMORIA: %zu allocazioni fallite, %zu servite dal heap di sistema (in uso %zu MB, aree %d)",
                       fail, sys, live >> 20, ar);
            last_ar = ar;
            last_fail = fail;
            last_sys = sys;
        }
        if (now - last_stats >= 60000)
        {
            last_stats = now;
            {
                std::size_t live = 0, peak = 0, blocks = 0, fail = 0;
                hui_heap_stats(&live, &peak, &blocks, &fail);
                writef(Level::debug, "heap", "", "", 0, "memoria: in uso %zu MB, picco %zu MB, blocchi %zu, aree %d, falliti %zu",
                       live >> 20, peak >> 20, blocks, hui_heap_arenas(), fail);
            }''')
assert p.count('namespace psplay') == 2
p = p.replace('namespace psplay', '''extern "C" void hui_heap_stats(std::size_t *live_bytes, std::size_t *peak_bytes,
                               std::size_t *blocks, std::size_t *failures);
extern "C" int hui_heap_arenas(void);
extern "C" std::size_t hui_heap_sys_fallback_count(void);

namespace psplay''', 1)
save('src/psplay/plog.cpp', p)
print('patch_v725_a_heap: ok')
