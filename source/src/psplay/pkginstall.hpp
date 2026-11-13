// PS Play 3.0 - Installazione PKG: etaHEN DPI (:9090) + sceAppInstUtil locale.
// Portato dall'ELF originale (psplay_pkg_install.inc, v101.122+).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <arpa/inet.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mutex>
namespace psplay
{

namespace pkg_detail
{

extern "C" int32_t sceKernelLoadStartModule(const char *name, size_t argc,
                                            const void *argv, uint32_t flags, void *pOpt,
                                            int *pRes);
extern "C" int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);

typedef int (*AppInstInit_t)(void);
typedef int (*AppInstInstall_t)(const char *pkg_path, int flag);

inline AppInstInit_t g_init = nullptr;
inline AppInstInstall_t g_install = nullptr;
inline int32_t g_module = -1;
inline int g_ready = 0;   // Initialize una sola volta per processo
inline int g_last_err = 0;
inline int g_last_stage = 0; // 1 modulo, 2 dlsym, 3 init
inline int g_inited = 0;      // v8.87: Initialize done (shared with app_exists)
inline std::mutex g_init_mx;  // v8.87: the installer runs on a worker thread

inline int dpi_wait_connected(int sock, int timeout_ms)
{
    fd_set wfds;
    timeval tv {};
    FD_ZERO(&wfds);
    FD_SET(sock, &wfds);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    if (::select(sock + 1, nullptr, &wfds, nullptr, &tv) <= 0)
        return -1;
    int err = 0;
    socklen_t len = sizeof(err);
    if (::getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &len) < 0)
        return -1;
    return err ? -1 : 0;
}

