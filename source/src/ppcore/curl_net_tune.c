/*
 * curl_net_tune.c — PS Play v1.005: curl network performance via linker --wrap.
 *
 * PS Play bundles curl 8.18.0 compiled WITHOUT nghttp2 (so HTTP/2 is unavailable).
 * With HTTP/1.1, every resource on a page needs its own TCP connection, making
 * parallel page loads slow. We can't rebuild curl, but we CAN intercept its
 * initialisation via linker --wrap to inject tuning that net.c never sets.
 *
 * __wrap_curl_easy_init  — called for every new easy handle; sets:
 *   • CURLOPT_BUFFERSIZE 256 KB   (default 16 KB  — fewer sys-calls, higher throughput)
 *   • CURLOPT_UPLOAD_BUFFERSIZE 64 KB (default 16 KB — better upload/POST speed)
 *   • CURLOPT_TCP_KEEPALIVE 1     — keep idle connections alive so they can be reused
 *   • CURLOPT_TCP_KEEPIDLE   30   — start probing after 30 s idle
 *   • CURLOPT_TCP_KEEPINTVL  15   — probe every 15 s thereafter
 *   • CURLOPT_TCP_NODELAY    1    — disable Nagle; reduces first-byte latency
 *   • CURLOPT_MAXAGE_CONN   45    — reuse connections up to 45 s (net.c default ~0)
 *
 * __wrap_curl_multi_init — called once for the connection pool; sets:
 *   • CURLMOPT_MAX_HOST_CONNECTIONS 10  (net.c never sets this; curl default is 0 = unlimited,
 *                                        but the pool can starve; 10 gives good parallelism)
 *   • CURLMOPT_MAX_TOTAL_CONNECTIONS 64
 *   • CURLMOPT_MAXCONNECTS           64  (connection cache size)
 *
 * Build system detection: tools/build.sh greps for __wrap_curl_easy_init in this file
 * and automatically adds --wrap=curl_easy_init --wrap=curl_multi_init to the link command.
 */

#include <curl/curl.h>

/* Provided by the linker --wrap machinery */
extern CURL  *__real_curl_easy_init(void);
extern CURLM *__real_curl_multi_init(void);

/* ── per-handle defaults ─────────────────────────────────────────────────── */
CURL *__wrap_curl_easy_init(void)
{
    CURL *h = __real_curl_easy_init();
    if (!h) return NULL;

    /* Receive-side buffer: 16 KB default is fine for HTTP/1.0 era;
     * on a 100 Mbps PS5 link 256 KB cuts read() syscalls ~16× per transfer. */
    curl_easy_setopt(h, CURLOPT_BUFFERSIZE,         256L * 1024L);
    curl_easy_setopt(h, CURLOPT_UPLOAD_BUFFERSIZE,   64L * 1024L);

    /* TCP keep-alive: PS5 NAT drops idle connections after ~30 s without it.
     * With it, open connections survive browser think-time and can be reused. */
    curl_easy_setopt(h, CURLOPT_TCP_KEEPALIVE,   1L);
    curl_easy_setopt(h, CURLOPT_TCP_KEEPIDLE,   30L);
    curl_easy_setopt(h, CURLOPT_TCP_KEEPINTVL,  15L);

    /* TCP_NODELAY: disable Nagle algorithm.
     * Nagle batches small sends — good for bulk data, bad for request latency.
     * HTTP requests are small; removing Nagle shaves 40-200 ms per request. */
    curl_easy_setopt(h, CURLOPT_TCP_NODELAY,     1L);

    /* Keep connections in the pool for up to 45 s.
     * net.c's default is 0 (= curl's built-in, ~118 s), which is fine,
     * but MAXAGE_CONN makes the intent explicit and guards against stale sockets. */
    curl_easy_setopt(h, CURLOPT_MAXAGE_CONN,    45L);

    return h;
}

/* ── connection-pool defaults (called once at engine start) ─────────────── */
CURLM *__wrap_curl_multi_init(void)
{
    CURLM *m = __real_curl_multi_init();
    if (!m) return NULL;

    /* Without HTTP/2 every request needs its own TCP connection.
     * A modern news page can hit 30+ origins; raising per-host and total
     * limits lets the engine load them in fewer round-trips.
     *
     * Note: net.c sets CURLMOPT_PIPELINING = CURLPIPE_MULTIPLEX after init;
     * our settings below don't conflict with that. */
    curl_multi_setopt(m, CURLMOPT_MAX_HOST_CONNECTIONS, 10L);  /* parallel per origin */
    curl_multi_setopt(m, CURLMOPT_MAX_TOTAL_CONNECTIONS, 64L); /* total pool */
    curl_multi_setopt(m, CURLMOPT_MAXCONNECTS,           64L); /* connection cache */

    return m;
}
