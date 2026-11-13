// PS Play 3.0 - HTTPS client minimale via mbedtls 2.28 (TLS 1.2, verify none).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/net.hpp"
#include "psplay/paths.hpp"

#include <mbedtls/aes.h>
#include <mbedtls/cipher.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/md.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include "mbedtls/net_sockets.h" // v7.16: MBEDTLS_ERR_NET_*

#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace psplay
{

namespace tls_detail
{

inline int bio_send(void *ctx, const unsigned char *buf, std::size_t len)
{
    const int fd = *static_cast<int *>(ctx);
    const ssize_t n = ::send(fd, buf, len, MSG_NOSIGNAL);
    if (n > 0)
        return static_cast<int>(n);
    // v7.16: prima ogni errore diventava WANT_WRITE -> ciclo infinito
    if (n < 0 && errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_NET_SEND_FAILED; // anche il timeout SO_SNDTIMEO (EAGAIN)
}

inline int bio_recv(void *ctx, unsigned char *buf, std::size_t len)
{
    const int fd = *static_cast<int *>(ctx);
    const ssize_t n = ::recv(fd, buf, len, 0);
    if (n > 0)
        return static_cast<int>(n);
    // v7.16: prima chiusura (0) ed errori (-1) diventavano WANT_READ: mbedtls riprovava
    // all'infinito al 100% della CPU e l'app si impallava al primo fetch
    if (n == 0)
        return MBEDTLS_ERR_SSL_CONN_EOF;
    if (errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_NET_RECV_FAILED; // anche il timeout SO_RCVTIMEO (EAGAIN)
}

inline int entropy_arc4(void *, unsigned char *buf, std::size_t len)
{
    ::arc4random_buf(buf, len);
    return 0;
}

} // namespace tls_detail

// v7.24: tabelle globali di mbedtls inizializzate alla prima volta (AES non-ROM, elenco
// cipher suite): si preparano qui, all'avvio, prima di qualsiasi thread di rete.
inline void tls_prime()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    unsigned char key[32] = {0}, in[16] = {0}, out[16];
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 256);
    mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, in, out);
    mbedtls_aes_setkey_dec(&aes, key, 256);
    mbedtls_aes_free(&aes);
    (void)mbedtls_ssl_list_ciphersuites();
    (void)mbedtls_ecp_grp_id_list(); // trovata con ThreadSanitizer (ClientHello)
    (void)mbedtls_ecp_curve_list();
    (void)mbedtls_cipher_list();
    (void)mbedtls_md_list();
}

namespace tls_detail
{
// v7.24: sessioni HTTPS contemporanee (prima 1 sola per tutto il processo)
struct TlsGate
{
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
    int active = 0;
    int limit = -1;
    int max_now()
    {
        if (limit < 0)
        {
            struct stat st {};
            limit = ::stat(::psplay::dp("/data/ps_play/tls_serial.txt"), &st) == 0 ? 1 : 6; // v7.25: 6 (prima 4)
            PPL_I("tls", "sessioni HTTPS contemporanee: %d%s", limit,
                  limit == 1 ? " (tls_serial.txt presente)" : "");
        }
        return limit;
    }
};
inline TlsGate &tls_gate()
{
    static TlsGate g;
    return g;
}
} // namespace tls_detail

// HTTPS GET. Ritorna lo status HTTP o -1 su errore TLS/rete.
// definizione del forward dichiarato in net.hpp
// v7.30: [[gnu::used]] = copia sempre emessa: altri file (es. music.cpp) includono solo net.hpp
[[gnu::used]] inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes)
{
    return https_request_fwd(u, "GET", "", "", body, max_bytes); // v7.30
}

