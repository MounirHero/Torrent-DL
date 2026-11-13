# v8.99 (a): the video player and voice-command crashes (user log after v8.97), both out of memory.
#  Video: every crash came 150-300 ms after the decoder started with 6 frame threads (v8.77) on plain 1080p H.264, with
#   "MEMORIA: allocazioni fallite (in uso 120-125 MB, aree 1)". Frame threading keeps a frame per thread on top of the
#   references. Now 2 threads up to 1080p, 1 above.
#  Voice: L3 -> microphone ok -> one allocation fails with only 52 MB in use -> SIGABRT on an unnamed thread: ggml loading
#   ggml-base.bin (148 MB) in one block, bigger than a 128 MB heap area; ggml aborts on a failed allocation. Now the
#   voice and subtitle loaders check first (whisper_mem.hpp) and show why instead of crashing.
#  Heap (runtime/app_heap.c): the second 128 MB area was never created in any log ("aree 1"): mmap of another 128 MB fails.
#   - blocks of 16 MB or more get their own mmap (table of 64), recognised by free/realloc/usable_size; when that mmap
#     fails they take the old path, so nothing gets worse;
#   - a new area tries 128, then 64, 32, 16 MB; each area keeps its own size (free finds the right one);
#   - the memory line in the log adds areas/MB, big blocks and failed growths: the next log shows the real limit.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copy(os.path.join(HERE, 'files', 'whisper_mem.hpp'), os.path.join(ROOT, 'src/psplay/whisper_mem.hpp'))
# --- heap
h = load('src/runtime/app_heap.c')
h = rep(h, '''#define HUI_HEAP_SIZE (128u * 1024u * 1024u)
#define HUI_HEAP_MAX_ARENAS 12''', '''#define HUI_HEAP_SIZE (128u * 1024u * 1024u)
#define HUI_HEAP_MAX_ARENAS 12
#define HUI_BIG_MIN (16u * 1024u * 1024u) /* v8.99: blocks this big get their own mmap */
#define HUI_BIG_MAX 64''')
h = rep(h, '''static void *hui_arena_ms[HUI_HEAP_MAX_ARENAS];''', '''static void *hui_arena_ms[HUI_HEAP_MAX_ARENAS];
static size_t hui_arena_size[HUI_HEAP_MAX_ARENAS]; /* v8.99: areas may be smaller than 128 MB */
static atomic_size_t hui_heap_total_bytes, hui_heap_grow_failures, hui_big_live_bytes;
static struct { void *p; size_t len; } hui_big[HUI_BIG_MAX];
static pthread_mutex_t hui_big_mu = PTHREAD_MUTEX_INITIALIZER;''')
h = rep(h, '''    void *base = mmap(NULL, HUI_HEAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED)
        return 0;
    void *ms = sceLibcMspaceCreate("ps5-homebrew-ui", base, HUI_HEAP_SIZE, 0);
    if (ms == NULL)
    {
        munmap(base, HUI_HEAP_SIZE);
        return 0;
    }
    hui_arena_base[n] = base;
    hui_arena_ms[n] = ms;''', '''    static const size_t kTry[] = {HUI_HEAP_SIZE, 64u << 20, 32u << 20, 16u << 20}; /* v8.99: smaller when 128 MB fails */
    void *base = MAP_FAILED, *ms = NULL;
    size_t size = 0;
    for (int k = 0; k < 4 && !ms; k++)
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
        return 0;
    }
    hui_arena_base[n] = base;
    hui_arena_ms[n] = ms;
    hui_arena_size[n] = size;
    atomic_fetch_add_explicit(&hui_heap_total_bytes, size, memory_order_relaxed);''')
h = rep(h, '''        if (value >= base && value - base < HUI_HEAP_SIZE)
            return i;''', '''        if (value >= base && value - base < hui_arena_size[i])
            return i;''')
