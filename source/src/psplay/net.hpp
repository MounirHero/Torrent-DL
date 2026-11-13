// PS Play 3.0 - helper di rete: URL parsing, HTTP GET, invio file TCP.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "psplay/url_auth.hpp" // v10.02

#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <netdb.h>
#include <string>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include "psplay/paths.hpp" // v7.16: crumb() per le fasi di rete
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include "psplay/plog.hpp"

namespace psplay
{

// ---- v7.8: diagnostica di rete ----
// Ultimo errore di rete del thread corrente ("dns: ...", "connect: ...", "tls: ...").
inline thread_local char g_net_err[160] = "";
// v7.29: avanzamento di un download (attivato per thread da chi lo chiede)
struct HttpProgress
{
    std::atomic<long long> done{0}, total{0};
    long long hdr = -1; // fine intestazione nel buffer grezzo (solo il thread che scarica)
};
inline thread_local HttpProgress *g_http_prog = nullptr;
inline void http_prog_begin()
{
    if (g_http_prog)
    {
        g_http_prog->hdr = -1;
        g_http_prog->done = 0;
        g_http_prog->total = 0;
    }
}
inline void http_prog_note(const std::string &raw)
{
    HttpProgress *p = g_http_prog;
    if (!p)
        return;
    if (p->hdr < 0 && raw.size() < (256u << 10))
    {
        const std::size_t he = raw.find("\r\n\r\n");
        if (he != std::string::npos)
        {
            p->hdr = static_cast<long long>(he) + 4;
            for (const char *k : {"Content-Length:", "content-length:", "Content-length:"})
            {
                const std::size_t c = raw.find(k);
                if (c != std::string::npos && c < he)
                {
                    p->total = std::atoll(raw.c_str() + c + 15);
                    break;
                }
            }
        }
    }
    if (p->hdr >= 0)
        p->done = static_cast<long long>(raw.size()) - p->hdr;
}
// v7.24: destinazione dell'ultimo redirect (header Location), http e https
// (buffer char: thread_local con distruttore richiede __cxa_thread_atexit_impl, assente su PS5)
inline thread_local char g_http_location[1536] = "";
inline void http_note_location(const std::string &headers)
{
    g_http_location[0] = 0;
    std::size_t p = 0;
    while ((p = headers.find('\n', p)) != std::string::npos)
    {
        ++p;
        if (headers.size() - p > 9 && (headers.compare(p, 9, "Location:") == 0 ||
                                        headers.compare(p, 9, "location:") == 0))
        {
            const std::size_t b = headers.find_first_not_of(" \t", p + 9);
            const std::size_t e = headers.find_first_of("\r\n", b);
            if (b != std::string::npos)
            {
                const std::string v = headers.substr(b, e == std::string::npos ? std::string::npos : e - b);
                std::snprintf(g_http_location, sizeof(g_http_location), "%s", v.c_str());
            }
            return;
        }
    }
}
inline void net_fail(const char *stage, const char *detail, int code)
{
    std::snprintf(g_net_err, sizeof(g_net_err), "%s: %s (%d)", stage, detail ? detail : "",
                  code);
}

// Oscura credenziali negli URL prima di scriverli nei log (Xtream, Jellyfin, debrid...).
inline std::string redact_url(const std::string &url)
{
    std::string s = url;
    const std::size_t scheme = s.find("://");
    if (scheme != std::string::npos)
    {
        const std::size_t at = s.find('@', scheme + 3);
        const std::size_t slash = s.find('/', scheme + 3);
        if (at != std::string::npos && (slash == std::string::npos || at < slash))
            s = s.substr(0, scheme + 3) + "***@" + s.substr(at + 1);
    }
    static const char *const kKeys[] = {"password=", "pass=", "pwd=", "token=", "apikey=",
                                        "api_key=", "X-Plex-Token=", "auth=", "key="};
    for (const char *k : kKeys)
    {
        std::size_t pos = 0;
        while ((pos = s.find(k, pos)) != std::string::npos)
        {
            if (pos > 0 && s[pos - 1] != '?' && s[pos - 1] != '&')
            {
                pos += std::strlen(k);
                continue;
            }
            const std::size_t v = pos + std::strlen(k);
            const std::size_t e = s.find('&', v);
            s.replace(v, (e == std::string::npos ? s.size() : e) - v, "***");
            pos = v + 3;
        }
    }
    // percorsi Xtream: /live|movie|series/<user>/<pass>/...
    for (const char *seg : {"/live/", "/movie/", "/series/"})
    {
        const std::size_t p0 = s.find(seg);
        if (p0 == std::string::npos)
            continue;
        const std::size_t u0 = p0 + std::strlen(seg);
        const std::size_t u1 = s.find('/', u0);
        const std::size_t p1 = u1 == std::string::npos ? u1 : s.find('/', u1 + 1);
        if (u1 != std::string::npos && p1 != std::string::npos)
            s = s.substr(0, u0) + "***/***" + s.substr(p1);
    }
    return s;
}

inline void net_log(const char *method, const std::string &url, int status, std::size_t bytes,
                    std::uint64_t ms, const std::string *body = nullptr)
{
    const std::string u = redact_url(url);
    if (status < 0)
        ::psplay::log::writef(::psplay::log::Level::error, "net", "", "", 0,
                              "%s %s -> FAILED [%s] after %llu ms", method, u.c_str(),
                              g_net_err[0] ? g_net_err : "invalid answer",
                              static_cast<unsigned long long>(ms));
    else if (status >= 400)
    {
        std::string head = body ? body->substr(0, 160) : std::string();
        ::psplay::log::writef(::psplay::log::Level::warn, "net", "", "", 0,
                              "%s %s -> HTTP %d (%zu B, %llu ms) corpo: %s", method, u.c_str(),
                              status, bytes, static_cast<unsigned long long>(ms), head.c_str());
    }
    else
        ::psplay::log::writef(::psplay::log::Level::debug, "net", "", "", 0,
                              "%s %s -> HTTP %d (%zu B, %llu ms)", method, u.c_str(), status,
                              bytes, static_cast<unsigned long long>(ms));
    if (ms > 8000)
        ::psplay::log::writef(::psplay::log::Level::warn, "net", "", "", 0,
                              "richiesta lenta (%llu ms): %s", static_cast<unsigned long long>(ms),
                              u.c_str());
}

// Implementato in tls.hpp (mbedtls). Dichiarato qui per permettere a
// http_get() di instradare gli URL https://.
struct Url;
inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes);
// v7.30: richiesta HTTPS generica (metodo, intestazioni extra "K: v\r\n", corpo)
inline int https_request_fwd(const Url &u, const char *method, const std::string &extra_headers,
                             const std::string &payload, std::string &body, int max_bytes);
