/* PS Play - shell injector payload (psplay-shell.elf).
 *
 * Runs OUTSIDE PS Play: the app sends it to the elf loader (port 9021), as it does every other payload. It finds the
 * system shell (SceShellUI) and injects psplay-shellui.sprx into it with libNineS (ptrace + a small stager, the same
 * engine OnionHEN uses). Keeping the kernel-elevation and process-injection work in a separate payload means a failure
 * cannot take PS Play's own process down - PS Play only ever uses the safe elf-loader path.
 *
 * Build with the PS5 payload SDK and libNineS (see Makefile). The sprx to inject is read from
 * /data/ps_play/shell/psplay-shellui.sprx (PS Play writes it there before sending this payload).
 *
 * Based on OnionHEN's Inject_Toolbox / libNineS (LightningMods et al.). SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "libNineS/include/injector.h"
#include "libNineS/include/notify.h"
#include "libonion_proc/include/onion/proc.h"       /* struct proc, get_proc_by_pid */
#include "libonion_proc/include/onion/proc_query.h"  /* onion_find_pid */

#define SPRX_PATH "/data/ps_play/shell/psplay-shellui.sprx"

static void *read_file(const char *path, long *out_size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0)
    {
        close(fd);
        return NULL;
    }
    void *buf = malloc((size_t)st.st_size);
    if (!buf)
    {
        close(fd);
        return NULL;
    }
    long got = 0;
    while (got < st.st_size)
    {
        ssize_t n = read(fd, (char *)buf + got, (size_t)(st.st_size - got));
        if (n <= 0)
            break;
        got += n;
    }
    close(fd);
    if (got != st.st_size)
    {
        free(buf);
        return NULL;
    }
    *out_size = st.st_size;
    return buf;
}

int main(void)
{
    notify_send("PS Play: loading into the system shell...");

    long size = 0;
    void *elf = read_file(SPRX_PATH, &size);
    if (!elf)
    {
        notify_send("PS Play: %s not found", SPRX_PATH);
        return 1;
    }

    pid_t pid = onion_find_pid("SceShellUI.elf"); /* the shell process */
    if (pid <= 0)
        pid = onion_find_pid("SceShellUI");
    if (pid <= 0)
    {
        notify_send("PS Play: SceShellUI not found");
        free(elf);
        return 1;
    }

    struct proc *proc = get_proc_by_pid((int)pid);
    if (!proc)
    {
        notify_send("PS Play: cannot open SceShellUI (pid %d)", (int)pid);
        free(elf);
        return 1;
    }

    const int ok = inject_elf(proc, elf);
    free(proc);
    free(elf);

    /* PS Play reads this file when it comes back to the Toolbox */
    FILE *r = fopen("/data/ps_play/shell/inject_result.txt", "w");
    if (r)
    {
        fprintf(r, "%s pid=%d size=%ld\n", ok ? "ok" : "failed", (int)pid, size);
        fclose(r);
    }
    notify_send(ok ? "PS Play is now in the system shell" : "PS Play: shell injection failed");
    return ok ? 0 : 1;
}
