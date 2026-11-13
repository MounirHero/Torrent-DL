// PS Play v10.03 - startup system detector.
// Reports what the console offers so the first-start setup (and Settings > Diagnostics) can configure things and tell the
// user what is missing: firmware, the ELF loader on :9021, ShadowMount, writable storage, USB drives, and the network.
// Everything here is read-only and quick; it is meant to run once on a worker thread at start-up.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "psplay/paths.hpp"

namespace psplay
{
namespace sysdetect
{

struct Drive
{
    std::string path;        // /mnt/usb0, /mnt/ext0, /data ...
    std::string label;       // "USB 1", "Extended", "Internal (data)"
    std::uint64_t free = 0;  // bytes
    std::uint64_t total = 0;
    bool exfat = false;      // best-effort: the app's install drives want exFAT
};

struct Report
{
    std::string firmware;        // "4.03", or "" if unknown
    bool loader = false;         // ELF loader answering on 127.0.0.1:9021
    bool shadowmount = false;    // ShadowMount present (mount.lnk support)
    bool network = false;        // a usable default route / address
    std::string ip;              // the console's LAN address, if found
    std::vector<Drive> drives;   // writable storage, internal first
    std::uint64_t data_free = 0; // bytes free on /data (where PS Play keeps its files)
    bool ready() const { return loader && data_free > (512ull << 20); } // enough to work
};

inline bool port_open(int port, int ms)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    sockaddr_in sa{};
#ifdef __PROSPERO__
    sa.sin_len = sizeof(sa);
#endif
    sa.sin_family = AF_INET;
    sa.sin_port = htons(static_cast<std::uint16_t>(port));
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool ok = ::connect(fd, reinterpret_cast<sockaddr *>(&sa), sizeof sa) == 0;
    if (!ok && errno == EINPROGRESS)
    {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        timeval tv{ms / 1000, (ms % 1000) * 1000};
        if (::select(fd + 1, nullptr, &w, nullptr, &tv) > 0)
        {
            int err = 0;
            socklen_t l = sizeof err;
            ok = ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l) == 0 && err == 0;
        }
    }
    ::close(fd);
    return ok;
}

inline std::string read_firmware()
{
    // best-effort: the loader writes the firmware here on some setups; otherwise leave it blank
    for (const char *p : {"/system/common/lib/sce_fw_version", "/data/ps_play/config/firmware.txt"})
        if (FILE *f = std::fopen(p, "rb"))
        {
            char b[32] = {0};
            const std::size_t n = std::fread(b, 1, sizeof b - 1, f);
            std::fclose(f);
            std::string s(b, n);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
            if (!s.empty()) return s;
        }
    return {};
}

inline std::uint64_t free_bytes(const char *path)
{
    struct statvfs st{};
    if (::statvfs(path, &st) != 0) return 0;
    // b101: with f_frsize 0 (BSD-style statvfs) this gave 0 (log 11/11: "data_free=0MB" with 236 GB free): the block size
    return static_cast<std::uint64_t>(st.f_bavail) * (st.f_frsize ? st.f_frsize : st.f_bsize);
}
inline std::uint64_t total_bytes(const char *path)
{
    struct statvfs st{};
    if (::statvfs(path, &st) != 0) return 0;
    return static_cast<std::uint64_t>(st.f_blocks) * (st.f_frsize ? st.f_frsize : st.f_bsize);   // b101: as free_bytes
}

inline Report detect()
{
    Report r;
    r.firmware = read_firmware();
    r.loader = port_open(9021, 300);

    // ShadowMount: its marker on the console, or the mount helper the installers use
    for (const char *p : {"/data/shadowmount", "/user/data/shadowmount", "/mnt/sandbox/shadowmount"})
    {
        struct stat st{};
        if (::stat(p, &st) == 0) { r.shadowmount = true; break; }
    }

    // writable storage: internal /data first, then USB and extended drives
    r.data_free = free_bytes("/data");
    r.drives.push_back({"/data", "Internal (data)", r.data_free, total_bytes("/data"), false});
    for (int i = 0; i < 4; ++i)
    {
        char p[32];
        std::snprintf(p, sizeof p, "/mnt/usb%d", i);
        struct stat st{};
        if (::stat(p, &st) == 0 && S_ISDIR(st.st_mode) && total_bytes(p) > 0)
        {
            char lbl[16];
            std::snprintf(lbl, sizeof lbl, "USB %d", i + 1);
            r.drives.push_back({p, lbl, free_bytes(p), total_bytes(p), true});
        }
    }
    for (int i = 0; i < 2; ++i)
    {
        char p[32];
        std::snprintf(p, sizeof p, "/mnt/ext%d", i);
        struct stat st{};
        if (::stat(p, &st) == 0 && S_ISDIR(st.st_mode) && total_bytes(p) > 0)
            r.drives.push_back({p, "Extended", free_bytes(p), total_bytes(p), false});
    }

    // network: a self address that is not loopback
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd >= 0)
        {
            sockaddr_in to{};
#ifdef __PROSPERO__
            to.sin_len = sizeof(to);
#endif
            to.sin_family = AF_INET;
            to.sin_port = htons(53);
            to.sin_addr.s_addr = htonl(0x08080808); // 8.8.8.8, no packet is sent by connect() on UDP
            if (::connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof to) == 0)
            {
                sockaddr_in me{};
                socklen_t l = sizeof me;
                if (::getsockname(fd, reinterpret_cast<sockaddr *>(&me), &l) == 0)
                {
                    const std::uint32_t a = ntohl(me.sin_addr.s_addr);
                    if (a && (a >> 24) != 127)
                    {
                        char buf[16];
                        std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", (a >> 24) & 255, (a >> 16) & 255, (a >> 8) & 255, a & 255);
                        r.ip = buf;
                        r.network = true;
                    }
                }
            }
            ::close(fd);
        }
    }
    return r;
}

} // namespace sysdetect
} // namespace psplay