h = rep(h, '''static int hui_heap_owns(const void *address)
{
    return hui_heap_arena_of(address) >= 0;
}''', '''/* v8.99: big blocks with their own mapping */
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
static void *hui_big_alloc(size_t size)
{
    const size_t len = (size + 4095u) & ~(size_t)4095u;
    if (len < size) return NULL;
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return NULL;
    pthread_mutex_lock(&hui_big_mu);
    int slot = -1;
    for (int i = 0; i < HUI_BIG_MAX && slot < 0; i++)
        if (hui_big[i].p == NULL) slot = i;
    if (slot >= 0) { hui_big[slot].p = p; hui_big[slot].len = len; }
    pthread_mutex_unlock(&hui_big_mu);
    if (slot < 0) { munmap(p, len); return NULL; }
    atomic_fetch_add_explicit(&hui_big_live_bytes, len, memory_order_relaxed);
    return p; /* anonymous mappings are zero-filled: fine for calloc too */
}
static void hui_big_release(int i)
{
    pthread_mutex_lock(&hui_big_mu);
    void *p = hui_big[i].p;
    const size_t len = hui_big[i].len;
    hui_big[i].p = NULL;
    hui_big[i].len = 0;
    pthread_mutex_unlock(&hui_big_mu);
    if (p) { munmap(p, len); atomic_fetch_sub_explicit(&hui_big_live_bytes, len, memory_order_relaxed); }
}
static int hui_heap_owns(const void *address)
{
    return hui_heap_arena_of(address) >= 0 || hui_big_find(address, NULL) >= 0;
}''')
h = rep(h, '''void *__wrap_malloc(size_t size)
{
    if (!hui_heap_ready())
        return __real_malloc(size);
    void *p = hui_arena_alloc(0, size, 0);''', '''void *__wrap_malloc(size_t size)
{
    if (!hui_heap_ready())
        return __real_malloc(size);
    void *p = size >= HUI_BIG_MIN ? hui_big_alloc(size) : NULL; /* v8.99 */
    if (p)
        return p;
    p = hui_arena_alloc(0, size, 0);''')
h = rep(h, '''    if (count && size > (size_t)-1 / count)
        return NULL;
    void *p = hui_arena_alloc(count ? count : 1, count ? size : 0, 0);''', '''    if (count && size > (size_t)-1 / count)
        return NULL;
    void *p = count * size >= HUI_BIG_MIN ? hui_big_alloc(count * size) : NULL; /* v8.99 */
    if (p)
        return p;
    p = hui_arena_alloc(count ? count : 1, count ? size : 0, 0);''')
h = rep(h, '''    else
    {
        __real_free(address);
    }
}''', '''    else
    {
        const int b = hui_big_find(address, NULL); /* v8.99 */
        if (b >= 0)
            hui_big_release(b);
        else
            __real_free(address);
    }
}''')
h = rep(h, '''    const int a = hui_heap_arena_of(address);
    if (a < 0)
        return __real_realloc(address, size);
    if (size == 0)''', '''    const int a = hui_heap_arena_of(address);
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
    if (size == 0)''')
h = rep(h, '''    if (!hui_heap_ready())
        return __real_posix_memalign(address, alignment, size);
    void *p = hui_arena_alloc(0, size, alignment);''', '''    if (!hui_heap_ready())
        return __real_posix_memalign(address, alignment, size);
    void *p = size >= HUI_BIG_MIN && alignment <= 4096u ? hui_big_alloc(size) : NULL; /* v8.99: pages are 4 KB aligned */
    if (p)
    {
        *address = p;
        return 0;
    }
    p = hui_arena_alloc(0, size, alignment);''')
h = rep(h, '''size_t __wrap_malloc_usable_size(const void *address)
{
    return hui_heap_owns(address) ? sceLibcMspaceMallocUsableSize(address)
                                  : __real_malloc_usable_size(address);
}''', '''size_t __wrap_malloc_usable_size(const void *address)
{
    size_t blen = 0;
    if (hui_big_find(address, &blen) >= 0) /* v8.99 */
        return blen;
    return hui_heap_arena_of(address) >= 0 ? sceLibcMspaceMallocUsableSize(address)
                                           : __real_malloc_usable_size(address);
}''')
h = h.rstrip('\n') + '''
/* v8.99: heap size in MB, live big blocks in MB, failed growths */
void hui_heap_more(size_t *total_mb, size_t *big_mb, size_t *grow_failures)
{
    if (total_mb) *total_mb = atomic_load_explicit(&hui_heap_total_bytes, memory_order_relaxed) >> 20;
    if (big_mb) *big_mb = atomic_load_explicit(&hui_big_live_bytes, memory_order_relaxed) >> 20;
    if (grow_failures) *grow_failures = atomic_load_explicit(&hui_heap_grow_failures, memory_order_relaxed);
}
'''
save('src/runtime/app_heap.c', h)
# --- the log line
p = load('src/psplay/plog.cpp')
p = rep(p, '''            if (fail != last_fail || sys != last_sys)
                writef(Level::error, "heap", "", "", 0,
                       "MEMORIA: %zu allocazioni fallite, %zu servite dal heap di sistema (in uso %zu MB, aree %d)",
                       fail, sys, live >> 20, ar);''', '''            if (fail != last_fail || sys != last_sys)
            {
                std::size_t total_mb = 0, big_mb = 0, grow_fail = 0; // v8.99
                hui_heap_more(&total_mb, &big_mb, &grow_fail);
                writef(Level::error, "heap", "", "", 0,
                       "MEMORIA: %zu allocazioni fallite, %zu servite dal heap di sistema (in uso %zu MB, aree %d = %zu MB, "
                       "blocchi grandi %zu MB, ampliamenti falliti %zu)",
                       fail, sys, live >> 20, ar, total_mb, big_mb, grow_fail);
            }''')
