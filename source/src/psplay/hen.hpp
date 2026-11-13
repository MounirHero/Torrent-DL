// Jailbreak via broker etaHEN/OnionHEN (come PS5SX2): il daemon HEN osserva
// /download0/etahen_jailbreak; l'app pubblica {"PID":pid} in modo atomico
// (tmp + rename), il daemon consuma il file e jailbrekka il processo
// (uid 0, authid/caps piene, fuga dal sandbox -> /data accessibile).
// Funziona senza payload_args kernel, basta etaHEN o OnionHEN attivi.
#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

extern "C" const char *ppapp_install_dir(void); // b47: app_paths.c

namespace psplay
{

// Percorsi osservati dal daemon (OnionHEN watcha entrambi i nomi)
inline constexpr char kHenRequest[] = "/download0/etahen_jailbreak";
inline constexpr char kHenRequestTmp[] = "/download0/etahen_jailbreak.tmp";

// true se il processo e' gia' root (HEN gia' attivo su di noi)
inline bool hen_already_root()
{
    return ::geteuid() == 0 && ::access("/data", R_OK) == 0;
}

// Via IPC "Legacy CMD Server" di etaHEN (porta 9028, HijackerCommand):
// metodo non-whitelist documentato da etaHEN; richiede l'opzione
// "Legacy CMD server" attiva nelle impostazioni etaHEN.
struct HijackerCommand
{
    int magic;
    int cmd;
    int pid;
    int ret;
    char msg1[0x500];
    char msg2[0x500];
};

inline bool hen_jailbreak_ipc()
{
    if (hen_already_root())
        return true;
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    sockaddr_in addr{};
#ifdef __PROSPERO__
    addr.sin_len = sizeof(addr);
#endif
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9028);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    // timeout breve: se il CMD server non e' attivo si fallisce subito
    timeval tv{1, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
    {
        ::close(fd);
        return false;
    }
    HijackerCommand hc{};
    hc.magic = static_cast<int>(0xDEADBEEF);
    hc.cmd = 5; // JAILBREAK_CMD
    hc.pid = static_cast<int>(::getpid());
    hc.ret = -1337;
    bool ok = ::send(fd, &hc, sizeof(hc), MSG_NOSIGNAL) == static_cast<ssize_t>(sizeof(hc));
    if (ok)
    {
        HijackerCommand rsp{};
        ssize_t got = 0;
        auto *p = reinterpret_cast<char *>(&rsp);
        while (got < static_cast<ssize_t>(sizeof(rsp)))
        {
            const ssize_t r = ::recv(fd, p + got, sizeof(rsp) - got, MSG_NOSIGNAL);
            if (r <= 0)
                break;
            got += r;
        }
        ok = got == static_cast<ssize_t>(sizeof(rsp)) &&
             (rsp.ret == 0 || rsp.ret == -1337);
    }
    ::close(fd);
    if (!ok)
        return false;
    // piccola grazia: il daemon applica i privilegi in modo asincrono
    for (int i = 0; i < 120; ++i)
    {
        ::usleep(16667);
        if (hen_already_root())
            return true;
    }
    return ::access("/data", R_OK) == 0;
}

// Richiesta di jailbreak al daemon HEN. Attesa massima ~8s.
// Ritorna true solo se i privilegi root sono stati effettivamente osservati.
inline constexpr char kHelperRequest[] = "/download0/psplay_jailbreak";
inline constexpr char kHelperRequestTmp[] = "/download0/psplay_jailbreak.tmp";
inline bool helper_jailbreak() {
  if (hen_already_root()) return true;
  int pid = getpid();
  char body[64]; int n = snprintf(body, sizeof(body), "{\"PID\":%d}", pid);
  int fd = open(kHelperRequestTmp, O_WRONLY|O_CREAT|O_TRUNC, 0666);
  if (fd < 0) return false;
  write(fd, body, n); fchmod(fd, 0666); fsync(fd); close(fd);
  if (rename(kHelperRequestTmp, kHelperRequest) != 0) { unlink(kHelperRequestTmp); return false; }
  for (int i = 0; i < 180; ++i) { // ~3s: l'helper (scan ogni 1s) consuma subito
    if (access(kHelperRequest, F_OK) != 0) break;
    struct timespec ts{0, 16667000}; nanosleep(&ts, nullptr);
  }
  for (int i = 0; i < 150; ++i) {
    if (hen_already_root()) { unlink(kHelperRequest); return true; }
    struct timespec ts{0, 16667000}; nanosleep(&ts, nullptr);
  }
  unlink(kHelperRequest);
  return hen_already_root();
}

// v5.5: jailbreak SENZA etaHEN. Su un sistema gia' jailbroken (kstuff) gira
// quasi sempre ps5-payload elfldr (porta 9021, nc PS5 9021 < payload.elf):
// gli inviamo il PSPlay-Helper.elf contenuto nel PKG (/app0/helper), lui lo
// esegue con kernel RW e l'helper ci jailbrekka via broker file.
// Ritorna true solo se l'invio e' riuscito (poi serve helper_jailbreak()).
// b47: the GUARD for PS Play and the apps its forge makes (each carries the same PSPlay-Helper.elf): the request to a
// helper that already runs is tried first by the callers (helper_jailbreak), so a second copy is sent only when none
// answers; while one app sends it, 127.0.0.1:2199 is held (a port is a lock every app can take, even in the sandbox):
// a second app that finds it taken does not send its copy and just asks the one being started.
inline int &helper_lock_fd() { static int fd = -1; return fd; }
inline bool helper_lock()
{
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return true;   // no socket: no lock, behave as before
    int one = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
#ifdef __PROSPERO__
    a.sin_len = sizeof(a);
#endif
    a.sin_family = AF_INET;
    a.sin_port = htons(2199);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0 || ::listen(s, 1) != 0) { ::close(s); return false; }
    helper_lock_fd() = s;   // released by helper_unlock once the helper answered (or at exit)
    return true;
}
inline void helper_unlock() { if (helper_lock_fd() >= 0) { ::close(helper_lock_fd()); helper_lock_fd() = -1; } }
inline std::string &helper_sent_path() { static std::string p; return p; }   // the ELF this app sent (for helper.json)
inline bool helper_selflaunch()
{
    static bool tried = false;
    if (tried)
        return false;
    tried = true;
    if (!helper_lock())
    {   // another PS Play app is starting the helper right now: ask that one (the callers' helper_jailbreak)
        for (int i = 0; i < 30; ++i) { struct timespec ts{0, 100000000}; nanosleep(&ts, nullptr); }
        return true;
    }
    int ef = -1;
    std::string idir = ppapp_install_dir() ? ppapp_install_dir() : "";
    for (const std::string &p : {std::string("/app0/helper/PSPlay-Helper.elf"), idir.empty() ? std::string() : idir + "/helper/PSPlay-Helper.elf",
                                 std::string("helper/PSPlay-Helper.elf")})
    {
        if (p.empty()) continue;
        ef = ::open(p.c_str(), O_RDONLY);
        if (ef >= 0) { helper_sent_path() = p; break; }
    }
    if (ef < 0)
    {
        helper_unlock();
        return false;
    }
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        ::close(ef);
        return false;
    }
    sockaddr_in addr{};
