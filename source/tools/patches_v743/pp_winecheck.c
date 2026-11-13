/* PS Play Native GL v7.43 - diagnosi "Wine su PS5".
 *
 * Risponde sulla console alle domande da cui dipende il porting di Wine/Proton dentro l'app.
 * Ogni prova e' protetta da un marcatore su disco: se una fa chiudere l'app, al riavvio viene
 * saltata e segnalata (nessun ciclo di crash). Tutto finisce nel log con tag [winecheck].
 *
 * Le prove, in ordine:
 *  1. memoria eseguibile con l'API JIT della PS5 (sceKernelJitCreateSharedMemory + alias):
 *     si scrive una funzione x86-64 dall'alias scrivibile e la si CHIAMA dall'alias eseguibile.
 *     E' il meccanismo che userebbe il caricatore di eseguibili Windows (PE).
 *  2. mmap(PROT_EXEC) diretto e mprotect(+X) su memoria anonima (le vie "normali").
 *  3. spazio di indirizzi: riserva da 1 GB e 4 GB (Wine mappa molto in anticipo).
 *  4. memoria bassa sotto i 4 GB (serve ai programmi Windows a 32 bit).
 *  5. memoria di sistema disponibile (flessibile e diretta).
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

extern void pp_log_write(const char *tag, const char *func, const char *fmt, ...);
#define WLOG(...) pp_log_write("winecheck", "probe", __VA_ARGS__)

/* --- API PS5 (libkernel), risolte a tempo di esecuzione: se un firmware non le esporta,
 *     l'app parte lo stesso e la diagnosi lo segnala (con un import diretto invece non
 *     verrebbe proprio caricata). --- */
extern int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, uint32_t flags,
                                        void *opt, int *res);
extern int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);

typedef int (*jit_create_t)(int flags, size_t size, int prot, int *handle);
typedef int (*jit_alias_t)(int handle, int prot, int *alias);
typedef int (*jit_map_t)(int handle, int prot, void **addr);
typedef int (*avail_flex_t)(size_t *size);
typedef int (*avail_direct_t)(off_t start, off_t end, size_t align, off_t *start_out, size_t *size_out);

static jit_create_t sceKernelJitCreateSharedMemory;
static jit_alias_t sceKernelJitCreateAliasOfSharedMemory;
static jit_map_t sceKernelJitMapSharedMemory;
static avail_flex_t sceKernelAvailableFlexibleMemorySize;
static avail_direct_t sceKernelAvailableDirectMemorySize;

static void pp_resolve(void)
{
    static int done = 0;
    if (done)
        return;
    done = 1;
    const int32_t h = sceKernelLoadStartModule("libkernel.sprx", 0, NULL, 0, NULL, NULL);
    WLOG("0) libkernel: handle=0x%08x", (unsigned)h);
    if (h < 0)
        return;
    sceKernelDlsym(h, "sceKernelJitCreateSharedMemory", (void **)&sceKernelJitCreateSharedMemory);
    sceKernelDlsym(h, "sceKernelJitCreateAliasOfSharedMemory", (void **)&sceKernelJitCreateAliasOfSharedMemory);
    sceKernelDlsym(h, "sceKernelJitMapSharedMemory", (void **)&sceKernelJitMapSharedMemory);
    sceKernelDlsym(h, "sceKernelAvailableFlexibleMemorySize", (void **)&sceKernelAvailableFlexibleMemorySize);
    sceKernelDlsym(h, "sceKernelAvailableDirectMemorySize", (void **)&sceKernelAvailableDirectMemorySize);
    WLOG("0) funzioni risolte: JitCreate=%p JitAlias=%p JitMap=%p flex=%p direct=%p",
         (void *)sceKernelJitCreateSharedMemory, (void *)sceKernelJitCreateAliasOfSharedMemory,
         (void *)sceKernelJitMapSharedMemory, (void *)sceKernelAvailableFlexibleMemorySize,
         (void *)sceKernelAvailableDirectMemorySize);
}

