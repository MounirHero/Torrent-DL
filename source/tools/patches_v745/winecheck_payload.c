/* PS Play - diagnosi "Wine su PS5", versione payload (v7.44).
 *
 * Gira fuori dall'app, con i privilegi del jailbreak: se una prova fa saltare il processo,
 * muore solo il payload e l'app resta aperta. Scrive in /data/ps_play/logs/winecheck.log
 * (e su stdout, che elfldr mostra).
 *
 * Dalla diagnosi v7.43 dentro l'app sappiamo gia':
 *  - sceKernelDlsym sull'handle di libkernel (0x2001) NON risolve nulla;
 *  - mmap(PROT_READ|WRITE|EXEC) riesce, ma la pagina NON e' eseguibile: saltarci sopra da'
 *    SIGSEGV con codice "permesso negato" (il sistema separa scrittura ed esecuzione).
 * Qui si prova quindi la via giusta: l'API JIT, piu' dlopen/dlsym veri.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROT_CPU_READ 0x01
#define PROT_CPU_WRITE 0x02
#define PROT_CPU_EXEC 0x04

static FILE *g_log;
static void L(const char *fmt, ...)
{
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    printf("[winecheck] %s\n", buf);
    fflush(stdout);
    if (g_log)
    {
        fprintf(g_log, "%s\n", buf);
        fflush(g_log);
    }
}

/* importate direttamente: in un payload il collegamento avviene al caricamento e un simbolo
 * mancante fa fallire solo il payload */
extern int sceKernelJitCreateSharedMemory(int flags, size_t size, int prot, int *handle);
extern int sceKernelJitCreateAliasOfSharedMemory(int handle, int prot, int *alias);
extern int sceKernelJitMapSharedMemory(int handle, int prot, void **addr);
extern int sceKernelAvailableFlexibleMemorySize(size_t *size);

/* funzione x86-64: mov eax, 0x5AFE ; ret */
static const unsigned char kCode[] = {0xB8, 0xFE, 0x5A, 0x00, 0x00, 0xC3};
typedef int (*fn_t)(void);

static void probe_jit(void)
{
    int hx = -1, hw = -1;
    const size_t sz = 0x4000;

    int rc = sceKernelJitCreateSharedMemory(0, sz, PROT_CPU_READ | PROT_CPU_WRITE | PROT_CPU_EXEC, &hx);
    L("1) JitCreateSharedMemory(%zu) -> rc=0x%08x handle=%d", sz, (unsigned)rc, hx);
    if (rc != 0)
        return;
    rc = sceKernelJitCreateAliasOfSharedMemory(hx, PROT_CPU_READ | PROT_CPU_WRITE, &hw);
    L("1) JitCreateAliasOfSharedMemory -> rc=0x%08x alias=%d", (unsigned)rc, hw);
    if (rc != 0)
        return;

    /* v7.45: gli handle sono descrittori di file: due mmap SEPARATE (prima le due mappature
     * finivano sullo stesso indirizzo e la seconda sostituiva la prima) */
    void *px = mmap(0, sz, PROT_READ | PROT_EXEC, MAP_SHARED, hx, 0);
    void *pw = mmap(0, sz, PROT_READ | PROT_WRITE, MAP_SHARED, hw, 0);
    L("1) mmap eseguibile=%p  scrivibile=%p", px, pw);
    if (px == MAP_FAILED || pw == MAP_FAILED)
    {
        L("1) mmap fallita, errno=%d (%s); provo sceKernelJitMapSharedMemory con indirizzi distinti",
          errno, strerror(errno));
        px = (void *)(uintptr_t)0x920000000ull;
        pw = (void *)(uintptr_t)0x930000000ull;
        const int r1 = sceKernelJitMapSharedMemory(hx, PROT_CPU_READ | PROT_CPU_EXEC, &px);
        const int r2 = sceKernelJitMapSharedMemory(hw, PROT_CPU_READ | PROT_CPU_WRITE, &pw);
        L("1) JitMap eseguibile=%p (rc=0x%08x)  scrivibile=%p (rc=0x%08x)", px, (unsigned)r1, pw, (unsigned)r2);
        if (r1 != 0 || r2 != 0)
            return;
    }
    if (px == pw)
    {
        L("1) ATTENZIONE: stesso indirizzo per le due mappature: non eseguo (sarebbe un crash)");
        return;
    }
    memcpy(pw, kCode, sizeof(kCode));
    __builtin___clear_cache((char *)px, (char *)px + sizeof(kCode));
    /* verifica PRIMA di saltarci: il codice deve essere visibile dalla mappatura eseguibile */
    if (memcmp(px, kCode, sizeof(kCode)) != 0)
    {
        L("1) il codice NON e' visibile dalla mappatura eseguibile: non eseguo");
        return;
    }
    L("1) codice visibile da entrambe le mappature; ora eseguo...");
    const int got = ((fn_t)px)();
    L("1) RISULTATO: ritorno 0x%04X (atteso 0x5AFE) -> %s", got,
      got == 0x5AFE ? "MEMORIA ESEGUIBILE OK: il caricatore di programmi Windows e' possibile"
                    : "valore sbagliato");
}

