// PS Play v10.02 - one HTTP(S) request with any method and extra headers ("K: v\r\n"), for the REST services
// (debrid, Trakt, ...). http_get() has no header parameter and the content-type http_post() overload is
// plain HTTP only, so the HTTPS path goes straight to https_request_fwd (tls.hpp).
#pragma once
#include <curl/curl.h>
#include <cstring>

#include "psplay/net.hpp"

#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>
#include <string>

namespace psplay
{

// v10.03: the same request through libcurl (OpenSSL, TLS 1.3) - for hosts whose TLS PS Play's own stack cannot complete
// (log #66: api.mangadex.org -> "handshake mbedtls -0x7780", a fatal alert: TLS 1.3 / modern ciphers only)
inline size_t api_curl_wr(char *p, size_t sz, size_t n, void *u)
{
    auto *b = static_cast<std::string *>(u);
    b->append(p, sz * n);
    return sz * n;
}
inline int api_req_curl(const char *method, const std::string &url, const std::string &headers, const std::string &payload, std::string &body,
                        std::size_t max_bytes)
{
    CURL *c = curl_easy_init();
    if (!c) return -1;
    curl_slist *h = nullptr;
    for (std::size_t a = 0; a < headers.size();)
    {
        std::size_t e = headers.find('\n', a);
        if (e == std::string::npos) e = headers.size();
        std::string line = headers.substr(a, e - a);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) h = curl_slist_append(h, line.c_str());
        a = e + 1;
    }
    body.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    if (std::strcmp(method, "GET") != 0) { curl_easy_setopt(c, CURLOPT_POSTFIELDS, payload.c_str()); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(payload.size())); }
    if (h) curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PSPlay/10 (PS5)");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, api_curl_wr);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    long st = -1;
    if (curl_easy_perform(c) == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    if (body.size() > max_bytes) body.resize(max_bytes);
    return static_cast<int>(st);
}
inline int api_req(const char *method, const std::string &url, const std::string &headers, const std::string &payload,
                   std::string &body, int max_bytes = 4 << 20)
{
    body.clear();
    const Url u = split_url(url);
    if (u.ok && u.https)
    {
        const int st = https_request_fwd(u, method, headers, payload, body, max_bytes);
        // v10.02: some hosts (api.mangadex.org, api.nasa.gov: log #61, -1 in 0.3 s) fail on this TLS path while the
        // generic downloader reaches them - a failed GET gets a second try there
        if (st < 0) // the TLS handshake failed: libcurl (OpenSSL, TLS 1.3), any method, the same headers
        {
            body.clear();
            const int st2 = api_req_curl(method, url, headers, payload, body, static_cast<std::size_t>(max_bytes));
            if (st2 > 0) return st2;
            if (std::strcmp(method, "GET") == 0) { body.clear(); const int st3 = http_get(url, body, max_bytes); if (st3 > 0) return st3; }
        }
        return st;
    }
    if (std::strcmp(method, "GET") == 0)
        return http_get(url, body, max_bytes);
    if (std::strcmp(method, "POST") == 0)
        return http_post(url, headers, payload, body, max_bytes);
    // v10.02: PATCH / PUT / DELETE over plain HTTP (local servers such as Audiobookshelf)
    if (!u.ok)
        return -1;
    const int fd = tcp_connect(u.host, u.port, 6);
    if (fd < 0)
        return -1;
    std::string hdrs = headers;
    if (!hdrs.empty() && hdrs.compare(hdrs.size() < 2 ? 0 : hdrs.size() - 2, 2, "\r\n") != 0)
        hdrs += "\r\n";
    const std::string req = std::string(method) + " " + u.path + " HTTP/1.1\r\nHost: " + u.host +
                            "\r\n" + (hdrs.find("User-Agent:") != std::string::npos ? std::string() : std::string("User-Agent: PSPlay/10.02\r\n")) + // b42: a caller's own UA wins
                            hdrs + "Content-Length: " + std::to_string(payload.size()) +
                            "\r\nConnection: close\r\n\r\n" + payload;
    if (!send_all(fd, req.data(), req.size()))
    {
        ::close(fd);
        return -1;
    }
    std::string raw;
    char buf[8192];
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof buf, 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);
    int status = -1;
    std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t he = raw.find("\r\n\r\n");
    if (he != std::string::npos)
        body = raw.substr(he + 4);
    return status;
}
} // namespace psplay
