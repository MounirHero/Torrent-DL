# v7.8 - logger: paths.hpp (crumb + refresh_data_root), log.hpp (compat), net.hpp, tls.hpp
import io
R='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/'
def patch(fn, pairs):
    p=R+fn; s=io.open(p,encoding='utf-8').read()
    for old,new in pairs:
        assert s.count(old)==1, (fn, old[:60], s.count(old))
        s=s.replace(old,new)
    io.open(p,'w',encoding='utf-8').write(s); print('ok',fn)

# ---------------- paths.hpp
patch('paths.hpp', [
('#include <cstdio>\n#include <string>\n', '#include "psplay/plog.hpp"\n\n#include <cstdio>\n#include <string>\n'),
('''        g_crumb[i] = s[i];
    g_crumb[i] = 0;
}''','''        g_crumb[i] = s[i];
    g_crumb[i] = 0;
    psplay::log::crumb(s); // v7.8: storico degli ultimi 64 nel crash log
}'''),
('''    ::mkdir(r.c_str(), 0755);
    for (const char *sub : {"downloads", "roms", "payloads", "cheats", "saves", "iptv"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
    for (const char *sub : {"roms/ps1", "roms/ps2", "roms/ps3", "roms/retro"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
}''','''    ::mkdir(r.c_str(), 0755);
    for (const char *sub : {"downloads", "roms", "payloads", "cheats", "saves", "iptv", "logs"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
    for (const char *sub : {"roms/ps1", "roms/ps2", "roms/ps3", "roms/retro"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
}

// v7.8: REGRESSIONE v7.7 corretta. Se il jailbreak riesce in background dopo
// l'avvio, la root restava /download0/ps_play per tutta la sessione: shop,
// IPTV, ROM, payload e cataloghi non vedevano i file veri in /data/ps_play.
// Da chiamare SOLO dal main thread. Ritorna true se la root e' cambiata.
inline bool refresh_data_root()
{
    std::string &r = data_root_store();
    if (r == "/data/ps_play")
        return false;
    ::mkdir("/data/ps_play", 0755);
    FILE *t = std::fopen("/data/ps_play/.wtest", "wb");
    if (!t)
        return false;
    std::fclose(t);
    ::remove("/data/ps_play/.wtest");
    const std::string old = r;
    r.clear();
    init_data_root(); // ora sceglie /data/ps_play e crea le sottocartelle
    if (r != "/data/ps_play")
    {
        r = old;
        return false;
    }
    return true;
}'''),
])

# ---------------- log.hpp: compatibilita' con le chiamate esistenti
io.open(R+'log.hpp','w',encoding='utf-8').write('''// PS Play - compatibilita': psplay::plog(tag, msg) -> sistema di log v7.8 (plog.hpp).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/plog.hpp"

#include <cstring>
#include <string>

namespace psplay
{

// Le vecchie chiamate non avevano livello: un messaggio che parla di errore
// viene promosso a warning cosi' finisce anche in errors.log.
inline log::Level plog_guess_level(const std::string &msg)
{
    static const char *const kBad[] = {"fallit", "errore", "error", "fail", "crash",
                                       "impossibile", "timeout", "rifiut", "non trovat"};
    std::string low = msg;
    for (char &c : low)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + 32);
    for (const char *k : kBad)
        if (low.find(k) != std::string::npos)
            return log::Level::warn;
    return log::Level::info;
}

inline void plog(const char *comp, const std::string &msg)
{
    log::write(plog_guess_level(msg), comp, "", "", 0, msg);
}

} // namespace psplay
''')
print('ok log.hpp')

