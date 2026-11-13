// Shim libc per ffmpeg (PacBrew): la libc della toolchain espone alcuni
// simboli con nome diverso o non li espone affatto.
// mmsghdr e recvmmsg su Linux richiedono _GNU_SOURCE; su Prospero la struct
// mmsghdr e' gia' visibile e lo shim non serve.
#if !defined(__PROSPERO__)
#define _GNU_SOURCE
#endif
#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>
#include <time.h>

// civil calendar -> broken-down time (algoritmo di Hinnant)
static void civil_tm(struct tm *out, time_t t, long offset_sec)
{
    t += (time_t)offset_sec;
    long long days = t >= 0 ? t / 86400 : (t - 86399) / 86400;
    long long rem = t - days * 86400;
    long long z = days + 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    out->tm_year = (m <= 2 ? y + 1 : y) - 1900;
    out->tm_mon = (int)m - 1;
    out->tm_mday = (int)d;
    out->tm_hour = (int)(rem / 3600);
    out->tm_min = (int)(rem % 3600 / 60);
    out->tm_sec = (int)(rem % 60);
    out->tm_wday = (int)((days + 4) % 7 + (days + 4 < 0 ? 7 : 0));
    out->tm_yday = 0;
    out->tm_isdst = 0;
}

struct tm *gmtime_r(const time_t *t, struct tm *out)
{
    civil_tm(out, *t, 0);
    return out;
}

struct tm *localtime_r(const time_t *t, struct tm *out)
{
    // PS5 homebrew: nessun database timezone; usa UTC
    civil_tm(out, *t, 0);
    return out;
}

// dladdr usato da libavutil per logging; nessun dladdr reale nel sandbox
typedef struct
{
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} Dl_info_shim;

int dladdr(const void *addr, void *info)
{
    (void)addr;
    Dl_info_shim *d = (Dl_info_shim *)info;
    if (d)
    {
        d->dli_fname = 0;
        d->dli_fbase = 0;
        d->dli_sname = 0;
        d->dli_saddr = 0;
    }
    return 0;
}

// mmsg -> singole msg (ffmpeg le usa solo in ottimizzazioni di rete)
#if defined(__PROSPERO__)
ssize_t recvmmsg(int fd, struct mmsghdr *vm, size_t n, int flags, const struct timespec *timeout)
{
    (void)timeout;
    if (n == 0)
        return 0;
    const ssize_t r = recvmsg(fd, &vm[0].msg_hdr, flags);
    if (r < 0)
        return -1;
    vm[0].msg_len = (unsigned)r;
    return 1;
}

ssize_t sendmmsg(int fd, struct mmsghdr *vm, size_t n, int flags)
{
    if (n == 0)
        return 0;
    const ssize_t r = sendmsg(fd, &vm[0].msg_hdr, flags);
    if (r < 0)
        return -1;
    vm[0].msg_len = (unsigned)r;
    return 1;
}
#endif // __PROSPERO__

// _longjmp mancante: la libc del kit ha _setjmp; longjmp e' disponibile
// come __longjmp in musl-style o come longjmp nel runtime C++ del kit.

// setjmp/longjmp x86_64 (musl-style): la libc.prx del kit non li espone.
__asm__(
    ".globl _setjmp\n"
    ".globl setjmp\n"
    ".globl __setjmp\n"
    "_setjmp:\n"
    "setjmp:\n"
    "__setjmp:\n"
    "    mov %rbx, (%rdi)\n"
    "    mov %rbp, 8(%rdi)\n"
    "    mov %r12, 16(%rdi)\n"
    "    mov %r13, 24(%rdi)\n"
    "    mov %r14, 32(%rdi)\n"
    "    mov %r15, 40(%rdi)\n"
    "    lea 8(%rsp), %rdx\n"
    "    mov %rdx, 48(%rdi)\n"
    "    mov (%rsp), %rdx\n"
    "    mov %rdx, 56(%rdi)\n"
    "    xor %eax, %eax\n"
    "    ret\n"
    ".globl _longjmp\n"
    ".globl longjmp\n"
    ".globl ___longjmp\n"
    "_longjmp:\n"
    "longjmp:\n"
    "___longjmp:\n"
    "    mov %rsi, %rax\n"
    "    test %rax, %rax\n"
    "    jnz 1f\n"
    "    inc %rax\n"
    "1:\n"
    "    mov (%rdi), %rbx\n"
    "    mov 8(%rdi), %rbp\n"
    "    mov 16(%rdi), %r12\n"
    "    mov 24(%rdi), %r13\n"
    "    mov 32(%rdi), %r14\n"
    "    mov 40(%rdi), %r15\n"
    "    mov 48(%rdi), %rsp\n"
    "    jmp *56(%rdi)\n"
);

// iconv/locale shim: libiconv referenzia questi simboli di locale
int ___mb_cur_max(void) { return 1; }
char *nl_langinfo(int item)
{
    (void)item;
    static char codeset[] = "UTF-8";
    return codeset;
}

#if !defined(__PROSPERO__)
// Stub host per l'anteprima desktop: l'installazione PKG non esiste fuori console.
#include <stdint.h>
#include <stddef.h>
int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv,
                                 uint32_t flags, void *a, void *b)
{
    (void)name; (void)argc; (void)argv; (void)flags; (void)a; (void)b;
    return -1;
}
int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr)
{
    (void)handle; (void)symbol; (void)addr;
    return -1;
}
#endif