// etaHEN Direct PKG Installer: accetta percorsi locali della console.
inline int dpi_send(const char *pkg_path)
{
    const int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return -1;
    timeval tv {};
    tv.tv_sec = 5;
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9090);
    addr.sin_addr.s_addr = ::inet_addr("127.0.0.1");
    const int flags = ::fcntl(sock, F_GETFL, 0);
    ::fcntl(sock, F_SETFL, (flags >= 0 ? flags : 0) | O_NONBLOCK);
    if (::connect(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
    {
        if (errno != EINPROGRESS || dpi_wait_connected(sock, 2000) != 0)
        {
            ::close(sock);
            return -1;
        }
    }
    if (flags >= 0)
        ::fcntl(sock, F_SETFL, flags);
    std::string esc;
    for (const char *p = pkg_path; *p && esc.size() < 1000; ++p)
    {
        if (*p == '"' || *p == '\\')
            esc += '\\';
        esc += *p;
    }
    const std::string json = "{\"url\":\"" + esc + "\"}\r\n";
    if (::send(sock, json.data(), json.size(), 0) < 0)
    {
        ::close(sock);
        return -1;
    }
    char response[256];
    const int len = static_cast<int>(::recv(sock, response, sizeof(response) - 1, 0));
    ::close(sock);
    if (len > 0)
    {
        response[len] = 0;
        if (std::strstr(response, "\"res\":\"0\"") || std::strstr(response, "\"res\":0"))
            return 0;
    }
    return -1;
}

inline int install_local(const char *pkg_path)
{
    if (!g_ready)
    {
        if (g_module < 0)
        {
            const int32_t h = sceKernelLoadStartModule(
                "/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
            if (h < 0)
            {
                g_last_stage = 1;
                g_last_err = h;
                return -1;
            }
            g_module = h;
        }
        if (!g_init || !g_install)
        {
            sceKernelDlsym(g_module, "sceAppInstUtilInitialize",
                           reinterpret_cast<void **>(&g_init));
            sceKernelDlsym(g_module, "sceAppInstUtilAppInstallPkg",
                           reinterpret_cast<void **>(&g_install));
            if (!g_init || !g_install)
            {
                g_last_stage = 2;
                return -1;
            }
        }
        int ir = 0;
        {
            std::lock_guard<std::mutex> lk(g_init_mx); // v8.87: one Initialize per process
            ir = g_inited ? 0 : g_init();
            if (ir == 0) g_inited = 1;
        }
        if (ir != 0)
        {
            g_last_stage = 3;
            g_last_err = ir;
            return -1;
        }
        g_ready = 1;
    }
    g_last_stage = 0;
    return g_install(pkg_path, 0);
}

struct Job
{
    char path[768];
};
// v8.87: is a title really installed? (/user/appmeta keeps the data of removed titles too) - 1 yes, 0 no, -1 unknown
inline int app_exists(const char *tid)
{
    typedef int (*ExistsFn)(const char *, int *);
    static ExistsFn fn = nullptr;
    static int tried = 0;
    {
        std::lock_guard<std::mutex> lk(g_init_mx);
        if (!tried)
        {
            tried = 1;
            if (g_module < 0)
            {
                const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
                if (h >= 0) g_module = h;
            }
            if (g_module >= 0)
            {
                if (!g_init) sceKernelDlsym(g_module, "sceAppInstUtilInitialize", reinterpret_cast<void **>(&g_init));
                sceKernelDlsym(g_module, "sceAppInstUtilAppExists", reinterpret_cast<void **>(&fn));
                if (fn && g_init && !g_inited && g_init() == 0) g_inited = 1;
                if (!g_inited) fn = nullptr;
            }
        }
    }
    if (!fn || !tid) return -1;
    int flag = 0;
    const int rc = fn(tid, &flag);
    return rc == 0 ? (flag ? 1 : 0) : -1;
}
// b47: uninstall an installed title (game or app) through the system's own AppInstUtil - the same as Delete in the PS5
// menu: the title, its icon on the home and its data under /user/app go. 0 ok, else the system's error (-1 not available)
inline int app_uninstall(const char *tid)
{
    typedef int (*UnFn)(const char *);
    static UnFn fn = nullptr;
    static int tried = 0;
    {
        std::lock_guard<std::mutex> lk(g_init_mx);
        if (!tried)
        {
            tried = 1;
            if (g_module < 0)
            {
                const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
                if (h >= 0) g_module = h;
            }
            if (g_module >= 0)
            {
                if (!g_init) sceKernelDlsym(g_module, "sceAppInstUtilInitialize", reinterpret_cast<void **>(&g_init));
                sceKernelDlsym(g_module, "sceAppInstUtilAppUnInstall", reinterpret_cast<void **>(&fn));
                if (fn && g_init && !g_inited && g_init() == 0) g_inited = 1;
                if (!g_inited) fn = nullptr;
            }
        }
    }
    if (!fn || !tid || !*tid) return -1;
    return fn(tid);
}
} // namespace pkg_detail

// v7.15: oggetti unici con linkage C (definiti in ppcore_webui_glue.cpp), letti dal WebUI
extern "C" int g_pkg_installing;
extern "C" int g_pkg_install_progress;
extern "C" char g_pkg_install_status[96];
inline char g_pkg_track_tid[16];      // v8.62: title being installed (watched by the app)
inline long long g_pkg_track_size = 0; // v8.62: package size
// v8.62: PS4-format PKG: magic 7F 'C' 'N' 'T', content ID (36 chars) at 0x40, title ID = chars 7..15
inline bool pkg_title_id(const char *path, char out[16], long long *size)
{
    out[0] = 0;
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    unsigned char h[0x70] = {0};
    const size_t n = std::fread(h, 1, sizeof(h), f);
    std::fseek(f, 0, SEEK_END);
    *size = std::ftell(f);
    std::fclose(f);
    if (n < 0x70 || h[0] != 0x7F || h[1] != 'C' || h[2] != 'N' || h[3] != 'T') return false;
    char cid[37] = {0};
    std::memcpy(cid, h + 0x40, 36);
    if (std::strlen(cid) < 16 || cid[6] != '-') return false;
    std::memcpy(out, cid + 7, 9);
    out[9] = 0;
    return true;
}
inline pthread_mutex_t g_pkg_mtx = PTHREAD_MUTEX_INITIALIZER;

inline void *pkg_worker(void *arg)
{
    pkg_detail::Job *j = static_cast<pkg_detail::Job *>(arg);
    ::pthread_mutex_lock(&g_pkg_mtx);
    std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status), "Invio a etaHEN DPI...");
    g_pkg_install_progress = 15;
    int ret = pkg_detail::dpi_send(j->path);
    if (ret == 0)
    {
        long long sz = 0;
        if (pkg_title_id(j->path, g_pkg_track_tid, &sz)) // v8.62: the app follows the real install
        {
            g_pkg_track_size = sz;
            g_pkg_install_progress = 20;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status), "Installing %s on the console...", g_pkg_track_tid);
        }
        else
        {
            g_pkg_install_progress = 100;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                          "Sent to etaHEN - installing on the console");
        }
    }
    else
    {
        g_pkg_install_progress = 45;
        std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                      "etaHEN not available, trying a local install...");
        ret = -1;
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            if (attempt > 0)
            {
                std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                              "Console occupata - tentativo %d/5...", attempt);
                ::sleep(3);
            }
            ret = pkg_detail::install_local(j->path);
            if (ret == 0 || pkg_detail::g_last_stage != 0)
                break;
        }
        if (ret == 0)
        {
            g_pkg_install_progress = 100;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                          "Local install started");
        }
        else if (pkg_detail::g_last_stage != 0)
        {
            g_pkg_install_progress = 0;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                          "Local installer not available (stage %d, err 0x%08X)",
                          pkg_detail::g_last_stage,
                          static_cast<unsigned>(pkg_detail::g_last_err));
        }
        else
        {
            g_pkg_install_progress = 0;
            std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status),
                          "Refused (0x%08X) - another install in progress?",
                          static_cast<unsigned>(ret));
        }
    }
    g_pkg_installing = 0;
    ::pthread_mutex_unlock(&g_pkg_mtx);
    std::free(j);
    return nullptr;
}

// Avvia l'installazione in background (mai nel thread UI). 0 = avviata.
inline int pkg_install_start(const std::string &path)
{
    if (path.empty() || g_pkg_installing)
        return -1;
    auto *j = static_cast<pkg_detail::Job *>(std::calloc(1, sizeof(pkg_detail::Job)));
    if (!j)
        return -1;
    std::snprintf(j->path, sizeof(j->path), "%s", path.c_str());
    g_pkg_installing = 1;
    g_pkg_install_progress = 0;
    std::snprintf(g_pkg_install_status, sizeof(g_pkg_install_status), "Starting...");
    pthread_t t;
    if (::pthread_create(&t, nullptr, &pkg_worker, j) != 0)
    {
        g_pkg_installing = 0;
        std::free(j);
        return -1;
    }
    ::pthread_detach(t);
    return 0;
}

} // namespace psplay
