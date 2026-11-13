// v8.95: HTTPS for the web panel.
// - A local certificate authority (EC P-256, 20 years) is made once in /data/ps_play/config/https; the phone installs it
//   once (GET /ca.crt on the panel) and then trusts the panel.
// - The panel certificate is signed by that CA for the console's IP (subjectAltName IP, extendedKeyUsage serverAuth,
//   800 days - iPhones refuse more than 825); it is made again when the IP changes or it gets old, with the same CA.
// - A TLS proxy on port 2125 decrypts and passes each request to the plain panel on 127.0.0.1:2124, adding
//   "X-PSPlay-Peer: <client IP>" right after the request line so the PIN still applies (the panel trusts that header
//   only from 127.0.0.1). Handshakes are serialised (mbedtls is built without threading); data flows in parallel.
#pragma once
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace psplay::https
{
inline int rng(void *, unsigned char *b, std::size_t n)
{
    ::arc4random_buf(b, n);
    return 0;
}
inline bool read_text(const std::string &p, std::string &out)
{
    FILE *f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    char b[4096];
    std::size_t n;
    out.clear();
    while ((n = std::fread(b, 1, sizeof b, f)) > 0 && out.size() < (1u << 20)) out.append(b, n);
    std::fclose(f);
    return !out.empty();
}
inline bool write_bytes(const std::string &p, const void *d, std::size_t n)
{
    FILE *f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(d, 1, n, f) == n;
    return std::fclose(f) == 0 && ok;
}
inline std::string utc_stamp(std::time_t t)
{
    std::tm g{};
    gmtime_r(&t, &g);
    char b[16];
    std::strftime(b, sizeof b, "%Y%m%d%H%M%S", &g);
    return b;
}
inline bool new_key(mbedtls_pk_context &pk)
{
    return mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) == 0 &&
           mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), rng, nullptr) == 0;
}
// one certificate in PEM; ip != 0 makes a server certificate for that IPv4 address
inline bool make_cert(mbedtls_pk_context &subject_key, mbedtls_pk_context &issuer_key, const char *subject, const char *issuer,
                      bool ca, std::uint32_t ip, std::time_t from, std::time_t to, std::string &pem)
{
    mbedtls_x509write_cert c;
    mbedtls_x509write_crt_init(&c);
    mbedtls_mpi serial;
    mbedtls_mpi_init(&serial);
    unsigned char sb[16];
    rng(nullptr, sb, sizeof sb);
    sb[0] &= 0x7F; // positive
    bool ok = mbedtls_mpi_read_binary(&serial, sb, sizeof sb) == 0;
    mbedtls_x509write_crt_set_version(&c, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&c, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&c, &subject_key);
    mbedtls_x509write_crt_set_issuer_key(&c, &issuer_key);
    ok = ok && mbedtls_x509write_crt_set_subject_name(&c, subject) == 0 && mbedtls_x509write_crt_set_issuer_name(&c, issuer) == 0 &&
         mbedtls_x509write_crt_set_serial(&c, &serial) == 0 &&
         mbedtls_x509write_crt_set_validity(&c, utc_stamp(from).c_str(), utc_stamp(to).c_str()) == 0 &&
         mbedtls_x509write_crt_set_basic_constraints(&c, ca ? 1 : 0, ca ? 0 : -1) == 0 &&
         mbedtls_x509write_crt_set_key_usage(&c, ca ? (MBEDTLS_X509_KU_KEY_CERT_SIGN | MBEDTLS_X509_KU_CRL_SIGN) : MBEDTLS_X509_KU_DIGITAL_SIGNATURE) == 0 &&
         mbedtls_x509write_crt_set_subject_key_identifier(&c) == 0 && mbedtls_x509write_crt_set_authority_key_identifier(&c) == 0;
    if (ok && !ca)
    {
        const unsigned char san[] = {0x30, 0x06, 0x87, 0x04, static_cast<unsigned char>(ip >> 24), static_cast<unsigned char>(ip >> 16),
                                     static_cast<unsigned char>(ip >> 8), static_cast<unsigned char>(ip)};
        const unsigned char eku[] = {0x30, 0x0A, 0x06, 0x08, 0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01}; // serverAuth
        ok = mbedtls_x509write_crt_set_extension(&c, MBEDTLS_OID_SUBJECT_ALT_NAME, MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0, san, sizeof san) == 0 &&
             mbedtls_x509write_crt_set_extension(&c, MBEDTLS_OID_EXTENDED_KEY_USAGE, MBEDTLS_OID_SIZE(MBEDTLS_OID_EXTENDED_KEY_USAGE), 0, eku, sizeof eku) == 0;
    }
    unsigned char buf[4096];
    ok = ok && mbedtls_x509write_crt_pem(&c, buf, sizeof buf, rng, nullptr) == 0;
    if (ok) pem.assign(reinterpret_cast<char *>(buf));
    mbedtls_mpi_free(&serial);
    mbedtls_x509write_crt_free(&c);
    return ok;
}
inline std::string key_pem(mbedtls_pk_context &pk)
{
    unsigned char b[2048];
    return mbedtls_pk_write_key_pem(&pk, b, sizeof b) == 0 ? std::string(reinterpret_cast<char *>(b)) : std::string();
}
inline bool parse_key(mbedtls_pk_context &pk, const std::string &pem)
{
    return mbedtls_pk_parse_key(&pk, reinterpret_cast<const unsigned char *>(pem.c_str()), pem.size() + 1, nullptr, 0) == 0;
}
// the CA (once) and the panel certificate for ip_text (again when the IP changes or after 700 days); msg says what happened
inline bool ensure_certs(const std::string &dir, const std::string &ip_text, std::string &msg)
{
    in_addr a{};
    if (::inet_pton(AF_INET, ip_text.c_str(), &a) != 1) { msg = "no IPv4 address"; return false; }
    const std::uint32_t ip = ntohl(a.s_addr);
    ::mkdir(dir.c_str(), 0700);
    const std::time_t now = std::time(nullptr);
    std::string ca_key, ca_crt;
    mbedtls_pk_context cak;
    mbedtls_pk_init(&cak);
    bool ok = true;
    if (!read_text(dir + "/ca.key", ca_key) || !read_text(dir + "/ca.crt", ca_crt) || !parse_key(cak, ca_key))
    {
        mbedtls_pk_free(&cak);
        mbedtls_pk_init(&cak);
        ok = new_key(cak) && make_cert(cak, cak, "CN=PS Play local CA,O=PS Play", "CN=PS Play local CA,O=PS Play", true, 0,
                                       now - 86400, now + 20L * 365 * 86400, ca_crt);
        ca_key = ok ? key_pem(cak) : std::string();
        ok = ok && !ca_key.empty() && write_bytes(dir + "/ca.key", ca_key.data(), ca_key.size()) && write_bytes(dir + "/ca.crt", ca_crt.data(), ca_crt.size());
        if (ok)
        {
            mbedtls_x509_crt t;
            mbedtls_x509_crt_init(&t);
            ok = mbedtls_x509_crt_parse(&t, reinterpret_cast<const unsigned char *>(ca_crt.c_str()), ca_crt.size() + 1) == 0 &&
                 write_bytes(dir + "/ca.der", t.raw.p, t.raw.len); // the file phones install
            mbedtls_x509_crt_free(&t);
            ::remove((dir + "/srv.info").c_str()); // a new CA needs a new panel certificate
        }
        msg = ok ? "new local CA" : "could not make the local CA";
    }
    std::string info, srv;
    long made = 0;
    char old_ip[64] = {0};
    if (read_text(dir + "/srv.info", info)) std::sscanf(info.c_str(), "%63s %ld", old_ip, &made);
    if (ok && (ip_text != old_ip || now - made > 700L * 86400 || !read_text(dir + "/srv.crt", srv)))
    {
        mbedtls_pk_context sk;
        mbedtls_pk_init(&sk);
        const std::string subj = "CN=PS Play " + ip_text + ",O=PS Play";
        ok = new_key(sk) && make_cert(sk, cak, subj.c_str(), "CN=PS Play local CA,O=PS Play", false, ip, now - 86400, now + 800L * 86400, srv);
        const std::string sk_pem = ok ? key_pem(sk) : std::string();
        ok = ok && !sk_pem.empty() && write_bytes(dir + "/srv.key", sk_pem.data(), sk_pem.size()) && write_bytes(dir + "/srv.crt", srv.data(), srv.size());
        const std::string ni = ip_text + " " + std::to_string(static_cast<long>(now)) + "\n";
        ok = ok && write_bytes(dir + "/srv.info", ni.data(), ni.size());
        mbedtls_pk_free(&sk);
        msg += std::string(msg.empty() ? "" : ", ") + (ok ? "panel certificate for " + ip_text : "could not make the panel certificate");
    }
    mbedtls_pk_free(&cak);
    return ok;
}

