/* PS Play - the library that runs INSIDE the system shell (psplay-shellui.sprx).
 *
 * Injected into SceShellUI by psplay-shell.elf. The first version does the least that proves the bridge works, so it can
 * be verified before anything risky is added: it shows a notification and opens a small command socket (127.0.0.1:9099)
 * that PS Play can reach. No hooks into the shell's own functions yet - those are added one at a time, with testing,
 * once this is confirmed to load without crashing the shell.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

typedef struct { char useless1[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

static void notify(const char *msg)
{
    notify_request_t req;
    memset(&req, 0, sizeof req);
    strncpy(req.message, msg, sizeof req.message - 1);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

#define PSPLAY_SHELL_PORT 9099

/* The command channel. PS Play connects, sends one line, the shell plugin answers. For now the only commands are
 * "ping" (-> "pong") and "version"; the hooks that add pages come later. */
static void *server_main(void *arg)
{
    (void)arg;
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0)
        return NULL;
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PSPLAY_SHELL_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 || listen(srv, 4) != 0)
    {
        close(srv);
        return NULL;
    }
    for (;;)
    {
        int c = accept(srv, NULL, NULL);
        if (c < 0)
            continue;
        char buf[256] = {0};
        ssize_t n = recv(c, buf, sizeof buf - 1, 0);
        if (n > 0)
        {
            if (!strncmp(buf, "ping", 4))
                send(c, "pong\n", 5, 0);
            else if (!strncmp(buf, "version", 7))
                send(c, "psplay-shellui 1\n", 17, 0);
            else
                send(c, "unknown\n", 8, 0);
        }
        close(c);
    }
    return NULL;
}

/* The module entry point: sceKernelLoadStartModule calls module_start after mapping the sprx. */
int module_start(size_t argc, const void *argv)
{
    (void)argc;
    (void)argv;
    notify("PS Play is now in the system shell");
    pthread_t t;
    pthread_create(&t, NULL, server_main, NULL);
    return 0;
}

int module_stop(size_t argc, const void *argv)
{
    (void)argc;
    (void)argv;
    return 0;
}