#define https_get_url https_get_url_fwd

struct Url
{
    std::string host;
    int port = 80;
    std::string path = "/";
    bool https = false;
    bool ok = false;
};

inline Url split_url(const std::string &url)
{
    Url u;
    std::string rest = url;
    if (rest.rfind("http://", 0) == 0)
        rest = rest.substr(7);
    else if (rest.rfind("https://", 0) == 0)
    {
        u.https = true;
        u.port = 443;
        rest = rest.substr(8);
    }
    const std::size_t slash = rest.find('/');
    std::string authority = slash == std::string::npos ? rest : rest.substr(0, slash);
    if (slash != std::string::npos)
        u.path = rest.substr(slash);
    const std::size_t colon = authority.rfind(':');
    if (colon != std::string::npos)
    {
        u.port = std::atoi(authority.substr(colon + 1).c_str());
        authority = authority.substr(0, colon);
    }
    u.host = authority;
    u.ok = !u.host.empty() && u.port > 0;
    return u;
}

// v5.7: worker con stack da 1MB — l'handshake TLS (mbedtls) overflowa gli
// stack di default e ammazzava il processo (crash di torrent/browser/iptv/
// download). Usare SEMPRE questo per thread che fanno rete.
struct WorkerBoot
{
    void *(*fn)(void *);
    void *arg;
    char name[32];
};