/* mmap con alias: due mappature dello stesso file di memoria condivisa (via shm_open) */
static void probe_shm_alias(void)
{
    const char *name = "/psplay_wx";
    shm_unlink(name);
    const int fd = shm_open(name, O_RDWR | O_CREAT, 0666);
    L("2) shm_open -> fd=%d%s", fd, fd < 0 ? " (errno vedi sotto)" : "");
    if (fd < 0)
    {
        L("2) errno=%d (%s)", errno, strerror(errno));
        return;
    }
    if (ftruncate(fd, 0x4000) != 0)
        L("2) ftruncate errno=%d (%s)", errno, strerror(errno));
    void *pw = mmap(0, 0x4000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    void *px = mmap(0, 0x4000, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
    L("2) mappa scrivibile=%p eseguibile=%p", pw, px);
    if (pw != MAP_FAILED && px != MAP_FAILED)
    {
        memcpy(pw, kCode, sizeof(kCode));
        __builtin___clear_cache((char *)px, (char *)px + sizeof(kCode));
        L("2) eseguo dalla mappatura RX...");
        const int got = ((fn_t)px)();
        L("2) RISULTATO: ritorno 0x%04X -> %s", got, got == 0x5AFE ? "OK" : "valore sbagliato");
    }
    shm_unlink(name);
}

static void probe_space(void)
{
    const size_t sizes[] = {1ull << 30, 4ull << 30};
    for (int i = 0; i < 2; ++i)
    {
        void *p = mmap(0, sizes[i], PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
        if (p == MAP_FAILED)
            L("3) riserva di %zu MB FALLITA, errno=%d (%s)", sizes[i] >> 20, errno, strerror(errno));
        else
        {
            L("3) riserva di %zu MB -> %p OK", sizes[i] >> 20, p);
            munmap(p, sizes[i]);
        }
    }
    void *p = mmap((void *)(uintptr_t)0x20000000, 0x100000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED)
        L("4) memoria sotto i 4 GB FALLITA, errno=%d (%s)", errno, strerror(errno));
    else
    {
        L("4) memoria sotto i 4 GB -> %p %s", p, (uintptr_t)p < 0x100000000ull ? "OK (32 bit possibile)" : "ma indirizzo ALTO");
        munmap(p, 0x100000);
    }
    size_t fx = 0;
    if (sceKernelAvailableFlexibleMemorySize(&fx) == 0)
        L("5) memoria flessibile disponibile: %zu MB", fx >> 20);
}

/* dlopen/dlsym veri: servono a Wine per caricare le librerie di sistema */
static void probe_dlfcn(void)
{
    void *h = dlopen("libkernel.sprx", RTLD_LAZY);
    L("6) dlopen(libkernel.sprx) -> %p", h);
    if (h)
    {
        void *s = dlsym(h, "sceKernelJitCreateSharedMemory");
        L("6) dlsym(sceKernelJitCreateSharedMemory) -> %p", s);
    }
}

int main(void)
{
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    g_log = fopen("/data/ps_play/logs/winecheck.log", "w");
    L("==== diagnosi Wine su PS5 (payload) ====");
    probe_space();   /* v7.45: prima le prove che non possono far saltare il payload */
    probe_dlfcn();
    probe_jit();
    probe_shm_alias();
    L("==== fine ====");
    if (g_log)
        fclose(g_log);
    return 0;
}
