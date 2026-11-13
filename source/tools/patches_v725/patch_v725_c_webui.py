# v7.25: WebUI (porta 2124) - una connessione per thread
# Dai log v7.24: nessuna richiesta del WebUI e' mai arrivata alla fine (il log scriveva solo al
# termine). Il server era a thread singolo: una richiesta appesa (o una connessione speculativa
# del browser, fino a 5 s) fermava tutte le altre, e il telefono restava bloccato.
#  - ogni connessione in un thread proprio (2 MB di stack come l'originale), massimo 16
#    contemporanee (oltre: 503 immediato); il ciclo di accettazione non si blocca mai
#  - g_body_start per thread (__thread); gli endpoint con stato statico condiviso
#    (/api/fs/op, /api/torrent/search, /api/torrent/list, /api/iptv_channels) serializzati
#  - log: avvio del server (indirizzo), connessione accettata, inizio e fine di ogni richiesta
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

w = load('src/ppcore/pp_webui.c')
w = rep(w, 'static char *g_body_start = NULL;', 'static __thread char *g_body_start = NULL; /* v7.25: per thread (connessioni parallele) */')

a = w.index('static void *server_thread(void *arg)')
e = w.index('\n}\n', a) + 3
w = w[:a] + r'''/* v7.25: una connessione per thread ------------------------------------------- */
#define WEBUI_MAX_CONN 16
static int g_conn_active = 0;                                  /* sotto g_conn_mtx */
static pthread_mutex_t g_conn_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_serial_mtx = PTHREAD_MUTEX_INITIALIZER; /* endpoint con statici */

static int webui_needs_serial(const char *p)
{
    return !strncmp(p, "/api/fs/op", 10) || !strncmp(p, "/api/torrent/search", 19) ||
           !strncmp(p, "/api/torrent/list", 17) || !strncmp(p, "/api/iptv_channels", 18);
}

static void *conn_main(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    int fd = (int)(intptr_t)arg;
    char req_line[160] = "";
    char path0[500] = "";
    { /* v100.96: smistamento proxy PegasusDL con MSG_PEEK (nessun consumo)
       * v101.109: timeout breve PRIMA del peek (connessioni speculative mute) */
        extern int pp_proxy_should_take(const char *path, const char *ua);
        extern void pp_proxy_conn(int fd);
        struct timeval ptv;
        char pk[600]; ssize_t pkn;
        ptv.tv_sec = 5; ptv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &ptv, sizeof(ptv));
        pkn = recv(fd, pk, sizeof(pk)-1, MSG_PEEK);
        if (pkn <= 0) { close(fd); goto out; }   /* connessione muta: via */
        if (pkn > 4) { pk[pkn]=0; char m0[8]={0}, p0[500]={0};
            /* v101.114: User-Agent dal peek */
            char ua0[300] = {0};
            { char *uah = strcasestr(pk, "User-Agent:");
              if (uah) {
                  char *ue = strstr(uah, "\r\n");
                  if (ue) {
                      size_t ul2 = (size_t)(ue - (uah + 11));
                      if (ul2 > sizeof(ua0) - 1) ul2 = sizeof(ua0) - 1;
                      memcpy(ua0, uah + 11, ul2); ua0[ul2] = 0;
                      while (ua0[0] == ' ') memmove(ua0, ua0 + 1, strlen(ua0));
                  }
              } }
            if (sscanf(pk, "%7s %499s", m0, p0) == 2) {
                snprintf(req_line, sizeof req_line, "%s %.140s", m0, p0);
                snprintf(path0, sizeof path0, "%s", p0);
            }
            if (m0[0] && pp_proxy_should_take(p0, ua0)) {
                pp_proxy_conn(fd);
                goto out;
            }
        }
    }

    {
        /* Un client che apre e non parla non deve tenere fermo il server. */
        struct timeval tv;
        tv.tv_sec = 60;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        struct timespec t0, t1;
        const int serial = webui_needs_serial(path0);
        pp_log_write("webui", "inizio", "%s", req_line[0] ? req_line : "?");
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (serial) pthread_mutex_lock(&g_serial_mtx);
        handle(fd);
        if (serial) pthread_mutex_unlock(&g_serial_mtx);
        close(fd);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        pp_log_write("webui", ms > 2000 ? "LENTA" : "fine", "%s (%ld ms)", req_line[0] ? req_line : "?", ms);
    }
out:
    pthread_mutex_lock(&g_conn_mtx);
    g_conn_active--;
    pthread_mutex_unlock(&g_conn_mtx);
    return NULL;
}

static void *server_thread(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    (void)arg;
    pp_log_write("webui", "server", "in ascolto su %s", g_url);

    while (1) {
        struct sockaddr_in cli;
        socklen_t clen = sizeof(cli);
        int fd, listen_fd;

        pthread_mutex_lock(&g_mtx);
        listen_fd = g_run ? g_listen : -1;
        pthread_mutex_unlock(&g_mtx);
        if (listen_fd < 0)
            break;

        fd = accept(listen_fd, (struct sockaddr *)&cli, &clen);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED)
                continue;
            pp_log_write("webui", "server", "accept fallita (errno %d): server fermo", errno);
            break;
        }
        {
            char ipb[32] = "?";
            inet_ntop(AF_INET, &cli.sin_addr, ipb, sizeof ipb);
            pp_log_write("webui", "conn", "connessione da %s", ipb);
        }

        pthread_mutex_lock(&g_conn_mtx);
        const int busy = g_conn_active >= WEBUI_MAX_CONN;
        if (!busy) g_conn_active++;
        pthread_mutex_unlock(&g_conn_mtx);
        if (busy) {
            static const char k503[] = "HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(fd, k503, sizeof(k503) - 1, MSG_NOSIGNAL);
            close(fd);
            pp_log_write("webui", "conn", "troppe connessioni contemporanee: 503");
            continue;
        }
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 2 * 1024 * 1024); /* resolve/fetch fanno TLS */
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        const int rc = pthread_create(&t, &at, conn_main, (void *)(intptr_t)fd);
        pthread_attr_destroy(&at);
        if (rc != 0) {
            pthread_mutex_lock(&g_conn_mtx);
            g_conn_active--;
            pthread_mutex_unlock(&g_conn_mtx);
            pp_log_write("webui", "conn", "thread non creato (%d): connessione chiusa", rc);
            close(fd);
        }
    }

    pthread_mutex_lock(&g_mtx);
    if (g_listen >= 0) {
        close(g_listen);
        g_listen = -1;
    }
    g_run = 0;
    g_started = 0;
    g_url[0] = 0;
    pthread_mutex_unlock(&g_mtx);
    return NULL;
}
''' + w[e:]
w = rep(w, '''        listen(fd, 8) != 0) {''', '''        listen(fd, 32) != 0) {''')
w = rep(w, '''          if (lf) { fputs("[WEBUI] bind failed su 2124 (porta occupata?)\\n", lf); fclose(lf); } }''',
        '''          if (lf) { fputs("[WEBUI] bind failed su 2124 (porta occupata?)\\n", lf); fclose(lf); } }
        { extern void pp_log_write(const char*, const char*, const char*, ...);
          pp_log_write("webui", "server", "bind sulla porta %d fallita (errno %d): WebUI non disponibile", port, errno); }''')
for inc in ('#include <stdint.h>', '#include <arpa/inet.h>'):
    if inc not in w:
        w = w.replace('#include <string.h>', '#include <string.h>\n' + inc, 1)
save('src/ppcore/pp_webui.c', w)
print('patch_v725_c_webui: ok')
