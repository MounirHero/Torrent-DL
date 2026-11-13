/* PS Play - tappa 3 del porting di Wine: le tre condizioni dell'architettura di Wine.
 *
 * 1) TEB tramite il registro GS. Il codice Windows legge la propria struttura di thread con
 *    "mov rax, gs:[0x30]". Wine su FreeBSD usa amd64_set_gsbase(); l'SDK della PS5 non la
 *    esporta, ma esporta sysarch(), che e' la chiamata sottostante (AMD64_SET_GSBASE = 131).
 *    Senza questo, nessun programma Windows vero puo' girare.
 * 2) Secondo processo. Wine usa "wineserver", un processo separato che tiene lo stato di
 *    Windows. fork() e sceKernelSpawn stanno solo in libkernel_sys (non disponibile qui);
 *    posix_spawn c'e' in libSceLibcInternal: funziona davvero? L'errore restituito lo dice
 *    (file inesistente = la chiamata esiste; non implementata = serve un'altra strada).
 * 3) Comunicazione fra client e server: socketpair con passaggio di descrittori di file
 *    (Wine li passa cosi'), e gestione dei segnali con ripristino (Wine trasforma gli errori
 *    di memoria in eccezioni Windows), compresa una pila separata per i segnali.
 *
 * Risultati in /data/ps_play/logs/wine3.log.
 */
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <pthread.h>
#include <unistd.h>

#define AMD64_GET_FSBASE 128
#define AMD64_SET_FSBASE 129
#define AMD64_GET_GSBASE 130
#define AMD64_SET_GSBASE 131

extern int sysarch(int number, void *args);

static FILE *g_log;
static void L(const char *fmt, ...)
{
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    printf("[wine3] %s\n", b);
    fflush(stdout);
    if (g_log)
    {
        fprintf(g_log, "%s\n", b);
        fflush(g_log);
    }
}

/* ---- 1) TEB tramite GS ---- */
static void *read_gs_30(void)
{
    void *v = 0;
    __asm__ volatile("movq %%gs:0x30, %0" : "=r"(v));
    return v;
}

static void probe_gsbase(void)
{
    void *old = 0;
    const int rcg = sysarch(AMD64_GET_GSBASE, &old);
    L("1) sysarch(GET_GSBASE) -> rc=%d valore attuale=%p%s", rcg, old, rcg ? " (errno vedi sotto)" : "");
    if (rcg)
        L("1)   errno=%d (%s)", errno, strerror(errno));

    /* finto TEB: alla posizione 0x30 il codice Windows si aspetta l'indirizzo del TEB stesso */
    void *teb = mmap(0, 0x4000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (teb == MAP_FAILED)
    {
        L("1) memoria per il TEB non ottenuta");
        return;
    }
    *(void **)((char *)teb + 0x30) = teb;
    void *arg = teb;
    const int rcs = sysarch(AMD64_SET_GSBASE, &arg);
    L("1) sysarch(SET_GSBASE, %p) -> rc=%d%s", teb, rcs, rcs ? "" : " ok");
    if (rcs)
    {
        L("1)   errno=%d (%s) -> il TEB andra' ottenuto in altro modo", errno, strerror(errno));
        return;
    }
    void *got = read_gs_30();
    L("1) RISULTATO: gs:[0x30] = %p (atteso %p) -> %s", got, teb,
      got == teb ? "TEB FUNZIONANTE: il codice Windows puo' girare" : "valore diverso");
    /* ripristino, altrimenti le funzioni di sistema successive impazziscono */
    void *back = old;
    sysarch(AMD64_SET_GSBASE, &back);
    L("1) GS ripristinato al valore originale");
    munmap(teb, 0x4000);
}

/* ---- 2) secondo processo (wineserver) ---- */
extern char **environ;
static void probe_spawn(const char *self)
{
    pid_t pid = 0;
    char *const argv_no[] = {(char *)"/data/ps_play/__non_esiste__", 0};
    int rc = posix_spawn(&pid, argv_no[0], 0, 0, argv_no, environ);
    L("2) posix_spawn(file inesistente) -> rc=%d (%s)", rc,
      rc == ENOENT ? "ENOENT: la chiamata ESISTE, mancava solo il file"
      : rc == ENOSYS ? "ENOSYS: non implementata"
                     : strerror(rc));
    if (rc == ENOENT && self)
    {
        char *const argv_self[] = {(char *)self, (char *)"--figlio", 0};
        rc = posix_spawn(&pid, self, 0, 0, argv_self, environ);
        L("2) posix_spawn(se stesso) -> rc=%d pid=%d", rc, (int)pid);
        if (rc == 0)
        {
            int st = 0;
            const pid_t w = waitpid(pid, &st, 0);
            L("2) RISULTATO: secondo processo AVVIATO (waitpid %d, stato %d): wineserver puo' girare separato",
              (int)w, st);
            return;
        }
    }
    L("2) conclusione: wineserver dovra' girare come THREAD dentro lo stesso processo");
}

/* ---- 3a) socketpair con passaggio di descrittori ---- */
static void probe_fdpass(void)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
    {
        L("3) socketpair FALLITA, errno=%d (%s)", errno, strerror(errno));
        return;
    }
    L("3) socketpair -> fd %d e %d", sv[0], sv[1]);
    const int payload_fd = open("/data/ps_play/logs", O_RDONLY);
    char cbuf[CMSG_SPACE(sizeof(int))];
    memset(cbuf, 0, sizeof(cbuf));
    char data = 'W';
    struct iovec io = {&data, 1};
    struct msghdr m;
    memset(&m, 0, sizeof(m));
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = cbuf;
    m.msg_controllen = sizeof(cbuf);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &payload_fd, sizeof(int));
    const ssize_t sent = sendmsg(sv[0], &m, 0);
    char rb = 0;
    struct iovec rio = {&rb, 1};
    char rcbuf[CMSG_SPACE(sizeof(int))];
    struct msghdr rm;
    memset(&rm, 0, sizeof(rm));
    rm.msg_iov = &rio;
    rm.msg_iovlen = 1;
    rm.msg_control = rcbuf;
    rm.msg_controllen = sizeof(rcbuf);
    const ssize_t got = recvmsg(sv[1], &rm, 0);
    int newfd = -1;
    struct cmsghdr *rc2 = CMSG_FIRSTHDR(&rm);
    if (rc2 && rc2->cmsg_type == SCM_RIGHTS)
        memcpy(&newfd, CMSG_DATA(rc2), sizeof(int));
    L("3) passaggio di descrittori: inviati %zd, ricevuti %zd, fd ricevuto %d -> %s", sent, got, newfd,
      newfd >= 0 ? "OK (il protocollo di wineserver puo' funzionare)" : "NON RIUSCITO");
    if (newfd >= 0)
        close(newfd);
    close(payload_fd);
    close(sv[0]);
    close(sv[1]);
}

