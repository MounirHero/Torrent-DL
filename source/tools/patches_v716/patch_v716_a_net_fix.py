# v7.16: correzioni di rete dai log della console (v7.15)
#  1. BLOCCO: bio_recv/bio_send del TLS nativo trasformavano chiusura della connessione
#     (recv = 0) ed errori (-1) in WANT_READ/WANT_WRITE: mbedtls riprovava all'infinito al
#     100% della CPU -> l'app si impallava al primo fetch HTTPS. Riprodotto sul PC con un
#     server TLS locale: http_get restava fermo per sempre in mbedtls_ssl_read -> recv.
#     Ora: EOF = fine connessione, timeout (SO_RCVTIMEO) = errore, solo EINTR riprova.
#  2. breadcrumb per fase (dns, connect) in tcp_connect: se un crash di rete resta,
#     crash.log dice in quale fase avviene
# (la causa dei crash, getaddrinfo del modulo WebKit, e' sistemata in ppcore_shims.c)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('src/psplay/tls.hpp', [
('''#include <mbedtls/ssl.h>''', '''#include <mbedtls/ssl.h>
#include "mbedtls/net_sockets.h" // v7.16: MBEDTLS_ERR_NET_*'''),
('''    const ssize_t n = ::send(fd, buf, len, MSG_NOSIGNAL);
    if (n <= 0)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    return static_cast<int>(n);''',
 '''    const ssize_t n = ::send(fd, buf, len, MSG_NOSIGNAL);
    if (n > 0)
        return static_cast<int>(n);
    // v7.16: prima ogni errore diventava WANT_WRITE -> ciclo infinito
    if (n < 0 && errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_NET_SEND_FAILED; // anche il timeout SO_SNDTIMEO (EAGAIN)'''),
('''    const ssize_t n = ::recv(fd, buf, len, 0);
    if (n <= 0)
        return MBEDTLS_ERR_SSL_WANT_READ;
    return static_cast<int>(n);''',
 '''    const ssize_t n = ::recv(fd, buf, len, 0);
    if (n > 0)
        return static_cast<int>(n);
    // v7.16: prima chiusura (0) ed errori (-1) diventavano WANT_READ: mbedtls riprovava
    // all'infinito al 100% della CPU e l'app si impallava al primo fetch
    if (n == 0)
        return MBEDTLS_ERR_SSL_CONN_EOF;
    if (errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_NET_RECV_FAILED; // anche il timeout SO_RCVTIMEO (EAGAIN)'''),
])

rep_file('src/psplay/net.hpp', [
('''#include <cerrno>
''', '''#include <cerrno>
#include "psplay/paths.hpp" // v7.16: crumb() per le fasi di rete
'''),
('''    std::snprintf(port_str, sizeof(port_str), "%d", port);
    const int gai = ::getaddrinfo(host.c_str(), port_str, &hints, &res);''',
 '''    std::snprintf(port_str, sizeof(port_str), "%d", port);
    psplay::crumb("dns:" + host); // v7.16: fase nel crash log
    const int gai = ::getaddrinfo(host.c_str(), port_str, &hints, &res);
    psplay::crumb("connect:" + host);'''),
])
print('patch_v716_a_net_fix: ok')