inline std::string &tls_last_headers() { thread_local std::string h; return h; } // v10.03
[[gnu::used]] inline int https_request_fwd(const Url &u, const char *method, const std::string &extra_headers,
                             const std::string &payload, std::string &body, int max_bytes)
{
    // v6.2: serializza TUTTE le sessioni TLS — mbedtls non e' thread-safe a
    // livello globale (drbg/liste) e le chiamate concorrenti da downloader,
    // worker ricerca e WebPanel mandavano in crash il processo
    // v7.24: non piu' un lock unico ma un limite di sessioni contemporanee (vedi TlsGate)
    tls_prime();
    // v7.18: DNS e connessione FUORI dal lock (prima una rete lenta bloccava ogni HTTPS)
    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    const std::uint64_t tw = ::psplay::log::now_ms();
    tls_detail::TlsGate &gate = tls_detail::tls_gate();
    ::pthread_mutex_lock(&gate.mu);
    while (gate.active >= gate.max_now())
        ::pthread_cond_wait(&gate.cv, &gate.mu);
    ++gate.active;
    ::pthread_mutex_unlock(&gate.mu);
    if (::psplay::log::now_ms() - tw > 500)
        PPL_W("tls", "attesa %llu ms per una sessione HTTPS libera (%s)",
              static_cast<unsigned long long>(::psplay::log::now_ms() - tw), u.host.c_str());
    struct TlsRelease
    {
        tls_detail::TlsGate *g;
        ~TlsRelease()
        {
            ::pthread_mutex_lock(&g->mu);
            --g->active;
            ::pthread_cond_signal(&g->cv);
            ::pthread_mutex_unlock(&g->mu);
        }
    } release_{&gate};
    body.clear();
    int tls_stage = 0; // 1 seed, 2 config, 3 setup, 4 handshake, 5 write
    int tls_rc = 0;

    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ctr_drbg_context drbg;
    psplay::crumb(std::string("https:") + u.host);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_ctr_drbg_init(&drbg);

    int ret = -1;
    do
    {
        tls_stage = 1;
        if ((tls_rc = mbedtls_ctr_drbg_seed(&drbg, tls_detail::entropy_arc4, nullptr, nullptr,
                                            0)) != 0)
            break;
        tls_stage = 2;
        if ((tls_rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                                  MBEDTLS_SSL_TRANSPORT_STREAM,
                                                  MBEDTLS_SSL_PRESET_DEFAULT)) != 0)
            break;
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        tls_stage = 3;
        if ((tls_rc = mbedtls_ssl_setup(&ssl, &conf)) != 0)
            break;
        mbedtls_ssl_set_hostname(&ssl, u.host.c_str());
        mbedtls_ssl_set_bio(&ssl, &fd, tls_detail::bio_send, tls_detail::bio_recv, nullptr);

        int rc;
        tls_stage = 4;
        psplay::crumb(std::string("https:handshake:") + u.host);
        while ((rc = mbedtls_ssl_handshake(&ssl)) != 0)
        {
            if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
        }
        if (rc != 0)
        {
            tls_rc = rc;
            break;
        }
        tls_stage = 5;

        std::string req = std::string(method) + " " + u.path +
                          " HTTP/1.1\r\nHost: " + u.host +
                          "\r\nUser-Agent: PSPlay/3.0\r\nAccept: */*\r\nConnection: "
                          "close\r\n" + extra_headers;
        if (!extra_headers.empty() && (extra_headers.size() < 2 || extra_headers.compare(extra_headers.size() - 2, 2, "\r\n") != 0))
            req += "\r\n"; // v7.30: intestazioni con o senza \r\n finale
        if (!payload.empty() || std::strcmp(method, "POST") == 0)
            req += "Content-Length: " + std::to_string(payload.size()) + "\r\n";
        req += "\r\n" + payload;
        // v7.30: invio completo (un corpo puo' richiedere piu' scritture)
        std::size_t sent = 0;
        rc = 0;
        while (sent < req.size())
        {
            rc = mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char *>(req.data()) + sent,
                                   req.size() - sent);
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            if (rc <= 0)
                break;
            sent += static_cast<std::size_t>(rc);
        }
        if (rc <= 0)
        {
            tls_rc = rc;
            break;
        }

        unsigned char buf[16384];
        http_prog_begin(); // v7.29
        while (static_cast<int>(body.size()) < max_bytes)
        {
            rc = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            if (rc <= 0)
                break;
            body.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(rc));
            http_prog_note(body);
        }
        ret = 0;
    } while (false);

    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg);
    ::close(fd);
    if (ret != 0)
    {
        static const char *const kStage[] = {"?", "drbg_seed", "config", "setup", "handshake",
                                             "write"};
        char d[96];
        std::snprintf(d, sizeof(d), "%s %s mbedtls -0x%04x", u.host.c_str(),
                      kStage[tls_stage < 6 ? tls_stage : 0],
                      static_cast<unsigned>(tls_rc < 0 ? -tls_rc : tls_rc));
        net_fail("tls", d, tls_rc);
        return -1;
    }

    // spezza header/body come http_get
    int status = -1;
    std::sscanf(body.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t hdr_end = body.find("\r\n\r\n");
    if (hdr_end == std::string::npos)
        return -1;
    const std::string headers = body.substr(0, hdr_end);
    tls_last_headers() = headers; // v10.03: for callers that need a response header (MEGA's X-Hashcash challenge)
    http_note_location(headers); // v7.24: per i redirect
    body = body.substr(hdr_end + 4);
    if (headers.find("chunked") != std::string::npos)
    {
        std::string out;
        const char *p = body.c_str();
        while (*p)
        {
            char *end = nullptr;
            const long chunk = std::strtol(p, &end, 16);
            if (!end || chunk <= 0)
                break;
            p = std::strstr(end, "\r\n");
            if (!p)
                break;
            p += 2;
            out.append(p, static_cast<std::size_t>(chunk));
            p += chunk + 2;
        }
        body = std::move(out);
    }
    return status;
}

} // namespace psplay