#ifdef __PROSPERO__
    addr.sin_len = sizeof(addr);
#endif
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9021);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
    {
        ::close(fd);
        ::close(ef);
        return false;
    }
    char buf[16384];
    ssize_t r;
    bool ok = true;
    while ((r = ::read(ef, buf, sizeof(buf))) > 0)
    {
        const char *p = buf;
        ssize_t left = r;
        while (left > 0)
        {
            const ssize_t w = ::send(fd, p, static_cast<std::size_t>(left), MSG_NOSIGNAL);
            if (w <= 0)
            {
                ok = false;
                break;
            }
            p += w;
            left -= w;
        }
        if (!ok)
            break;
    }
    ::shutdown(fd, SHUT_WR); // EOF: elfldr esegue il payload
    ::close(fd);
    ::close(ef);
    if (!ok)
        return false;
    ::sleep(1); // tempo all'helper di partire e mettersi in ascolto
    return true;
}

inline bool hen_jailbreak()
{
    if (hen_already_root())
        return true;
    const pid_t pid = ::getpid();
    if (pid <= 1)
        return false;
    char req[40];
    const int req_len = std::snprintf(req, sizeof(req), "{\"PID\":%d}\n",
                                      static_cast<int>(pid));
    ::unlink(kHenRequest);
    ::unlink(kHenRequestTmp);
    const int fd = ::open(kHenRequestTmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0)
        return false;
    ::fchmod(fd, 0666);
    int off = 0;
    while (off < req_len)
    {
        const ssize_t w = ::write(fd, req + off, static_cast<std::size_t>(req_len - off));
        if (w <= 0)
        {
            ::close(fd);
            ::unlink(kHenRequestTmp);
            return false;
        }
        off += static_cast<int>(w);
    }
    ::fsync(fd);
    ::close(fd);
    if (::rename(kHenRequestTmp, kHenRequest) != 0)
    {
        ::unlink(kHenRequestTmp);
        return false;
    }
    // il daemon rimuove il file PRIMA di finire il jailbreak: dopo la
    // scomparsa serve un piccolo periodo di grazia prima di vedere uid 0
    bool consumed = false;
    for (int i = 0; i < 360 && !consumed; ++i) // ~6s
    {
        ::usleep(16667);
        consumed = ::access(kHenRequest, F_OK) != 0;
    }
    if (!consumed)
        return false; // nessun daemon HEN in ascolto
    for (int i = 0; i < 240; ++i) // ~4s di grazia
    {
        ::usleep(16667);
        if (hen_already_root())
            return true;
    }
    return ::access("/data", R_OK) == 0;
}

} // namespace psplay
