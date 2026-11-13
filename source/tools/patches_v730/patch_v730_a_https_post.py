# v7.30: richieste HTTPS generiche (POST con intestazioni e corpo)
# Il client TLS sapeva fare solo GET; http_post rifiutava gli URL https://. Il login di
# Jellyfin/Emby e' un POST, e molti server stanno dietro HTTPS.
#  - tls.hpp: https_request_fwd(url, metodo, intestazioni, corpo); https_get_url_fwd = GET
#  - http_post: per gli https:// usa https_request_fwd
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

n = load('src/psplay/net.hpp')
n = rep(n, '''inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes);''',
        '''inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes);
// v7.30: richiesta HTTPS generica (metodo, intestazioni extra "K: v\\r\\n", corpo)
inline int https_request_fwd(const Url &u, const char *method, const std::string &extra_headers,
                             const std::string &payload, std::string &body, int max_bytes);''')
n = rep(n, '''inline int http_post_impl(const std::string &url, const std::string &extra_headers,
                          const std::string &payload, std::string &body, int max_bytes)
{
    const Url u = split_url(url);
    if (!u.ok || u.https)
        return -1;''', '''inline int http_post_impl(const std::string &url, const std::string &extra_headers,
                          const std::string &payload, std::string &body, int max_bytes)
{
    const Url u = split_url(url);
    if (u.ok && u.https) // v7.30: POST anche in HTTPS
        return https_request_fwd(u, "POST", extra_headers, payload, body, max_bytes);
    if (!u.ok || u.https)
        return -1;''')
save('src/psplay/net.hpp', n)

t = load('src/psplay/tls.hpp')
t = rep(t, '''inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes)
{''', '''// v7.30: [[gnu::used]] = copia sempre emessa: altri file (es. music.cpp) includono solo net.hpp
[[gnu::used]] inline int https_get_url_fwd(const Url &u, std::string &body, int max_bytes)
{
    return https_request_fwd(u, "GET", "", "", body, max_bytes); // v7.30
}

[[gnu::used]] inline int https_request_fwd(const Url &u, const char *method, const std::string &extra_headers,
                             const std::string &payload, std::string &body, int max_bytes)
{''')
t = rep(t, '''        std::string req = "GET " + u.path +
                          " HTTP/1.1\\r\\nHost: " + u.host +
                          "\\r\\nUser-Agent: PSPlay/3.0\\r\\nAccept: */*\\r\\nConnection: "
                          "close\\r\\n\\r\\n";
        while ((rc = mbedtls_ssl_write(&ssl,
                                       reinterpret_cast<const unsigned char *>(req.data()),
                                       req.size())) <= 0)
        {
            if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
        }''', '''        std::string req = std::string(method) + " " + u.path +
                          " HTTP/1.1\\r\\nHost: " + u.host +
                          "\\r\\nUser-Agent: PSPlay/3.0\\r\\nAccept: */*\\r\\nConnection: "
                          "close\\r\\n" + extra_headers;
        if (!payload.empty() || std::strcmp(method, "POST") == 0)
            req += "Content-Length: " + std::to_string(payload.size()) + "\\r\\n";
        req += "\\r\\n" + payload;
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
        }''')
if '#include <cstring>' not in t:
    t = t.replace('#include <cstdlib>', '#include <cstdlib>\n#include <cstring>', 1)
save('src/psplay/tls.hpp', t)
print('patch_v730_a_https_post: ok')

# --- difetto esistente: con intestazioni extra terminate da \r\n (come le passano tutti i
# chiamanti) la richiesta POST conteneva una riga vuota prima di Content-Length: per il server
# le intestazioni finivano li' (login Jellyfin/Emby e ping Kodi della v6.6 non funzionavano)
n = load('src/psplay/net.hpp')
n = rep(n, '''    const std::string req = "POST " + u.path + " HTTP/1.1\\r\\nHost: " + u.host +
                            "\\r\\nUser-Agent: PSPlay/3.0\\r\\n" + extra_headers +
                            "\\r\\nContent-Length: " + std::to_string(payload.size()) +
                            "\\r\\nConnection: close\\r\\n\\r\\n" + payload;''', '''    std::string hdrs = extra_headers; // v7.30: con o senza \\r\\n finale
    if (!hdrs.empty() && hdrs.compare(hdrs.size() < 2 ? 0 : hdrs.size() - 2, 2, "\\r\\n") != 0)
        hdrs += "\\r\\n";
    const std::string req = "POST " + u.path + " HTTP/1.1\\r\\nHost: " + u.host +
                            "\\r\\nUser-Agent: PSPlay/3.0\\r\\n" + hdrs +
                            "Content-Length: " + std::to_string(payload.size()) +
                            "\\r\\nConnection: close\\r\\n\\r\\n" + payload;''')
save('src/psplay/net.hpp', n)
t = load('src/psplay/tls.hpp')
t = rep(t, '''                          "close\\r\\n" + extra_headers;''', '''                          "close\\r\\n" + extra_headers;
        if (!extra_headers.empty() && (extra_headers.size() < 2 || extra_headers.compare(extra_headers.size() - 2, 2, "\\r\\n") != 0))
            req += "\\r\\n"; // v7.30: intestazioni con o senza \\r\\n finale''')
save('src/psplay/tls.hpp', t)
print('fix POST headers: ok')