/* ---- 3b) segnali con ripristino (eccezioni Windows) ---- */
static sigjmp_buf g_jmp;
static volatile int g_hit;
static void on_segv(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)ctx;
    g_hit = 1;
    siglongjmp(g_jmp, 1);
}
static void probe_signals(void)
{
    stack_t ss;
    ss.ss_sp = mmap(0, SIGSTKSZ * 4, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    ss.ss_size = SIGSTKSZ * 4;
    ss.ss_flags = 0;
    const int rss = (ss.ss_sp == MAP_FAILED) ? -1 : sigaltstack(&ss, 0);
    L("4) pila separata per i segnali -> %s", rss == 0 ? "OK" : "non disponibile");

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_segv;
    sa.sa_flags = SA_SIGINFO | (rss == 0 ? SA_ONSTACK : 0);
    sigemptyset(&sa.sa_mask);
    struct sigaction old;
    if (sigaction(SIGSEGV, &sa, &old) != 0)
    {
        L("4) sigaction FALLITA, errno=%d", errno);
        return;
    }
    if (sigsetjmp(g_jmp, 1) == 0)
    {
        volatile int *bad = (volatile int *)(uintptr_t)0x10;
        *bad = 1; /* errore voluto */
        L("4) nessun segnale ricevuto (inatteso)");
    }
    else
        L("4) RISULTATO: errore di memoria intercettato e ripreso -> %s",
          g_hit ? "le eccezioni Windows sono realizzabili" : "?");
    sigaction(SIGSEGV, &old, 0);
}

/* ---- 3c) thread con GS proprio ---- */
static void *thread_fn(void *arg)
{
    void *teb = arg;
    void *a = teb;
    const int rc = sysarch(AMD64_SET_GSBASE, &a);
    void *got = rc ? (void *)-1 : read_gs_30();
    L("5) thread: SET_GSBASE rc=%d, gs:[0x30]=%p -> %s", rc, got,
      got == teb ? "ogni thread puo' avere il suo TEB" : "non riuscito");
    return 0;
}
static void probe_thread_teb(void)
{
    void *teb = mmap(0, 0x4000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (teb == MAP_FAILED)
        return;
    *(void **)((char *)teb + 0x30) = teb;
    pthread_t t;
    if (pthread_create(&t, 0, thread_fn, teb) == 0)
        pthread_join(t, 0);
    else
        L("5) creazione del thread non riuscita");
    munmap(teb, 0x4000);
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--figlio") == 0)
        return 7; /* avviato come secondo processo dalla prova 2 */
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    g_log = fopen("/data/ps_play/logs/wine3.log", "w");
    L("==== tappa 3: condizioni dell'architettura di Wine ====");
    probe_fdpass();
    probe_signals();
    probe_spawn(argc > 0 ? argv[0] : 0);
    probe_gsbase();
    probe_thread_teb();
    L("==== fine ====");
    if (g_log)
        fclose(g_log);
    return 0;
}
