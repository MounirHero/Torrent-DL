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
#include <pthread.h>
#include <signal.h>
#include <dlfcn.h>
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

/* v7.48: funzioni a rischio risolte a tempo di esecuzione. Se vengono collegate direttamente
 * e il firmware non le esporta, il payload NON VIENE CARICATO (e' successo con la v7.47:
 * inviato sei volte, nessun file di log creato). */
typedef int (*sysarch_t)(int, void *);
typedef int (*spawn_t)(pid_t *, const char *, const void *, const void *, char *const[], char *const[]);
typedef pid_t (*waitpid_t)(pid_t, int *, int);
typedef int (*socketpair_t)(int, int, int, int[2]);
typedef ssize_t (*sendmsg_t)(int, const struct msghdr *, int);
typedef ssize_t (*recvmsg_t)(int, struct msghdr *, int);
typedef int (*sigaltstack_t)(const stack_t *, stack_t *);
typedef int (*sigaction_t)(int, const struct sigaction *, struct sigaction *);
typedef int (*pcreate_t)(pthread_t *, const void *, void *(*)(void *), void *);
typedef int (*pjoin_t)(pthread_t, void **);

static sysarch_t p_sysarch;
static spawn_t p_posix_spawn;
static waitpid_t p_waitpid;
static socketpair_t p_socketpair;
static sendmsg_t p_sendmsg;
static recvmsg_t p_recvmsg;
static sigaltstack_t p_sigaltstack;
static sigaction_t p_sigaction;
static pcreate_t p_pthread_create;
static pjoin_t p_pthread_join;

