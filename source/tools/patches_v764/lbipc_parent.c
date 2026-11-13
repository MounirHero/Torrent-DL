/* PS Play - Ladybird fase 3: payload PADRE della prova IPC.
 *
 * Simula quello che dovra' fare Ladybird sulla PS5 per avviare un suo servizio:
 *  1. apre un socket locale in ascolto in /data e scrive il "biglietto" con il percorso
 *  2. lancia il figlio come payload tramite elfldr (il figlio e' incorporato in questo file)
 *  3. accetta la connessione del figlio
 *  4. prova i metodi di memoria condivisa passando il descrittore con SCM_RIGHTS: ognuno dei due
 *     scrive meta' blocco e verifica la meta' dell'altro (prova che la memoria e' davvero comune)
 *  5. prova il verso opposto (figlio -> padre) e la velocita' del socket
 * Risultati in /data/ps_play/logs/lbipc.log (padre) e lbipc_child.log (figlio). */
#include "lbipc_common.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/wait.h>

#ifndef LBIPC_PC
#include "lbipc_child_elf.h" /* generato dalla build: lbipc_child_elf[], lbipc_child_elf_len */
/* invia il figlio a elfldr, con scadenza totale: elfldr potrebbe non accettarlo */
static int launch_child(char *why, size_t wlen)
{
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(9021);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0 && errno != EINPROGRESS)
    {
        snprintf(why, wlen, "elfldr non raggiungibile (errno %d)", errno);
        close(s);
        return -1;
    }
    if (!wait_fd(s, POLLOUT, 3000))
    {
        snprintf(why, wlen, "elfldr non accetta la connessione entro 3 s");
        close(s);
        return -1;
    }
    size_t off = 0;
    const long t0 = now_ms();
    while (off < lbipc_child_elf_len)
    {
        if (now_ms() - t0 > 10000)
        {
            snprintf(why, wlen, "elfldr non legge il payload (inviati %zu di %u byte in 10 s)", off,
                     (unsigned)lbipc_child_elf_len);
            close(s);
            return -1;
        }
        if (!wait_fd(s, POLLOUT, 500))
            continue;
        const ssize_t n = send(s, lbipc_child_elf + off, lbipc_child_elf_len - off, 0);
        if (n > 0)
            off += (size_t)n;
        else if (n < 0 && errno != EAGAIN && errno != EINTR)
        {
            snprintf(why, wlen, "invio interrotto (errno %d)", errno);
            close(s);
            return -1;
        }
    }
    shutdown(s, SHUT_WR);
    close(s);
    return 0;
}
#else
/* sul PC: il figlio si avvia con fork+exec, senza ereditare il socket (come con elfldr) */
static int launch_child(char *why, size_t wlen)
{
    const pid_t p = fork();
    if (p == 0)
    {
        execl("./lbipc_child", "lbipc_child", (char *)NULL);
        _exit(127);
    }
    if (p < 0)
        snprintf(why, wlen, "fork fallita");
    return p > 0 ? 0 : -1;
}
#endif

