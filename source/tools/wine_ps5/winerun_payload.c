/* PS Play - avvio di Wine sulla PS5 (tappa 3, prima accensione).
 *
 * Il caricatore "wine" normalmente carica ntdll.so e chiama __wine_main. Qui facciamo lo
 * stesso dentro un payload, perché la PS5 non avvia secondi processi.
 *
 * Prima di partire prepara l'ambiente (prefisso, percorsi dei moduli, log di Wine) e scrive
 * ogni passo in /data/ps_play/logs/winerun.log; l'uscita di Wine (stdout e stderr) finisce in
 * /data/ps_play/logs/wine_out.log, così i messaggi si leggono anche senza console.
 *
 * Argomento: il programma Windows da avviare (predefinito: wineboot, che crea il prefisso).
 */
#include <dlfcn.h>
#include <signal.h>
#include <ucontext.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define WROOT "/data/ps_play/wine"

static FILE *g_log;
static void L(const char *fmt, ...)
{
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    printf("[winerun] %s\n", b);
    fflush(stdout);
    if (g_log)
    {
        fprintf(g_log, "%s\n", b);
        fflush(g_log);
    }
}

static int exists(const char *p) { return access(p, R_OK) == 0; }

/* ---- diagnosi: dove e perche' Wine si ferma ----
 * Scritture dirette sul file (niente stdio nel gestore di segnale). */