/* protezioni CPU della PS5 */
#define PP_PROT_R 0x01
#define PP_PROT_W 0x02
#define PP_PROT_X 0x04

#define PP_MARK_DIR "/data/ps_play"
#define PP_MARK "/data/ps_play/winecheck_running.txt"

/* funzione x86-64 che restituisce 0x5AFE: mov eax, 0x5AFE ; ret */
static const unsigned char kCode[] = {0xB8, 0xFE, 0x5A, 0x00, 0x00, 0xC3};
typedef int (*pp_fn)(void);

static int pp_mark_set(const char *step)
{
    FILE *f = fopen(PP_MARK, "rb");
    if (f)
    { /* l'avvio precedente e' morto qui */
        char prev[64] = {0};
        if (!fgets(prev, sizeof(prev), f))
            prev[0] = 0;
        fclose(f);
        remove(PP_MARK);
        WLOG("ATTENZIONE: l'esecuzione precedente si e' chiusa durante '%s': questa prova viene saltata", prev);
        return 0;
    }
    mkdir(PP_MARK_DIR, 0777);
    if ((f = fopen(PP_MARK, "wb")) != NULL)
    {
        fputs(step, f);
        fclose(f);
    }
    return 1;
}
static void pp_mark_clear(void) { remove(PP_MARK); }

/* 1) memoria eseguibile con l'API JIT */
static void probe_jit(void)
{
    if (!sceKernelJitCreateSharedMemory || !sceKernelJitCreateAliasOfSharedMemory || !sceKernelJitMapSharedMemory)
    {
        WLOG("1) JIT: funzioni non disponibili in questo processo");
        return;
    }
    if (!pp_mark_set("JIT"))
        return;
    const size_t sz = 0x4000; /* 16 KB */
    int hx = -1, hw = -1;
    void *px = NULL, *pw = NULL;
    int rc = sceKernelJitCreateSharedMemory(0, sz, PP_PROT_R | PP_PROT_W | PP_PROT_X, &hx);
    WLOG("1) JitCreateSharedMemory(%zu) -> rc=0x%08x handle=%d", sz, (unsigned)rc, hx);
    if (rc == 0 && hx >= 0)
    {
        rc = sceKernelJitCreateAliasOfSharedMemory(hx, PP_PROT_R | PP_PROT_W, &hw);
        WLOG("1) JitCreateAliasOfSharedMemory -> rc=0x%08x alias=%d", (unsigned)rc, hw);
        if (rc == 0 && hw >= 0)
        {
            rc = sceKernelJitMapSharedMemory(hx, PP_PROT_R | PP_PROT_X, &px);
            WLOG("1) map eseguibile -> rc=0x%08x addr=%p", (unsigned)rc, px);
            int rc2 = sceKernelJitMapSharedMemory(hw, PP_PROT_R | PP_PROT_W, &pw);
            WLOG("1) map scrivibile -> rc=0x%08x addr=%p", (unsigned)rc2, pw);
            if (rc == 0 && rc2 == 0 && px && pw)
            {
                memcpy(pw, kCode, sizeof(kCode)); /* scrittura dall'alias RW */
                __builtin___clear_cache((char *)px, (char *)px + sizeof(kCode));
                const int got = ((pp_fn)px)(); /* esecuzione dall'alias RX */
                WLOG("1) RISULTATO: codice scritto e ESEGUITO, ritorno 0x%04X (atteso 0x5AFE) -> %s", got,
                     got == 0x5AFE ? "MEMORIA ESEGUIBILE OK" : "valore sbagliato");
            }
        }
    }
    pp_mark_clear();
}