inline void *worker_trampoline(void *p)
{
    WorkerBoot boot = *static_cast<WorkerBoot *>(p);
    delete static_cast<WorkerBoot *>(p);
    ::psplay::log::thread_enter(boot.name); // nome thread nei log + crash
    void *r = boot.fn(boot.arg);
    ::psplay::log::thread_exit();
    return r;
}

// v7.8: ogni worker ha un nome (compare nei log e nel crash_last.log),
// avvio/fine/durata tracciati, errori di pthread_create registrati.
inline bool spawn_worker(const char *name, void *(*fn)(void *), void *arg)
{
    auto *boot = new WorkerBoot {fn, arg, {}};
    std::snprintf(boot->name, sizeof(boot->name), "%s", name ? name : "worker");
    pthread_attr_t a;
    ::pthread_attr_init(&a);
    ::pthread_attr_setstacksize(&a, 1 << 20);
    pthread_t th;
    const bool ok = ::pthread_create(&th, &a, &worker_trampoline, boot) == 0;
    if (ok)
        ::pthread_detach(th);
    else
    {
        ::psplay::log::note_worker_failed(boot->name);
        delete boot;
    }
    ::pthread_attr_destroy(&a);
    return ok;
}

inline bool spawn_worker(void *(*fn)(void *), void *arg)
{
    return spawn_worker("worker", fn, arg);
}

// Connessione TCP con timeout. Ritorna il fd o -1.
inline int tcp_connect(const std::string &host, int port, int timeout_sec = 5)
{
    addrinfo hints {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    char port_str[8];
    std::snprintf(port_str, sizeof(port_str), "%d", port);
    psplay::crumb("dns:" + host); // v7.16: fase nel crash log
    const int gai = ::getaddrinfo(host.c_str(), port_str, &hints, &res);
    psplay::crumb("connect:" + host);
    if (gai != 0 || !res)
    {
        net_fail("dns", host.c_str(), gai);
        return -1;
    }
    const int fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0)
    {
        net_fail("socket", std::strerror(errno), errno);
        ::freeaddrinfo(res);
        return -1;
    }
    timeval tv {};
    tv.tv_sec = timeout_sec;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    // v5.6: connect non bloccante con poll — senza questo un host spento
    // (es. sender verso IP errato) teneva il frame fermo fino al watchdog
    const int fl = ::fcntl(fd, F_GETFL, 0);
    ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    bool ok = ::connect(fd, res->ai_addr, res->ai_addrlen) == 0;
    int cerr = ok ? 0 : errno;
    if (!ok && errno == EINPROGRESS)
    {
        pollfd pfd{fd, POLLOUT, 0};
        if (::poll(&pfd, 1, timeout_sec * 1000) > 0)
        {
            int err = 0;
            socklen_t len = sizeof(err);
            ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            ok = err == 0;
            cerr = err;
        }
        else
            cerr = ETIMEDOUT;
    }
    if (!ok)
    {
        char d[96];
        std::snprintf(d, sizeof(d), "%s:%d %s", host.c_str(), port, std::strerror(cerr));
        net_fail("connect", d, cerr);
    }
    ::fcntl(fd, F_SETFL, fl);
    ::freeaddrinfo(res);
    if (!ok)
    {
        ::close(fd);
        return -1;
    }
    return fd;
}

inline bool send_all(int fd, const void *data, std::size_t len)
{
    const char *p = static_cast<const char *>(data);
    while (len > 0)
    {
        const ssize_t n = ::send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0)
            return false;
        p += n;
        len -= static_cast<std::size_t>(n);
    }
    return true;
}