static void raw_log(const char *s)
{
    int fd = open("/data/ps_play/logs/winerun.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) return;
    write(fd, s, strlen(s));
    close(fd);
}
static void hex64(char *out, uint64_t v)
{
    static const char h[] = "0123456789abcdef";
    out[0] = '0'; out[1] = 'x';
    for (int i = 0; i < 16; i++) out[2 + i] = h[(v >> ((15 - i) * 4)) & 15];
    out[18] = 0;
}
static uint64_t g_wine_main_addr; /* per calcolare l'offset del crash dentro ntdll.so */

static void on_crash(int sig, siginfo_t *si, void *ctx)
{
    char a[20], line[512];
    raw_log("\n==== CRASH dentro Wine ====\n");
    snprintf(line, sizeof(line), "segnale %d, indirizzo che ha fallito ", sig);
    raw_log(line);
    hex64(a, (uint64_t)(uintptr_t)(si ? si->si_addr : 0));
    raw_log(a);
    raw_log("\n");
    if (ctx)
    {
        /* schema dei registri PS5 (verificato sui rapporti di PS Play): rip all'indice 26 */
        const uint64_t *q = (const uint64_t *)&((ucontext_t *)ctx)->uc_mcontext;
        uint64_t rip = q[26];
        if (!(q[27] != 0 && q[27] < 0x100)) rip = q[20]; /* schema FreeBSD, per sicurezza */
        hex64(a, rip);
        raw_log("rip ");
        raw_log(a);
        /* niente ricerca del modulo: la funzione di sistema usata prima scriveva oltre una
         * struttura di dimensione sconosciuta. Con l'indirizzo di __wine_main (scritto
         * all'avvio) si calcola l'offset dentro ntdll.so e quindi la riga del sorgente. */
        if (g_wine_main_addr)
        {
            raw_log("  (__wine_main = ");
            hex64(a, g_wine_main_addr);
            raw_log(a);
            raw_log(")");
        }
        raw_log("\n");
    }
    raw_log("(i passi raggiunti sono in wine_trace.log)\n");
    _exit(128 + sig);
}
/* battito: ogni 3 s scrive "processo vivo" in winerun.log.
 * v7.62: SOLO chiamate di sistema dirette (open/write/close/nanosleep), niente libreria C.
 * Sulla console il battito non scriveva nemmeno una riga: se il thread principale resta
 * bloccato dentro il caricatore dinamico (sospetto: dlsym(RTLD_DEFAULT)), anche una chiamata
 * di libreria del battito puo' fermarsi sullo stesso lucchetto. Cosi' invece il battito
 * continua finche' il processo e' vivo. Numeri FreeBSD: write 4, open 5, close 6, nanosleep 240. */
static long sys3(long n, long a, long b, long c)
{
    long rc;
    register long r10 __asm__("r10") = 0;
    (void)r10;
    __asm__ volatile("syscall\n\t"
                     "jnc 1f\n\t"
                     "negq %%rax\n\t"
                     "1:"
                     : "=a"(rc)
                     : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return rc;
}
static void *heartbeat(void *arg)
{
    (void)arg;
    static const char path[] = "/data/ps_play/logs/winerun.log";
    for (int n = 1; n <= 200; n++)
    {
        struct { long s, ns; } ts = {3, 0};
        sys3(240, (long)&ts, 0, 0); /* nanosleep */
        char line[64];
        int k = 0;
        const char *p1 = "battito ";
        while (*p1) line[k++] = *p1++;
        char num[12];
        int d = 0, v = n;
        do { num[d++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (d) line[k++] = num[--d];
        const char *p2 = " (ogni 3 s): processo vivo\n";
        while (*p2) line[k++] = *p2++;
        const long fd = sys3(5, (long)path, 0x1 | 0x8 | 0x200, 0666); /* O_WRONLY|O_APPEND|O_CREAT */
        if (fd >= 0)
        {
            sys3(4, fd, (long)line, k);
            sys3(6, fd, 0, 0);
        }
    }
    return NULL;
}

static void on_exit_log(void)
{
    raw_log("Wine e' uscito normalmente (exit) senza crash: vedi wine_trace.log per l'ultimo passo\n");
}

int main(int argc, char **argv)
{
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    g_log = fopen("/data/ps_play/logs/winerun.log", "w");
    L("==== avvio di Wine sulla PS5 ====");

    /* i messaggi di Wine su un file: senza console non si vedrebbero */
    const int out = open("/data/ps_play/logs/wine_out.log", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out >= 0)
    {
        dup2(out, 1);
        dup2(out, 2);
    }

    mkdir(WROOT, 0777);
    mkdir(WROOT "/prefix", 0777);

    /* ambiente: Wine li legge all'avvio */
    setenv("WINEPREFIX", WROOT "/prefix", 1);
    setenv("WINEDLLPATH", WROOT "/x86_64-windows", 1);
    setenv("WINELOADER", WROOT "/bin/wine", 1);
    setenv("WINE_NTDLL_SO", WROOT "/lib/ntdll.so", 1);  /* riserva se dladdr non risponde */
    /* Wine normalmente si RILANCIA con exec (reexec_loader), cosa che la PS5 non permette:
     * questa variabile gli dice che e' gia' stato lanciato nel modo giusto */
    setenv("WINELOADERNOEXEC", "1", 1);
    setenv("WINEDEBUG", getenv("WINEDEBUG") ? getenv("WINEDEBUG") : "+loaddll,+module,+server", 1);
    setenv("HOME", "/data/ps_play", 1);
    setenv("TMPDIR", "/data/ps_play/tmp", 1);
    mkdir("/data/ps_play/tmp", 0777);

    {
        static const char *const need[] = {WROOT "/lib/ntdll.so", WROOT "/lib/wineserver.so",
                                           WROOT "/x86_64-windows/ntdll.dll",
                                           WROOT "/x86_64-windows/wineboot.exe"};
        unsigned i;
        int missing = 0;
        for (i = 0; i < sizeof(need) / sizeof(need[0]); i++)
        {
            const int ok = exists(need[i]);
            L("%s: %s", need[i], ok ? "presente" : "MANCANTE");
            missing += !ok;
        }
        if (missing)
        {
            L("==== fine: mancano %d file. Copia TUTTA la cartella wine in %s ====", missing, WROOT);
            if (g_log) fclose(g_log);
            return 1;
        }
    }

    void *h = dlopen(WROOT "/lib/ntdll.so", RTLD_NOW);
    L("dlopen(ntdll.so) -> %p", h);
    if (!h)
    {
        const char *e = dlerror();
        L("errore: %s", e ? e : "(nessun dettaglio)");
        L("==== fine: la libreria non si carica ====");
        if (g_log) fclose(g_log);
        return 1;
    }
    void (*wine_main)(int, char **) = (void (*)(int, char **))dlsym(h, "__wine_main");
    L("__wine_main -> %p", (void *)wine_main);
    g_wine_main_addr = (uint64_t)(uintptr_t)wine_main;
    if (!wine_main)
    {
        L("==== fine: punto d'ingresso non trovato ====");
        if (g_log) fclose(g_log);
        return 1;
    }

    static char a0[] = WROOT "/bin/wine";
    char a1[256];
    /* il programma da avviare: argomento, oppure run.txt scritto dalla pagina Wine dell'app */
    a1[0] = 0;
    if (argc > 1)
        snprintf(a1, sizeof(a1), "%s", argv[1]);
    else
    {
        FILE *rf = fopen(WROOT "/run.txt", "rb");
        if (rf)
        {
            char nm[128] = {0};
            if (fgets(nm, sizeof(nm), rf))
            {
                char *e = nm + strcspn(nm, "\r\n");
                *e = 0;
                if (nm[0])
                    snprintf(a1, sizeof(a1), nm[0] == '/' ? "%s" : WROOT "/x86_64-windows/%s", nm);
            }
            fclose(rf);
            remove(WROOT "/run.txt");
        }
    }
    if (!a1[0])
        snprintf(a1, sizeof(a1), "%s", WROOT "/x86_64-windows/wineboot.exe");
    char *wargv[3] = {a0, a1, NULL};
    /* gestore dei crash e registrazione dell'uscita, PRIMA di entrare in Wine */
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = on_crash;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGILL, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);
        sigaction(SIGFPE, &sa, NULL);
        atexit(on_exit_log);
        remove("/data/ps_play/logs/wine_trace.log");
        /* pthread_create risolta a tempo di esecuzione: un simbolo mancante non deve impedire
         * il caricamento del payload */
        typedef int (*pcreate_t)(void *, const void *, void *(*)(void *), void *);
        pcreate_t pc = (pcreate_t)dlsym(RTLD_DEFAULT, "pthread_create");
        if (!pc)
        {
            void *hk = dlopen("libkernel.sprx", RTLD_LAZY);
            if (hk) pc = (pcreate_t)dlsym(hk, "pthread_create");
        }
        static unsigned char tid_storage[64];
        if (pc && pc(tid_storage, NULL, heartbeat, NULL) == 0)
            L("battito avviato (ogni 3 s)");
        else
            L("battito NON avviato (pthread_create non disponibile)");
    }
    L("chiamo __wine_main con: %s %s", a0, a1);
    L("(da qui in poi i messaggi sono in wine_out.log)");
    if (g_log)
    {
        fclose(g_log);
        g_log = NULL;
    }
    wine_main(2, wargv);
    /* se torna, Wine e' uscito da solo: lo si registra (normalmente non ritorna) */
    g_log = fopen("/data/ps_play/logs/winerun.log", "a");
    L("__wine_main e' tornato: Wine e' uscito");
    if (g_log) fclose(g_log);
    return 0;
}