class Proxy
{
  public:
    // starts the TLS proxy on port (to the panel on backend_port); false + msg when it cannot
    bool start(const std::string &dir, const std::string &ip_text, int port, int backend_port, std::string &msg)
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (listen_fd_ >= 0) { msg = "already on"; return true; }
        if (!ensure_certs(dir, ip_text, msg)) return false;
        std::string crt, key, ca;
        if (!read_text(dir + "/srv.crt", crt) || !read_text(dir + "/srv.key", key) || !read_text(dir + "/ca.crt", ca)) { msg = "certificate files missing"; return false; }
        if (tls_ready_ && active_.load() == 0) free_tls(); // new certificates; with connections still open the old setup stays
        if (!tls_ready_)
        {
            mbedtls_x509_crt_init(&chain_);
            mbedtls_pk_init(&key_);
            mbedtls_ssl_config_init(&conf_);
            tls_ready_ = true;
            const std::string both = crt + ca; // the panel certificate, then the CA
            if (mbedtls_x509_crt_parse(&chain_, reinterpret_cast<const unsigned char *>(both.c_str()), both.size() + 1) != 0 || !parse_key(key_, key) ||
                mbedtls_ssl_config_defaults(&conf_, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
                mbedtls_ssl_conf_own_cert(&conf_, &chain_, &key_) != 0)
            {
                msg = "TLS setup failed";
                free_tls();
                return false;
            }
        }
        mbedtls_ssl_conf_rng(&conf_, rng, nullptr);
        mbedtls_ssl_conf_min_version(&conf_, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3); // TLS 1.2
        const int s = ::socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port = htons(static_cast<std::uint16_t>(port));
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        if (s < 0 || ::bind(s, reinterpret_cast<sockaddr *>(&sa), sizeof sa) != 0 || ::listen(s, 16) != 0)
        {
            if (s >= 0) ::close(s);
            msg = "port " + std::to_string(port) + " busy";
            free_tls();
            return false;
        }
        listen_fd_ = s;
        backend_port_ = backend_port;
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 256 * 1024);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&t, &at, &Proxy::accept_main, this) != 0) { ::close(s); listen_fd_ = -1; msg = "no thread"; pthread_attr_destroy(&at); return false; }
        pthread_attr_destroy(&at);
        return true;
    }
    // stops accepting; open connections finish on their own (the TLS objects stay until the next start)
    void stop()
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (listen_fd_ >= 0) { ::shutdown(listen_fd_, SHUT_RDWR); ::close(listen_fd_); listen_fd_ = -1; }
    }
    bool running() const { return listen_fd_ >= 0; }
    int active() const { return active_.load(); }

  private:
    struct Conn { Proxy *self; int fd; std::uint32_t peer; };
    static int bio_send(void *ctx, const unsigned char *b, std::size_t n)
    {
        const ssize_t r = ::send(*static_cast<int *>(ctx), b, n, MSG_NOSIGNAL);
        if (r >= 0) return static_cast<int>(r);
        return errno == EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    }
    static int bio_recv(void *ctx, unsigned char *b, std::size_t n)
    {
        const ssize_t r = ::recv(*static_cast<int *>(ctx), b, n, 0);
        if (r > 0) return static_cast<int>(r);
        if (r == 0) return MBEDTLS_ERR_SSL_CONN_EOF;
        return errno == EINTR ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
    }
    static bool send_all(int fd, const char *d, std::size_t n)
    {
        while (n)
        {
            const ssize_t r = ::send(fd, d, n, MSG_NOSIGNAL);
            if (r <= 0) { if (r < 0 && errno == EINTR) continue; return false; }
            d += r;
            n -= static_cast<std::size_t>(r);
        }
        return true;
    }
    static bool ssl_write_all(mbedtls_ssl_context &ssl, const unsigned char *d, std::size_t n)
    {
        while (n)
        {
            const int r = mbedtls_ssl_write(&ssl, d, n);
            if (r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_WANT_READ) continue;
            if (r <= 0) return false;
            d += r;
            n -= static_cast<std::size_t>(r);
        }
        return true;
    }
    static void *accept_main(void *arg)
    {
        Proxy *self = static_cast<Proxy *>(arg);
        for (;;)
        {
            const int lfd = self->listen_fd_;
            if (lfd < 0) break;
            sockaddr_in ca{};
            socklen_t cl = sizeof ca;
            const int fd = ::accept(lfd, reinterpret_cast<sockaddr *>(&ca), &cl);
            if (fd < 0) { if (errno == EINTR || errno == ECONNABORTED) continue; break; }
            if (self->active_.load() >= 8) { ::close(fd); continue; }
            auto *c = new Conn{self, fd, ntohl(ca.sin_addr.s_addr)};
            pthread_t t;
            pthread_attr_t at;
            pthread_attr_init(&at);
            pthread_attr_setstacksize(&at, 512 * 1024); // the handshake needs room
            pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
            self->active_.fetch_add(1);
            if (pthread_create(&t, &at, &Proxy::conn_main, c) != 0) { self->active_.fetch_sub(1); ::close(fd); delete c; }
            pthread_attr_destroy(&at);
        }
        return nullptr;
    }
    static void *conn_main(void *arg)
    {
        Conn *c = static_cast<Conn *>(arg);
        c->self->serve(c->fd, c->peer);
        ::close(c->fd);
        c->self->active_.fetch_sub(1);
        delete c;
        return nullptr;
    }
    void serve(int fd, std::uint32_t peer)
    {
        timeval tv{15, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        mbedtls_ssl_context ssl;
        mbedtls_ssl_init(&ssl);
        int be = -1;
        bool ok;
        {
            std::lock_guard<std::mutex> hs(handshake_mx_); // mbedtls without threading: one handshake at a time
            ok = mbedtls_ssl_setup(&ssl, &conf_) == 0;
            if (ok) mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, nullptr);
            int r = ok ? mbedtls_ssl_handshake(&ssl) : -1;
            while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) r = mbedtls_ssl_handshake(&ssl);
            ok = ok && r == 0;
        }
        std::string head;
        unsigned char buf[16384];
        while (ok && head.find("\r\n\r\n") == std::string::npos) // the request head, to add the client address
        {
            const int r = mbedtls_ssl_read(&ssl, buf, sizeof buf);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0 || head.size() > 65536) { ok = false; break; }
            head.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(r));
        }
        if (ok)
        {
            be = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_port = htons(static_cast<std::uint16_t>(backend_port_));
            sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            ok = be >= 0 && ::connect(be, reinterpret_cast<sockaddr *>(&sa), sizeof sa) == 0;
        }
        if (ok)
        {
            const std::size_t eol = head.find("\r\n");
            char ph[64];
            std::snprintf(ph, sizeof ph, "\r\nX-PSPlay-Peer: %u.%u.%u.%u", peer >> 24, (peer >> 16) & 255, (peer >> 8) & 255, peer & 255);
            const std::string out = head.substr(0, eol) + ph + head.substr(eol);
            ok = send_all(be, out.data(), out.size());
        }
        bool client_open = true;
        while (ok) // both ways until the panel closes (it answers one request per connection)
        {
            pollfd p[2];
            int n = 0, ic = -1;
            if (client_open) { p[n] = pollfd{fd, POLLIN, 0}; ic = n++; }
            p[n] = pollfd{be, POLLIN, 0};
            const int ib = n++;
            const bool pending = client_open && mbedtls_ssl_get_bytes_avail(&ssl) > 0; // decrypted bytes already waiting
            if (!pending && ::poll(p, static_cast<nfds_t>(n), 60000) <= 0) break;
            if (ic >= 0 && (pending || (p[ic].revents & (POLLIN | POLLHUP | POLLERR))))
            {
                const int r = mbedtls_ssl_read(&ssl, buf, sizeof buf);
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r <= 0) { client_open = false; ::shutdown(be, SHUT_WR); continue; }
                if (!send_all(be, reinterpret_cast<char *>(buf), static_cast<std::size_t>(r))) break;
            }
            if (!pending && (p[ib].revents & (POLLIN | POLLHUP | POLLERR)))
            {
                const ssize_t r = ::recv(be, buf, sizeof buf, 0);
                if (r <= 0) break; // the panel finished
                if (!ssl_write_all(ssl, buf, static_cast<std::size_t>(r))) break;
            }
        }
        if (be >= 0) ::close(be);
        mbedtls_ssl_close_notify(&ssl);
        mbedtls_ssl_free(&ssl);
    }
    void free_tls()
    {
        if (!tls_ready_ || active_.load() > 0) return; // never free what a connection still uses
        mbedtls_ssl_config_free(&conf_);
        mbedtls_pk_free(&key_);
        mbedtls_x509_crt_free(&chain_);
        tls_ready_ = false;
    }
    std::mutex mx_, handshake_mx_;
    std::atomic<int> active_{0};
    volatile int listen_fd_ = -1;
    int backend_port_ = 2124;
    bool tls_ready_ = false;
    mbedtls_ssl_config conf_{};
    mbedtls_x509_crt chain_{};
    mbedtls_pk_context key_{};
};
} // namespace psplay::https