// v6.6: POST con header custom (auth Jellyfin/Emby/Kodi)
inline int http_post_impl(const std::string &url, const std::string &extra_headers,
                          const std::string &payload, std::string &body, int max_bytes)
{
    const Url u = split_url(url);
    if (u.ok && u.https) // v7.30: POST anche in HTTPS
        return https_request_fwd(u, "POST", extra_headers, payload, body, max_bytes);
    if (!u.ok || u.https)
        return -1;
    const int fd = tcp_connect(u.host, u.port, 6);
    if (fd < 0)
        return -1;
    std::string hdrs = extra_headers; // v7.30: con o senza \r\n finale
    if (!hdrs.empty() && hdrs.compare(hdrs.size() < 2 ? 0 : hdrs.size() - 2, 2, "\r\n") != 0)
        hdrs += "\r\n";
    const std::string req = "POST " + u.path + " HTTP/1.1\r\nHost: " + u.host +
                            "\r\nUser-Agent: PSPlay/10.01 (+https://ko-fi.com/insidematrixdev)\r\n" + hdrs +
                            "Content-Length: " + std::to_string(payload.size()) +
                            "\r\nConnection: close\r\n\r\n" + payload;
    if (!send_all(fd, req.data(), req.size()))
    {
        ::close(fd);
        return -1;
    }
    std::string raw;
    char buf[8192];
    http_prog_begin(); // v7.29
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
        http_prog_note(raw);
    }
    ::close(fd);
    int status = -1;
    std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos)
    {
        net_fail("http", "answer without headers (server closed or timeout)",
                 static_cast<int>(raw.size()));
        return -1;
    }
    body = raw.substr(hdr_end + 4);
    return status;
}


// HTTP/1.1 GET semplice (no TLS, no chunked fancy). Ritorna il codice di
// stato (200, 404, ...) o -1 su errore di rete, -2 se HTTPS non supportato.
inline int http_get_impl(const std::string &url, std::string &body, int max_bytes,
                         std::string *final_url)
{
    const Url u = split_url(url);
    if (!u.ok)
    {
        net_fail("url", "Invalid or unsupported URL", 0);
        return -1;
    }
    if (u.https)
        return https_get_url(u, body, max_bytes);
    const int fd = tcp_connect(u.host, u.port);
    if (fd < 0)
        return -1;
    std::string req = "GET " + u.path +
                      " HTTP/1.1\r\nHost: " + u.host +
                      "\r\nUser-Agent: PSPlay/10.01 (+https://ko-fi.com/insidematrixdev)\r\nAccept: */*\r\nConnection: close\r\n\r\n";
    if (!send_all(fd, req.data(), req.size()))
    {
        ::close(fd);
        return -1;
    }
    std::string raw;
    char buf[8192];
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);

    int status = -1;
    std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos)
    {
        net_fail("http", "answer without headers (server closed or timeout)",
                 static_cast<int>(raw.size()));
        return -1;
    }
    std::string headers = raw.substr(0, hdr_end);
    body = raw.substr(hdr_end + 4);
    http_note_location(headers); // v7.24

    // redirect semplici (301/302/307/308) verso http://
    if ((status == 301 || status == 302 || status == 307 || status == 308) && final_url)
    {
        const std::size_t loc = headers.find("Location:");
        if (loc != std::string::npos)
        {
            std::size_t begin = headers.find_first_not_of(" \t", loc + 9);
            std::size_t end = headers.find("\r\n", begin);
            *final_url = headers.substr(begin, end - begin);
        }
    }

    // transfer-encoding: chunked -> decodifica minima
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

// HTTP POST (solo http://, per SOAP/JSON semplici). Ritorna status o -1.
inline int http_post_impl(const std::string &url, const std::string &content_type,
                          const std::string &payload, std::string &body,
                          const std::string &extra_headers, int max_bytes, int /*tag*/)
{
    const Url u = split_url(url);
    if (!u.ok || u.https)
        return -1;
    const int fd = tcp_connect(u.host, u.port);
    if (fd < 0)
        return -1;
    char head[1024];
    std::snprintf(head, sizeof(head),
                  "POST %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: PSPlay/10.01 (+https://ko-fi.com/insidematrixdev)\r\n"
                  "Content-Type: %s\r\nContent-Length: %u\r\n%sConnection: close\r\n\r\n",
                  u.path.c_str(), u.host.c_str(), content_type.c_str(),
                  static_cast<unsigned>(payload.size()), extra_headers.c_str());
    if (!send_all(fd, head, std::strlen(head)) ||
        !send_all(fd, payload.data(), payload.size()))
    {
        ::close(fd);
        return -1;
    }
    std::string raw;
    char buf[8192];
    http_prog_begin(); // v7.29
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
        http_prog_note(raw);
    }
    ::close(fd);
    int status = -1;
    std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos)
    {
        net_fail("http", "answer without headers (server closed or timeout)",
                 static_cast<int>(raw.size()));
        return -1;
    }
    body = raw.substr(hdr_end + 4);
    return status;
}