int main(void)
{
    g_logpath = LBIPC_LOGDIR "/lbipc.log";
    mkdir(LBIPC_LOGDIR, 0777);
    mkdir(LBIPC_DIR, 0777);
    mkdir(LBIPC_DIR "/ipc", 0777);
    unlink(g_logpath);
    lg("==== Ladybird fase 3: prova IPC fra due payload (padre pid %d) ====", (int)getpid());

    unlink(LBIPC_SOCK);
    const int ls = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", LBIPC_SOCK);
    if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, 4) != 0)
    {
        lg("1) socket locale in ascolto su %s: FALLITO (errno %d)", LBIPC_SOCK, errno);
        lg("RISULTATO: i socket locali con percorso non funzionano: servono i thread");
        return 1;
    }
    lg("1) socket locale in ascolto su %s: OK", LBIPC_SOCK);
    const int tf = open(LBIPC_TICKET, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (tf >= 0)
    {
        (void)!write(tf, LBIPC_SOCK "\n", strlen(LBIPC_SOCK) + 1);
        close(tf);
    }

    char why[200] = "";
    const long t_launch = now_ms();
    if (launch_child(why, sizeof(why)) != 0)
    {
        lg("2) avvio del figlio tramite elfldr: FALLITO - %s", why);
        lg("RISULTATO: elfldr non avvia un secondo payload mentre il primo e' in esecuzione: "
           "i servizi di Ladybird andranno eseguiti come thread");
        return 1;
    }
    lg("2) figlio inviato a elfldr in %ld ms", now_ms() - t_launch);

    if (!wait_fd(ls, POLLIN, 15000))
    {
        lg("3) il figlio non si e' collegato entro 15 s (vedi lbipc_child.log)");
        lg("RISULTATO: elfldr ha accettato il figlio ma non lo ha avviato, o il figlio non vede il socket");
        return 1;
    }
    const int s = accept(ls, NULL, NULL);
    char msg[256];
    int fd = -1;
    if (s < 0 || recv_msg(s, msg, sizeof(msg), &fd, 5000) != 0)
    {
        lg("3) connessione del figlio: FALLITA (errno %d)", errno);
        return 1;
    }
    lg("3) figlio collegato in %ld ms dall'avvio: \"%s\"", now_ms() - t_launch, msg);

    int ok_methods[MEM_COUNT] = {0};
    for (int m = 0; m < MEM_COUNT; m++)
    {
        char w[120] = "";
        const int mfd = mem_create(m, w, sizeof(w));
        if (mfd < 0)
        {
            lg("4) %s: non disponibile - %s", mem_name(m), w);
            continue;
        }
        uint8_t *p = mem_map(mfd);
        if (!p)
        {
            lg("4) %s: mmap fallita (errno %d)", mem_name(m), errno);
            close(mfd);
            continue;
        }
        const int seed = 10 + m;
        fill_half(p, 0, seed);
        char out[64];
        snprintf(out, sizeof(out), "MEM %d %d", m, seed);
        send_msg(s, out, mfd);
        close(mfd);
        int rfd = -1, mm = -1, ok_a = 0;
        if (recv_msg(s, msg, sizeof(msg), &rfd, 10000) != 0)
            lg("4) %s: nessuna risposta dal figlio", mem_name(m));
        else if (sscanf(msg, "OK %d %d", &mm, &ok_a) == 2)
        {
            const int ok_b = check_half(p, 1, seed);
            ok_methods[m] = ok_a && ok_b;
            lg("4) %s: descrittore passato OK; il figlio vede i dati del padre: %s; il padre vede i dati "
               "del figlio: %s -> %s",
               mem_name(m), ok_a ? "si" : "NO", ok_b ? "si" : "NO", ok_methods[m] ? "FUNZIONA" : "NON CONDIVISA");
        }
        else
            lg("4) %s: %s", mem_name(m), msg);
        munmap(p, LBIPC_MEM);
    }

    send_msg(s, "GIVE", -1);
    if (recv_msg(s, msg, sizeof(msg), &fd, 10000) == 0 && fd >= 0)
    {
        uint8_t *p = mem_map(fd);
        lg("5) verso opposto (figlio -> padre, %s): %s", msg, p && check_half(p, 0, 77) ? "FUNZIONA" : "FALLITO");
        if (p)
            munmap(p, LBIPC_MEM);
        close(fd);
    }
    else
        lg("5) verso opposto: nessun descrittore ricevuto (%s)", msg);

    const long bulk = 32L << 20;
    char out[64];
    snprintf(out, sizeof(out), "BULK %ld", bulk);
    send_msg(s, out, -1);
    if (recv_msg(s, msg, sizeof(msg), &fd, 5000) != 0 || strcmp(msg, "READY") != 0)
        lg("6) il figlio non ha confermato il trasferimento (%s)", msg);
    static char buf[65536];
    memset(buf, 0x5A, sizeof(buf));
    const long t0 = now_ms();
    long sent = 0;
    while (sent < bulk && wait_fd(s, POLLOUT, 5000))
    {
        const ssize_t n = send(s, buf, (size_t)(bulk - sent < (long)sizeof(buf) ? bulk - sent : (long)sizeof(buf)), 0);
        if (n <= 0)
            break;
        sent += n;
    }
    if (recv_msg(s, msg, sizeof(msg), &fd, 15000) == 0)
    {
        const long ms = now_ms() - t0;
        lg("6) velocita' del socket: %ld MB in %ld ms (%.0f MB/s) - %s", sent >> 20, ms,
           ms > 0 ? (double)(sent >> 20) * 1000.0 / (double)ms : 0.0, msg);
    }
    send_msg(s, "BYE", -1);
    close(s);
    close(ls);
    unlink(LBIPC_SOCK);

    int n_ok = 0;
    for (int m = 0; m < MEM_COUNT; m++)
        n_ok += ok_methods[m];
    if (ok_methods[MEM_SHM_ANON])
        lg("RISULTATO: FASE 3 FATTIBILE con processi separati, usando shm_open(SHM_ANON) come Ladybird su BSD");
    else if (n_ok)
        lg("RISULTATO: FASE 3 FATTIBILE con processi separati, ma serve un altro metodo di memoria (vedi sopra)");
    else
        lg("RISULTATO: i descrittori non condividono memoria fra payload: servono i thread");
#ifdef LBIPC_PC
    wait(NULL);
#endif
    return 0;
}
