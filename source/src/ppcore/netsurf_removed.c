/* PS Play v9.83: NetSurf is gone (Northstar is the browser). The old browser page's code still names these two; the
 * page is never shown any more. __xuname is FreeBSD's uname() inside libc, which QuickJS calls and which NetSurf's
 * shim library used to provide. */
#include <string.h>

void psplay_ns_command(int command, const char *argument)
{
    (void)command;
    (void)argument;
}

int __xuname(int namesize, void *namebuf)
{
    static const char *const fields[5] = {"PS5", "ps5", "1.0", "PS Play", "x86_64"};
    char *p = (char *)namebuf;
    if (!p || namesize <= 0) return -1;
    for (int i = 0; i < 5; i++)
    {
        strncpy(p + (size_t)i * (size_t)namesize, fields[i], (size_t)namesize - 1);
        p[(size_t)i * (size_t)namesize + (size_t)namesize - 1] = 0;
    }
    return 0;
}
