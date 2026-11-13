/* PS Play: libc gaps of the console for the linked libraries. v1.005: the rtc::Track / rtc::impl::Track / LogCounter and
 * usrsctp recv_thread stubs are GONE - the real ones come from libpsdc.a (libdatachannel with media). A stub Track made the
 * Xbox Cloud stream crash right after "session Provisioned" (the video track was never constructed). */
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/syscall.h>

int timingsafe_bcmp(const void *b1, const void *b2, size_t n)
{
    const unsigned char *p1 = b1, *p2 = b2;
    unsigned char diff = 0;
    while (n--) diff |= *p1++ ^ *p2++;
    return diff != 0;
}
char *if_indextoname(unsigned int ifindex, char *ifname) { (void)ifindex; (void)ifname; errno = ENXIO; return NULL; }
unsigned int if_nametoindex(const char *ifname) { (void)ifname; return 0; }
long syscall(long number, ...)
{
    if (number == SYS_thr_self)
    {
        va_list ap;
        va_start(ap, number);
        long *tid = va_arg(ap, long *);
        va_end(ap);
        if (tid) *tid = (long)(uintptr_t)pthread_self();
        return 0;
    }
    errno = ENOSYS;
    return -1;
}