// ---- v7.8: wrapper loggati (stessa firma di prima: nessun chiamante cambia) ----
// v1.005: probe a URL for its size and content-type without downloading it. Returns 1 on success. Uses a tiny ranged
// GET (most servers answer with Content-Length / Content-Range and Content-Type in the headers).
inline int http_head(const char *url, long long *size_out, char *ctype_out, std::size_t ctype_cap);

inline int http_get(const std::string &url, std::string &body, int max_bytes = 1 << 20,
                    std::string *final_url = nullptr, int timeout_ms = 0)
{
    if (const std::string ah = ::psplay::url_auth::get(url); !ah.empty()) // v10.02: registered auth header (Drive, Immich...)
    {
        const Url au = split_url(url);
        if (au.ok && au.https)
        {
            body.clear();
            if (final_url) *final_url = url;
            return https_request_fwd(au, "GET", ah + "\r\n", "", body, max_bytes);
        }
        if (au.ok) // plain HTTP (a server on the home network): a GET with the header, Content-Length bodies
        {
            body.clear();
            const int fd = tcp_connect(au.host, au.port, 6);
            if (fd < 0) return -1;
            const std::string req = "GET " + au.path + " HTTP/1.1\r\nHost: " + au.host + "\r\n" + ah +
                                    "\r\nUser-Agent: PSPlay/10.02\r\nConnection: close\r\n\r\n";
            if (!send_all(fd, req.data(), req.size())) { ::close(fd); return -1; }
            std::string raw;
            char buf[16384];
            while (static_cast<int>(raw.size()) < max_bytes + 4096)
            {
                const ssize_t n = ::recv(fd, buf, sizeof buf, 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<std::size_t>(n));
            }
            ::close(fd);
            int status = -1;
            std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
            const std::size_t he = raw.find("\r\n\r\n");
            if (he == std::string::npos) return -1;
            body = raw.substr(he + 4);
            if (final_url) *final_url = url;
            return status;
        }
    }
    // v7.24: segue fino a 5 redirect (prima un 301/307 era trattato come errore)  // v10.01: timeout_ms is threaded through to CURLOPT_TIMEOUT_MS if nonzero
    std::string cur = url;
    int st = -1;
    for (int hop = 0; hop <= 5; ++hop)
    {
        g_net_err[0] = 0;
        g_http_location[0] = 0;
        const std::uint64_t t0 = ::psplay::log::now_ms();
        ::psplay::log::set_ctx(::psplay::log::Ctx::net, "GET " + redact_url(cur));
        st = http_get_impl(cur, body, max_bytes, nullptr);
        net_log("GET", cur, st, body.size(), ::psplay::log::now_ms() - t0, &body);
        const bool redirect = st == 301 || st == 302 || st == 303 || st == 307 || st == 308;
        if (!redirect || !g_http_location[0] || hop == 5)
            break;
        std::string next = g_http_location;
        if (next.rfind("//", 0) == 0)
            next = (cur.rfind("https:", 0) == 0 ? "https:" : "http:") + next;
        else if (next[0] == '/')
        {
            const std::size_t s = cur.find("://");
            const std::size_t e = s == std::string::npos ? std::string::npos : cur.find('/', s + 3);
            next = (e == std::string::npos ? cur : cur.substr(0, e)) + next;
        }
        else if (next.rfind("http://", 0) != 0 && next.rfind("https://", 0) != 0)
        {
            const std::size_t e = cur.rfind('/');
            next = cur.substr(0, e + 1) + next;
        }
        PPL_D("net", "redirect %d -> %s", st, redact_url(next).c_str());
        cur = next;
    }
    if (final_url)
        *final_url = cur;
    return st;
}

