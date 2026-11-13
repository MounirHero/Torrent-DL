// ppcast.elf — the "cast to PS5" receiver bridge for PS Play. ONE separate program (GPL-3.0; the UxPlay AirPlay library
// it carries is GPL/LGPL) that runs every receiver whose code cannot live in PS Play's own non-GPL eboot:
//   * AirPlay (iPhone / iPad / Mac screen mirroring) — working, UxPlay, src/airplay.c
//   * Chromecast (Google Cast) — the Shanocast approach, see CHROMECAST_PLAN.md — not built yet (a stub thread)
// PS Play starts it through elfldr when the DLNA page opens, exactly like ppadb, and finds / stops it on 127.0.0.1:2153
// (PING / STOP). Each receiver forwards its decrypted H.264 to PS Play on its own loopback port (AirPlay 2151/2152,
// Chromecast 2155/2157). No GPL / third-party receiver code is in PS Play's eboot.
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#define PP_CTL_PORT 2153

extern int airplay_run(volatile int *run);   /* src/airplay.c */
extern int miracast_run(volatile int *run);  /* src/miracast.c - b97: Miracast over the existing network */
extern volatile int g_mc_enabled;            /* src/miracast.c: advertising on / off */
extern volatile int g_mc_end;                /* src/miracast.c: end the running session */
#ifdef PPCAST_CHROMECAST
extern int chromecast_run(volatile int *run); /* src/chromecast.c - added when the Openscreen port lands */
#endif

static volatile int g_run = 1;

static void *airplay_thread(void *a) { (void)a; airplay_run(&g_run); return NULL; }
static void *miracast_thread(void *a) { (void)a; miracast_run(&g_run); return NULL; }
#ifdef PPCAST_CHROMECAST
static void *chromecast_thread(void *a) { (void)a; chromecast_run(&g_run); return NULL; }
#endif

// PS Play's control: PING -> we answer (so it never starts a second copy); STOP -> we quit.
static void control_loop(void) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(PP_CTL_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 4) != 0) { close(s); return; }  /* already running */
    while (g_run) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        char buf[64] = {0};
        recv(c, buf, sizeof buf - 1, 0);
        if (strncmp(buf, "STOP", 4) == 0) { send(c, "OK bye\n", 7, MSG_NOSIGNAL); close(c); g_run = 0; break; }
        if (strncmp(buf, "MIRACAST ON", 11) == 0) { g_mc_enabled = 1; send(c, "OK miracast on\n", 15, MSG_NOSIGNAL); close(c); continue; }    /* b97 */
        if (strncmp(buf, "MIRACAST END", 12) == 0) { g_mc_end = 1; send(c, "OK miracast end\n", 16, MSG_NOSIGNAL); close(c); continue; }
        if (strncmp(buf, "MIRACAST OFF", 12) == 0) { g_mc_enabled = 0; send(c, "OK miracast off\n", 16, MSG_NOSIGNAL); close(c); continue; }
        send(c, "OK ppcast 1\n", 12, MSG_NOSIGNAL);
        close(c);
    }
    close(s);
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    signal(SIGPIPE, SIG_IGN);
    /* b49: a payload's stderr goes nowhere one can read: everything (ours and UxPlay's) to a log PS Play collects */
    mkdir("/data/ps_play", 0777); mkdir("/data/ps_play/logs", 0777);
    if (freopen("/data/ps_play/logs/ppcast.log", "a", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "==== ppcast starting (pid %d) ====\n", (int)getpid());
    pthread_t at, mt;
    pthread_create(&at, NULL, airplay_thread, NULL);
    pthread_create(&mt, NULL, miracast_thread, NULL);   /* b97: idle until PS Play sends MIRACAST ON */
#ifdef PPCAST_CHROMECAST
    pthread_t ct;
    pthread_create(&ct, NULL, chromecast_thread, NULL);
#endif
    fprintf(stderr, "ppcast: bridge up (AirPlay + Miracast"
#ifdef PPCAST_CHROMECAST
            " + Chromecast"
#endif
            ")\n");
    control_loop();
    g_run = 0;
    pthread_join(at, NULL);
    pthread_join(mt, NULL);
#ifdef PPCAST_CHROMECAST
    pthread_join(ct, NULL);
#endif
    return 0;
}