/* riserva: sysarch come chiamata di sistema FreeBSD (numero 165) */
static int sysarch_via_syscall(int number, void *args)
{
    long rc;
    register long r10 __asm__("r10") = 0;
    (void)r10;
    __asm__ volatile("movq %1, %%rdi\n\t"
                     "movq %2, %%rsi\n\t"
                     "movl $165, %%eax\n\t"
                     "syscall\n\t"
                     "jnc 1f\n\t"
                     "negq %%rax\n\t"
                     "1:"
                     : "=a"(rc)
                     : "r"((long)number), "r"((long)(uintptr_t)args)
                     : "rdi", "rsi", "rcx", "r11", "memory");
    if (rc < 0)
    {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

static void *dl_try(void *const *handles, int n, const char *name)
{
    for (int i = 0; i < n; ++i)
        if (handles[i])
        {
            void *s = dlsym(handles[i], name);
            if (s)
                return s;
        }
    return 0;
}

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
    if (!p_sysarch) { L("1) sysarch non disponibile: il TEB andra' ottenuto in altro modo"); return; }
    const int rcg = p_sysarch(AMD64_GET_GSBASE, &old);
    L("1) sysarch(GET_GSBASE) -> rc=%d valore attuale=%p%s", rcg, old, rcg ? " (errno vedi sotto)" : "");
    if (rcg)
        L("1)   errno=%d", errno);

    /* finto TEB: alla posizione 0x30 il codice Windows si aspetta l'indirizzo del TEB stesso */
    void *teb = mmap(0, 0x4000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (teb == MAP_FAILED)
    {
        L("1) memoria per il TEB non ottenuta");
        return;
    }
    *(void **)((char *)teb + 0x30) = teb;
    void *arg = teb;
    const int rcs = p_sysarch(AMD64_SET_GSBASE, &arg);
    L("1) sysarch(SET_GSBASE, %p) -> rc=%d%s", teb, rcs, rcs ? "" : " ok");
    if (rcs)
    {
        L("1)   errno=%d (%s) -> il TEB andra' ottenuto in altro modo", errno);
        return;
    }
    void *got = read_gs_30();
    L("1) RISULTATO: gs:[0x30] = %p (atteso %p) -> %s", got, teb,
      got == teb ? "TEB FUNZIONANTE: il codice Windows puo' girare" : "valore diverso");
    /* ripristino, altrimenti le funzioni di sistema successive impazziscono */
    void *back = old;
    p_sysarch(AMD64_SET_GSBASE, &back);
    L("1) GS ripristinato al valore originale");
    munmap(teb, 0x4000);
}

/* ---- 2) secondo processo (wineserver) ---- */
static void probe_spawn(const char *self)
{
    pid_t pid = 0;
    if (!p_posix_spawn)
    {
        L("2) posix_spawn non disponibile: wineserver dovra' girare come THREAD nello stesso processo");
        return;
    }
    char *const argv_no[] = {(char *)"/data/ps_play/__non_esiste__", 0};
    int rc = p_posix_spawn(&pid, argv_no[0], 0, 0, argv_no, 0);
    L("2) posix_spawn(file inesistente) -> rc=%d", rc,
      rc == ENOENT ? "ENOENT: la chiamata ESISTE, mancava solo il file"
      : rc == ENOSYS ? "ENOSYS: non implementata" : "altro errore");
    if (rc == ENOENT && self)
    {
        char *const argv_self[] = {(char *)self, (char *)"--figlio", 0};
        rc = p_posix_spawn(&pid, self, 0, 0, argv_self, 0);
        L("2) posix_spawn(se stesso) -> rc=%d pid=%d", rc, (int)pid);
        if (rc == 0)
        {
            int st = 0;
            const pid_t w = p_waitpid ? p_waitpid(pid, &st, 0) : -1;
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
    if (!p_socketpair || !p_sendmsg || !p_recvmsg)
    {
        L("3) socketpair/sendmsg/recvmsg non disponibili: il protocollo di wineserver andra' rifatto");
        return;
    }
    if (p_socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
    {
        L("3) socketpair FALLITA, errno=%d", errno);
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
    const ssize_t sent = p_sendmsg(sv[0], &m, 0);
    char rb = 0;
    struct iovec rio = {&rb, 1};
    char rcbuf[CMSG_SPACE(sizeof(int))];
    struct msghdr rm;
    memset(&rm, 0, sizeof(rm));
    rm.msg_iov = &rio;
    rm.msg_iovlen = 1;
    rm.msg_control = rcbuf;
    rm.msg_controllen = sizeof(rcbuf);
    const ssize_t got = p_recvmsg(sv[1], &rm, 0);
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
static jmp_buf g_jmp;
static volatile int g_hit;
static void on_segv(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)ctx;
    g_hit = 1;
    longjmp(g_jmp, 1);
}
static void probe_signals(void)
{
    stack_t ss;
    ss.ss_sp = mmap(0, SIGSTKSZ * 4, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    ss.ss_size = SIGSTKSZ * 4;
    ss.ss_flags = 0;
    const int rss = (ss.ss_sp == MAP_FAILED || !p_sigaltstack) ? -1 : p_sigaltstack(&ss, 0);
    L("4) pila separata per i segnali -> %s", rss == 0 ? "OK" : "non disponibile");

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_segv;
    sa.sa_flags = SA_SIGINFO | (rss == 0 ? SA_ONSTACK : 0);
    memset(&sa.sa_mask, 0, sizeof(sa.sa_mask));
    struct sigaction old;
    if (!p_sigaction)
    {
        L("4) sigaction non disponibile: le eccezioni Windows andranno gestite in altro modo");
        return;
    }
    if (p_sigaction(SIGSEGV, &sa, &old) != 0)
    {
        L("4) sigaction FALLITA, errno=%d", errno);
        return;
    }
    if (setjmp(g_jmp) == 0)
    {
        volatile int *bad = (volatile int *)(uintptr_t)0x10;
        *bad = 1; /* errore voluto */
        L("4) nessun segnale ricevuto (inatteso)");
    }
    else
        L("4) RISULTATO: errore di memoria intercettato e ripreso -> %s",
          g_hit ? "le eccezioni Windows sono realizzabili" : "?");
    p_sigaction(SIGSEGV, &old, 0);
}

/* ---- 3c) thread con GS proprio ---- */
static void *thread_fn(void *arg)
{
    void *teb = arg;
    void *a = teb;
    const int rc = p_sysarch ? p_sysarch(AMD64_SET_GSBASE, &a) : -1;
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
    if (p_pthread_create && p_pthread_create(&t, 0, thread_fn, teb) == 0)
    {
        if (p_pthread_join)
            p_pthread_join(t, 0);
    }
    else
        L("5) creazione del thread non riuscita o pthread_create non disponibile");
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
    {
        void *h[4];
        h[0] = dlopen("libkernel.sprx", RTLD_LAZY);
        h[1] = dlopen("libSceLibcInternal.sprx", RTLD_LAZY);
        h[2] = dlopen("libSceNet.sprx", RTLD_LAZY);
        h[3] = dlopen(0, RTLD_LAZY);
        L("0) librerie: libkernel=%p libc=%p libSceNet=%p processo=%p", h[0], h[1], h[2], h[3]);
        p_sysarch = (sysarch_t)dl_try(h, 4, "sysarch");
        if (!p_sysarch)
        {
            p_sysarch = sysarch_via_syscall; /* riserva: chiamata di sistema diretta (FreeBSD: 165) */
            L("0) sysarch non esportata: uso la chiamata di sistema diretta (numero 165)");
        }
        p_posix_spawn = (spawn_t)dl_try(h, 4, "posix_spawn");
        p_waitpid = (waitpid_t)dl_try(h, 4, "waitpid");
        p_socketpair = (socketpair_t)dl_try(h, 4, "socketpair");
        p_sendmsg = (sendmsg_t)dl_try(h, 4, "sendmsg");
        p_recvmsg = (recvmsg_t)dl_try(h, 4, "recvmsg");
        p_sigaltstack = (sigaltstack_t)dl_try(h, 4, "sigaltstack");
        p_sigaction = (sigaction_t)dl_try(h, 4, "sigaction");
        p_pthread_create = (pcreate_t)dl_try(h, 4, "pthread_create");
        if (!p_pthread_create)
            p_pthread_create = (pcreate_t)dl_try(h, 4, "scePthreadCreate");
        p_pthread_join = (pjoin_t)dl_try(h, 4, "pthread_join");
        L("0) disponibili: sysarch=%s posix_spawn=%s waitpid=%s socketpair=%s sendmsg=%s recvmsg=%s sigaltstack=%s",
          p_sysarch ? "si" : "NO", p_posix_spawn ? "si" : "NO", p_waitpid ? "si" : "NO",
          p_socketpair ? "si" : "NO", p_sendmsg ? "si" : "NO", p_recvmsg ? "si" : "NO",
          p_sigaltstack ? "si" : "NO");
        L("0) disponibili: sigaction=%s pthread_create=%s pthread_join=%s", p_sigaction ? "si" : "NO",
          p_pthread_create ? "si" : "NO", p_pthread_join ? "si" : "NO");
    }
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