# ---------------- net.hpp
patch('net.hpp', [
('#include <unistd.h>\n\nnamespace psplay\n{\n',
'''#include <unistd.h>

#include "psplay/plog.hpp"

namespace psplay
{

// ---- v7.8: diagnostica di rete ----
// Ultimo errore di rete del thread corrente ("dns: ...", "connect: ...", "tls: ...").
inline thread_local char g_net_err[160] = "";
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
                              "%s %s -> FALLITA [%s] dopo %llu ms", method, u.c_str(),
                              g_net_err[0] ? g_net_err : "risposta non valida",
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
'''),
# spawn_worker con nome + trampolino
('''inline bool spawn_worker(void *(*fn)(void *), void *arg)
{
    pthread_attr_t a;
    ::pthread_attr_init(&a);
    ::pthread_attr_setstacksize(&a, 1 << 20);
    pthread_t th;
    const bool ok = ::pthread_create(&th, &a, fn, arg) == 0;
    if (ok)
        ::pthread_detach(th);
    ::pthread_attr_destroy(&a);
    return ok;
}''','''struct WorkerBoot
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
}'''),
# tcp_connect: motivi di errore
('''    if (::getaddrinfo(host.c_str(), port_str, &hints, &res) != 0 || !res)
        return -1;
    const int fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0)
    {
        ::freeaddrinfo(res);
        return -1;
    }''','''    const int gai = ::getaddrinfo(host.c_str(), port_str, &hints, &res);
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
    }'''),
('''    bool ok = ::connect(fd, res->ai_addr, res->ai_addrlen) == 0;
    if (!ok && errno == EINPROGRESS)
    {
        pollfd pfd{fd, POLLOUT, 0};
        if (::poll(&pfd, 1, timeout_sec * 1000) > 0)
        {
            int err = 0;
            socklen_t len = sizeof(err);
            ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            ok = err == 0;
        }
    }''','''    bool ok = ::connect(fd, res->ai_addr, res->ai_addrlen) == 0;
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
    }'''),
# rinomina implementazioni
('''inline int http_post(const std::string &url, const std::string &extra_headers,
                     const std::string &payload, std::string &body, int max_bytes)
{''','''inline int http_post_impl(const std::string &url, const std::string &extra_headers,
                          const std::string &payload, std::string &body, int max_bytes)
{'''),
('''inline int http_get(const std::string &url, std::string &body, int max_bytes = 1 << 20,
                    std::string *final_url = nullptr)
{''','''inline int http_get_impl(const std::string &url, std::string &body, int max_bytes,
                         std::string *final_url)
{'''),
('''inline int http_post(const std::string &url, const std::string &content_type,
                     const std::string &payload, std::string &body,
                     const std::string &extra_headers = "", int max_bytes = 1 << 20)
{''','''inline int http_post_impl(const std::string &url, const std::string &content_type,
                          const std::string &payload, std::string &body,
                          const std::string &extra_headers, int max_bytes, int /*tag*/)
{'''),
# wrapper loggati prima di tcp_send_file
('''// Invia un file via TCP pura (es. payload a un listener PS5 su 9020/9021).''',
'''// ---- v7.8: wrapper loggati (stessa firma di prima: nessun chiamante cambia) ----
inline int http_get(const std::string &url, std::string &body, int max_bytes = 1 << 20,
                    std::string *final_url = nullptr)
{
    g_net_err[0] = 0;
    const std::uint64_t t0 = ::psplay::log::now_ms();
    ::psplay::log::set_ctx(::psplay::log::Ctx::net, "GET " + redact_url(url));
    const int st = http_get_impl(url, body, max_bytes, final_url);
    net_log("GET", url, st, body.size(), ::psplay::log::now_ms() - t0, &body);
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

// Invia un file via TCP pura (es. payload a un listener PS5 su 9020/9021).'''),
])

# ---------------- tls.hpp
patch('tls.hpp', [
('''    static pthread_mutex_t kTlsMu = PTHREAD_MUTEX_INITIALIZER;
    ::pthread_mutex_lock(&kTlsMu);''','''    static pthread_mutex_t kTlsMu = PTHREAD_MUTEX_INITIALIZER;
    const std::uint64_t tw = ::psplay::log::now_ms();
    ::pthread_mutex_lock(&kTlsMu);
    if (::psplay::log::now_ms() - tw > 500)
        PPL_W("tls", "attesa lock TLS %llu ms per %s (un'altra sessione HTTPS lo tiene: "
                     "vedi download lunghi)",
              static_cast<unsigned long long>(::psplay::log::now_ms() - tw), u.host.c_str());'''),
('''    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
''','''    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    int tls_stage = 0; // 1 seed, 2 config, 3 setup, 4 handshake, 5 write
    int tls_rc = 0;
'''),
('''        if (mbedtls_ctr_drbg_seed(&drbg, tls_detail::entropy_arc4, nullptr, nullptr, 0) != 0)
            break;
        if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0)
            break;
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        if (mbedtls_ssl_setup(&ssl, &conf) != 0)
            break;''','''        tls_stage = 1;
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
            break;'''),
('''        int rc;
        psplay::crumb(std::string("https:handshake:") + u.host);''','''        int rc;
        tls_stage = 4;
        psplay::crumb(std::string("https:handshake:") + u.host);'''),
('''        if (rc != 0)
            break;

        std::string req = "GET " + u.path +''','''        if (rc != 0)
        {
            tls_rc = rc;
            break;
        }
        tls_stage = 5;

        std::string req = "GET " + u.path +'''),
('''        if (rc <= 0)
            break;

        unsigned char buf[16384];''','''        if (rc <= 0)
        {
            tls_rc = rc;
            break;
        }

        unsigned char buf[16384];'''),
('''    ::close(fd);
    if (ret != 0)
        return -1;
''','''    ::close(fd);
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
'''),
])
