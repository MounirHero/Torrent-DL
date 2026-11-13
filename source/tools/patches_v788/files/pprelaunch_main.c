/*
 * pprelaunch — ritorno automatico a PS Play dopo un gioco.
 *
 * Gira come payload separato (avviato da PS Play tramite elfldr). Quando PS Play avvia un
 * gioco, scrive il suo Title ID in /data/ps_play/relaunch.txt e avvia questo servizio.
 * Il servizio aspetta che il gioco compaia tra i processi, poi che sparisca, e allora
 * rilancia PS Play con sceLncUtilLaunchApp. Senza un processo esterno non sarebbe possibile:
 * mentre il gioco gira, PS Play e' sospeso dal sistema e non puo' accorgersi della chiusura.
 *
 * Protezione: si chiude da solo dopo 6 ore senza nulla da sorvegliare.
 */
#include <stddef.h>
#include <stdarg.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <stdint.h>
#include <dlfcn.h>

#ifndef PPRL_WATCH
#define PPRL_WATCH "/data/ps_play/relaunch.txt"
#endif
#ifndef PPRL_LOG
#define PPRL_LOG "/data/ps_play/logs/pprelaunch.log"
#endif
#ifndef PPRL_SELF
#define PPRL_SELF "PSPL47000"   /* Title ID di PS Play */
#endif

static void rl_log(const char *fmt, ...)
{
    FILE *f = fopen(PPRL_LOG, "a");
    if (!f) return;
    time_t t = time(NULL); struct tm tmv; localtime_r(&t, &tmv);
    fprintf(f, "%02d:%02d:%02d ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

/* cerca un processo il cui comando contiene 'needle'. Ritorna pid o -1. */
static int find_proc(const char *needle)
{
    int mib[4] = { 1, 14, 8 /*KERN_PROC_ALL*/, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return -1;
    uint8_t *buf = (uint8_t *)malloc(sz + 4096);
    if (!buf) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return -1; }
    int found = -1;
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        if (p + 447 + 32 <= buf + sz) {
            const char *comm = (const char *)(p + 447);
            if (strstr(comm, needle)) { found = (int)pid; break; }
        }
        p += ksz;
    }
    free(buf);
    return found;
}

/* rilancia PS Play: carica libSceSystemService e chiama sceLncUtilLaunchApp (dlopen/dlsym
 * dell'SDK: niente syscall grezze da inizializzare). */
static void relaunch_psplay(void)
{
    void *lib = dlopen("libSceSystemService.sprx", RTLD_LAZY | RTLD_GLOBAL);
    if (!lib) { rl_log("dlopen libSceSystemService fallito: %s", dlerror()); return; }
    int (*lnc)(const char *, const char **, void *) =
        (int (*)(const char *, const char **, void *))dlsym(lib, "sceLncUtilLaunchApp");
    if (!lnc)
        lnc = (int (*)(const char *, const char **, void *))dlsym(lib, "sceSystemServiceLaunchApp");
    if (!lnc) { rl_log("nessuna funzione di avvio (dlsym)"); return; }
    struct LncParam { uint32_t size; int32_t user_id; uint32_t app_opt; uint64_t crash; uint32_t check; }
        pr = { sizeof(pr), -1, 0, 0, 0 };
    int rc = lnc(PPRL_SELF, NULL, &pr);
    rl_log("rilancio PS Play (%s): rc=0x%x", PPRL_SELF, (unsigned)rc);
}

int main(void)
{
    rl_log("servizio avviato");
    time_t idle_since = time(NULL);
    for (;;) {
        /* leggi il Title ID da sorvegliare */
        char tid[64] = {0};
        FILE *f = fopen(PPRL_WATCH, "rb");
        if (f) { if (fgets(tid, sizeof(tid), f)) tid[strcspn(tid, "\r\n")] = 0; fclose(f); }

        if (tid[0]) {
            idle_since = time(NULL);
            /* aspetta che il gioco compaia (max 30 s), poi che sparisca */
            int seen = 0;
            for (int i = 0; i < 30; i++) { if (find_proc(tid) > 0) { seen = 1; break; } sleep(1); }
            if (seen) {
                rl_log("gioco %s avviato, attendo la chiusura", tid);
                while (find_proc(tid) > 0) sleep(2);
                rl_log("gioco %s chiuso", tid);
                remove(PPRL_WATCH);   /* consumato */
                relaunch_psplay();
            } else {
                rl_log("gioco %s non comparso in 30 s, lascio perdere", tid);
                remove(PPRL_WATCH);
            }
        } else {
            if (time(NULL) - idle_since > 6 * 3600) { rl_log("6 ore di inattivita': esco"); break; }
            sleep(3);
        }
    }
    rl_log("servizio chiuso");
    return 0;
}