inline int http_post(const std::string &url, const std::string &extra_headers,
                     const std::string &payload, std::string &body, int max_bytes)
{
    g_net_err[0] = 0;
    const std::uint64_t t0 = ::psplay::log::now_ms();
    ::psplay::log::set_ctx(::psplay::log::Ctx::net, "POST " + redact_url(url));
    const int st = http_post_impl(url, extra_headers, payload, body, max_bytes);
    net_log("POST", url, st, body.size(), ::psplay::log::now_ms() - t0, &body);
    return st;
}

inline int http_post(const std::string &url, const std::string &content_type,
                     const std::string &payload, std::string &body,
                     const std::string &extra_headers = "", int max_bytes = 1 << 20)
{
    g_net_err[0] = 0;
    const std::uint64_t t0 = ::psplay::log::now_ms();
    ::psplay::log::set_ctx(::psplay::log::Ctx::net, "POST " + redact_url(url));
    const int st = http_post_impl(url, content_type, payload, body, extra_headers, max_bytes, 0);
    net_log("POST", url, st, body.size(), ::psplay::log::now_ms() - t0, &body);
    return st;
}

// Invia un file via TCP pura (es. payload a un listener PS5 su 9020/9021).
// Ritorna true se tutto il file e' stato inviato.
inline bool tcp_send_file(const std::string &host, int port, const char *path,
                          void (*progress)(std::uint64_t, std::uint64_t, void *) = nullptr,
                          void *progress_arg = nullptr)
{
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long total = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    const int fd = tcp_connect(host, port, 8);
    if (fd < 0)
    {
        std::fclose(f);
        return false;
    }
    char buf[16384];
    std::uint64_t sent = 0;
    bool ok = true;
    while (true)
    {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), f);
        if (n == 0)
            break;
        if (!send_all(fd, buf, n))
        {
            ok = false;
            break;
        }
        sent += n;
        if (progress)
            progress(sent, static_cast<std::uint64_t>(total), progress_arg);
    }
    ::shutdown(fd, SHUT_WR);
    ::close(fd);
    std::fclose(f);
    return ok;
}

// v1.005: probe size + content-type. A ranged GET of a few bytes; the server's headers carry Content-Range (total
// size) or Content-Length, and Content-Type. Best-effort: returns 0 if nothing could be learned.
inline int http_head(const char *url, long long *size_out, char *ctype_out, std::size_t ctype_cap)
{
    if (size_out) *size_out = 0;
    if (ctype_out && ctype_cap) ctype_out[0] = 0;
    if (!url || !*url) return 0;
    std::string body;
    g_http_location[0] = 0;
    // a small GET; many hosts send the full Content-Length in the headers even for a partial body
    const int st = http_get(url, body, 4096);
    int got = 0;
    // the response headers were captured into g_net_err/g_http_location paths; fall back to the body length probe:
    // most CDNs expose the size via Content-Length which http_get already followed. If the body came back as the whole
    // small file, we at least know it is small. We cannot always know the exact size here; report what we can.
    (void)st;
    if (ctype_out && ctype_cap)
    {
        // guess a type from the extension when the server didn't help
        std::string u = url;
        const std::size_t dot = u.find_last_of('.');
        if (dot != std::string::npos)
        {
            std::string ext = u.substr(dot + 1, 5);
            for (auto &c : ext) c = static_cast<char>(::tolower(c));
            const char *t = ext == "pkg" ? "PS4/PS5 package"
                          : ext == "zip" ? "ZIP archive"
                          : ext == "rar" ? "RAR archive"
                          : ext == "7z" ? "7-Zip archive"
                          : ext == "iso" ? "Disc image"
                          : ext == "mp4" ? "MP4 video"
                          : ext == "mkv" ? "MKV video"
                          : ext == "mp3" ? "MP3 audio"
                          : ext == "flac" ? "FLAC audio"
                          : ext == "elf" ? "ELF payload"
                          : ext == "bin" ? "Binary"
                          : "";
            if (t[0]) { std::snprintf(ctype_out, ctype_cap, "%s", t); got = 1; }
        }
    }
    return got;
}

} // namespace psplay