p = rep(p, '''extern "C" void hui_heap_stats(''', '''extern "C" void hui_heap_more(std::size_t *total_mb, std::size_t *big_mb, std::size_t *grow_failures); // v8.99
extern "C" void hui_heap_stats(''')
save('src/psplay/plog.cpp', p)
# --- video decoder threads
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''            vdec_ = open_decoder(fmt_->streams[vs_], 6); // v8.77: 6 threads (0 = FFmpeg's automatic count, 1 on the PS5?)''',
           '''            { // v8.99: 6 frame threads (v8.77) ran out of memory on 1080p - each keeps a frame in flight
                const AVCodecParameters *cp = fmt_->streams[vs_]->codecpar;
                const int vthreads = static_cast<long long>(cp->width) * cp->height <= 1920LL * 1088 ? 2 : 1;
                vdec_ = open_decoder(fmt_->streams[vs_], vthreads);
            }''')
v = rep(v, '''            d->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; // v8.77: films decoded on several cores''',
           '''            d->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; // v8.77: several cores (v8.99: 2 at most, memory)''')
save('src/psplay/video_engine_ps5.hpp', v)
# --- Whisper: check before loading
vo = load('src/psplay/voice.hpp')
vo = rep(vo, '''            else if (!ensure_model()) err = "no Whisper model in /data/ps_play/whisper";''',
             '''            else if (!ensure_model()) err = model_err_.empty() ? "no Whisper model in /data/ps_play/whisper" : model_err_; // v8.99''')
vo = rep(vo, '''        if (best.empty()) return false;
        whisper_context_params cp = whisper_context_default_params();''', '''        if (best.empty()) return false;
        if (!psplay::whisper_memory_ok(dir + "/" + best, model_err_)) // v8.99: ggml aborts the app on a failed allocation
        {
            PPL_W("voice", "model %s not loaded: %s", best.c_str(), model_err_.c_str());
            return false;
        }
        model_err_.clear();
        whisper_context_params cp = whisper_context_default_params();''')
vo = rep(vo, '''    bool ensure_model() // the smallest model (tiny before base) answers fastest''', '''    std::string model_err_; // v8.99: why the model was not loaded
    bool ensure_model() // the smallest model (tiny before base) answers fastest''')
if '#include "psplay/whisper_mem.hpp"' not in vo:
    vo = vo.replace('#pragma once\n', '#pragma once\n#include "psplay/whisper_mem.hpp" // v8.99\n', 1)
save('src/psplay/voice.hpp', vo)
ws = load('src/psplay/whisper_subs.hpp')
ws = rep(ws, '''        if (p.empty()) { set_status("no model"); return false; }
        whisper_context_params cp = whisper_context_default_params();''', '''        if (p.empty()) { set_status("no model"); return false; }
        std::string why; // v8.99: ggml aborts the app on a failed allocation
        if (!psplay::whisper_memory_ok(p, why)) { set_status(why); return false; }
        whisper_context_params cp = whisper_context_default_params();''')
if '#include "psplay/whisper_mem.hpp"' not in ws:
    ws = ws.replace('#pragma once\n', '#pragma once\n#include "psplay/whisper_mem.hpp" // v8.99\n', 1)
save('src/psplay/whisper_subs.hpp', ws)
print('patch_v899_a_memory: ok')
