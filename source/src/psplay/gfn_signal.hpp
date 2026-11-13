// PS Play v1.005 b39 - GeForce NOW NVST signaling, PHASE 1 (diagnostic).
// After the queue, connect to the session's signaling WebSocket the way OpenNOW does:
//   wss://<host>[:port]/nvst/sign_in?peer_id=peer-<n>&version=2   with   Sec-WebSocket-Protocol: x-nv-sessionid.<session id>
// and LOG what NVIDIA sends (the SDP offer comes first), so phase 2 (the answer, ICE, media) is written against the real
// messages instead of guesses. TLS through PS Play's own pp_tls (mbedtls 2.28). Nothing is answered yet.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <chrono>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include "mbedtls/ssl.h"

extern "C" int pp_tls_handshake(int *fdp, mbedtls_ssl_context *ssl, const char *host);
extern "C" void pp_tls_end(mbedtls_ssl_context *ssl);
extern "C" int pp_tls_last_error(void);

namespace psplay
{
namespace gfnsig
{
inline std::string b64(const unsigned char *p, std::size_t n)
{
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (std::size_t i = 0; i < n; i += 3)
    {
        const unsigned v = (p[i] << 16) | ((i + 1 < n ? p[i + 1] : 0) << 8) | (i + 2 < n ? p[i + 2] : 0);
        o += t[(v >> 18) & 63];
        o += t[(v >> 12) & 63];
        o += i + 1 < n ? t[(v >> 6) & 63] : '=';
        o += i + 2 < n ? t[v & 63] : '=';
    }
    return o;
}
inline void rnd(unsigned char *p, std::size_t n)
{
    if (FILE *u = std::fopen("/dev/urandom", "rb")) { const std::size_t g = std::fread(p, 1, n, u); std::fclose(u); if (g == n) return; }
    unsigned s = static_cast<unsigned>(std::time(nullptr)) ^ static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(p));
    for (std::size_t i = 0; i < n; ++i) { s = s * 1103515245u + 12345u; p[i] = static_cast<unsigned char>(s >> 16); }
}
inline bool ssl_write_all(mbedtls_ssl_context &ssl, const unsigned char *p, std::size_t n)
{
    while (n)
    {
        const int w = mbedtls_ssl_write(&ssl, p, n);
        if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (w <= 0) return false;
        p += w; n -= static_cast<std::size_t>(w);
    }
    return true;
}
// a masked client frame (RFC 6455: client -> server frames are always masked)
inline bool send_frame(mbedtls_ssl_context &ssl, int opcode, const std::string &payload)
{
    std::string f;
    f += static_cast<char>(0x80 | opcode);
    const std::size_t n = payload.size();
    if (n < 126) f += static_cast<char>(0x80 | n);
    else if (n < 65536) { f += static_cast<char>(0x80 | 126); f += static_cast<char>(n >> 8); f += static_cast<char>(n & 255); }
    else { f += static_cast<char>(0x80 | 127); for (int i = 7; i >= 0; --i) f += static_cast<char>((static_cast<std::uint64_t>(n) >> (8 * i)) & 255); }
    unsigned char m[4]; rnd(m, 4);
    f.append(reinterpret_cast<char *>(m), 4);
    for (std::size_t i = 0; i < n; ++i) f += static_cast<char>(payload[i] ^ m[i & 3]);
    return ssl_write_all(ssl, reinterpret_cast<const unsigned char *>(f.data()), f.size());
}

// log(line) receives every step and every message (truncated); summary = one line for the user
template <class Log>
inline bool probe(const std::string &sig_url, const std::string &session_id, Log log, std::string &summary)
{
    summary.clear();
    if (sig_url.rfind("rtsp", 0) == 0) { summary = "NVIDIA gave an RTSP endpoint (" + sig_url + "): not WebRTC"; log(summary); return false; }
    std::string rest = sig_url;
    if (rest.rfind("wss://", 0) == 0) rest = rest.substr(6);
    else if (rest.rfind("https://", 0) == 0) rest = rest.substr(8);
    const std::size_t slash = rest.find('/');
    std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
    std::string path = slash == std::string::npos ? "/nvst/" : rest.substr(slash);
    std::string host = hostport, port = "443";
    const std::size_t colon = hostport.rfind(':');
    if (colon != std::string::npos && hostport.find(']') == std::string::npos) { host = hostport.substr(0, colon); port = hostport.substr(colon + 1); }
    if (path.find("sign_in") == std::string::npos)
    {
        unsigned char r[4]; rnd(r, 4);
        const unsigned peer = ((r[0] << 24) | (r[1] << 16) | (r[2] << 8) | r[3]) & 0x7fffffff;
        if (path.empty() || path.back() != '/') path += '/';
        path += "sign_in?peer_id=peer-" + std::to_string(peer) + "&version=2";
    }
    log("connect " + host + ":" + port + " path " + path);
    // v1.005 b41: build 40 got "HTTP/1.1 504 Gateway Time-out" - right after the queue the streaming rig can still be
    // starting. As OpenNOW-Switch: retry transient failures before the first offer, a few times within ~30 s.
    const auto tstart = std::chrono::steady_clock::now();
    int fd = -1;
    mbedtls_ssl_context ssl;
    std::string in;
    static unsigned char buf[16384];
    auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    for (int attempt = 1;; ++attempt)
    {
    addrinfo hints{}, *ai = nullptr;
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &ai) != 0 || !ai) { summary = "DNS failed for " + host; log(summary); return false; }
    fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    const bool tcp = fd >= 0 && ::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0;
    freeaddrinfo(ai);
    if (!tcp) { if (fd >= 0) ::close(fd); summary = "TCP connect failed to " + host + ":" + port; log(summary); return false; }
    if (pp_tls_handshake(&fd, &ssl, host.c_str()) != 0)
    {
        char e[32]; std::snprintf(e, sizeof e, "-0x%04x", -pp_tls_last_error());
        ::close(fd);
        summary = std::string("TLS handshake failed (mbedtls ") + e + ")";
        log(summary);
        return false;
    }
    unsigned char key[16]; rnd(key, 16);
    const std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Key: " + b64(key, 16) + "\r\nSec-WebSocket-Version: 13\r\n"
                            "Sec-WebSocket-Protocol: x-nv-sessionid." + session_id + "\r\n"
                            "Origin: https://play.geforcenow.com\r\n"
                            "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130.0 Safari/537.36\r\n\r\n";
    bool ok = ssl_write_all(ssl, reinterpret_cast<const unsigned char *>(req.data()), req.size());
    in.clear();
    t0 = std::chrono::steady_clock::now();
    while (ok && in.find("\r\n\r\n") == std::string::npos && secs() < 10.0)
    {
        const int r = mbedtls_ssl_read(&ssl, buf, sizeof buf);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_TIMEOUT) continue;
        if (r <= 0) break;
        in.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(r));
    }
    const std::size_t he = in.find("\r\n\r\n");
    log("upgrade answer: " + in.substr(0, std::min<std::size_t>(he == std::string::npos ? in.size() : he, 600)));
    if (he == std::string::npos || in.find(" 101") == std::string::npos || in.find(" 101") > in.find("\r\n"))
    {
        const std::string first = in.substr(0, std::min<std::size_t>(in.find("\r\n"), 80));
        pp_tls_end(&ssl); ::close(fd);
        const bool transient = first.find(" 502") != std::string::npos || first.find(" 503") != std::string::npos ||
                               first.find(" 504") != std::string::npos || first.empty();
        const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - tstart).count();
        if (transient && attempt < 5 && waited < 30.0)
        {
            log("attempt " + std::to_string(attempt) + ": " + (first.empty() ? std::string("no answer") : first) + " - retrying in 3 s");
            ::sleep(3);
            continue;
        }
        summary = "signaling did not accept the WebSocket (" + first + ") after " + std::to_string(attempt) + " attempt(s)";
        return false;
    }
    log("WebSocket accepted (attempt " + std::to_string(attempt) + ")");
    break;
    }   // retry loop
    in.erase(0, in.find("\r\n\r\n") + 4);   // accepted: the headers end here
    int messages = 0;
    std::string first;
    while (secs() < 20.0 && messages < 8)
    {
        // a whole frame?
        if (in.size() >= 2)
        {
            const unsigned char b0 = static_cast<unsigned char>(in[0]), b1 = static_cast<unsigned char>(in[1]);
            std::size_t n = b1 & 0x7f, hl = 2;
            if (n == 126 && in.size() >= 4) { n = (static_cast<unsigned char>(in[2]) << 8) | static_cast<unsigned char>(in[3]); hl = 4; }
            else if (n == 127 && in.size() >= 10) { n = 0; for (int i = 0; i < 8; ++i) n = (n << 8) | static_cast<unsigned char>(in[2 + i]); hl = 10; }
            else if (n >= 126) goto more;
            if (b1 & 0x80) hl += 4;   // a masked server frame (not expected)
            if (in.size() >= hl + n)
            {
                std::string pl = in.substr(hl, n);
                in.erase(0, hl + n);
                const int op = b0 & 0x0f;
                if (op == 9) { send_frame(ssl, 10, pl); log("ping -> pong"); continue; }
                if (op == 8) { log("server closed the WebSocket"); break; }
                ++messages;
                if (first.empty()) first = pl.substr(0, 120);
                char hd[48]; std::snprintf(hd, sizeof hd, "message %d (%s, %zu B): ", messages, op == 2 ? "binary" : "text", pl.size());
                log(std::string(hd) + pl.substr(0, 1800));
                continue;
            }
        }
    more:
        {
            const int r = mbedtls_ssl_read(&ssl, buf, sizeof buf);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_TIMEOUT) continue;
            if (r <= 0) { log("connection ended (" + std::to_string(r) + ")"); break; }
            in.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(r));
        }
    }
    send_frame(ssl, 8, std::string("\x03\xe8", 2));   // normal close
    pp_tls_end(&ssl);
    ::close(fd);
    summary = messages ? "signaling connected: " + std::to_string(messages) + " message(s) received (first: " + first + ")"
                       : "signaling connected but NVIDIA sent nothing in 20 s";
    log(summary);
    return messages > 0;
}
} // namespace gfnsig
} // namespace psplay