/* 2) vie classiche: mmap(PROT_EXEC) e mprotect(+X) */
static void probe_mmap_exec(void)
{
    if (!pp_mark_set("mmap/mprotect exec"))
        return;
    void *p = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
    WLOG("2) mmap(RWX) -> %p%s", p, p == MAP_FAILED ? " (errno vedi sotto)" : "");
    if (p == MAP_FAILED)
        WLOG("2) mmap(RWX) errno=%d (%s)", errno, strerror(errno));
    else
    {
        memcpy(p, kCode, sizeof(kCode));
        __builtin___clear_cache((char *)p, (char *)p + sizeof(kCode));
        const int got = ((pp_fn)p)();
        WLOG("2) mmap(RWX) eseguito -> 0x%04X %s", got, got == 0x5AFE ? "OK" : "valore sbagliato");
        munmap(p, 0x4000);
    }
    void *q = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (q != MAP_FAILED)
    {
        memcpy(q, kCode, sizeof(kCode));
        const int mp = mprotect(q, 0x4000, PROT_READ | PROT_EXEC);
        WLOG("2) mprotect(RW -> RX) -> %d%s", mp, mp ? "" : " (ora provo a eseguire)");
        if (mp != 0)
            WLOG("2) mprotect errno=%d (%s)", errno, strerror(errno));
        else
        {
            __builtin___clear_cache((char *)q, (char *)q + sizeof(kCode));
            const int got = ((pp_fn)q)();
            WLOG("2) mprotect eseguito -> 0x%04X %s", got, got == 0x5AFE ? "OK" : "valore sbagliato");
        }
        munmap(q, 0x4000);
    }
    pp_mark_clear();
}

/* 3) spazio di indirizzi: riserve grandi (Wine ne chiede molte) */
static void probe_address_space(void)
{
    if (!pp_mark_set("spazio di indirizzi"))
        return;
    const size_t sizes[] = {1ull << 30, 4ull << 30};
    for (int i = 0; i < 2; ++i)
    {
        void *p = mmap(NULL, sizes[i], PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
        WLOG("3) riserva di %zu MB -> %s%p", sizes[i] >> 20, p == MAP_FAILED ? "FALLITA, errno " : "", p);
        if (p == MAP_FAILED)
            WLOG("3)   errno=%d (%s)", errno, strerror(errno));
        else
            munmap(p, sizes[i]);
    }
    pp_mark_clear();
}

/* 4) memoria sotto i 4 GB (programmi Windows a 32 bit) */
static void probe_low_memory(void)
{
    if (!pp_mark_set("memoria bassa 32 bit"))
        return;
    void *want = (void *)(uintptr_t)0x20000000; /* 512 MB */
    void *p = mmap(want, 0x100000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED)
        WLOG("4) mappa a 0x20000000 FALLITA, errno=%d (%s)", errno, strerror(errno));
    else
    {
        WLOG("4) mappa sotto i 4 GB -> %p %s", p, (uintptr_t)p < 0x100000000ull ? "OK (indirizzo basso)" : "ma indirizzo ALTO");
        munmap(p, 0x100000);
    }
    pp_mark_clear();
}

/* 5) memoria disponibile */
static void probe_memory_budget(void)
{
    if (sceKernelAvailableFlexibleMemorySize)
    {
        size_t fx = 0;
        const int rc = sceKernelAvailableFlexibleMemorySize(&fx);
        WLOG("5) memoria flessibile disponibile: %zu MB (rc=0x%08x)", fx >> 20, (unsigned)rc);
    }
    if (sceKernelAvailableDirectMemorySize)
    {
        off_t s = 0;
        size_t sz = 0;
        const int rc = sceKernelAvailableDirectMemorySize(0, 0x1000000000ull, 0x4000, &s, &sz);
        WLOG("5) memoria diretta disponibile: %zu MB (rc=0x%08x)", sz >> 20, (unsigned)rc);
    }
}

void pp_winecheck_run(void)
{
    WLOG("==== diagnosi Wine su PS5: inizio ====");
    pp_resolve();
    probe_jit();
    probe_mmap_exec();
    probe_address_space();
    probe_low_memory();
    probe_memory_budget();
    WLOG("==== diagnosi Wine su PS5: fine ====");
}
