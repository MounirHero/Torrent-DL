// ps5-homebrew-ui - Torrent & DL (PTDL00000): shim psplay minimale per il build autonomo.
// Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
// SPDX-License-Identifier: GPL-3.0-or-later
//
// La pagina torrentdl.cpp usa dai servizi di PS Play SOLO due cose:
//   - psplay::qr_encode()        -> e' gia' inline in psplay/qr.hpp (header-only)
//   - psplay::WebPanel::local_ip()-> primo IPv4 non-loopback, per il QR del pannello
// Qui forniamo local_ip() senza compilare webpanel.cpp (che trascina DLNA,
// pkginstall, net, plog... tutta roba PS Play che l'app autonoma non ha).

#include "psplay/webpanel.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstdint>
#include <string>

namespace psplay
{
std::string WebPanel::local_ip()
{
    struct ifaddrs *list = nullptr;
    if (getifaddrs(&list) != 0 || list == nullptr)
        return std::string();
    std::string out;
    for (struct ifaddrs *p = list; p != nullptr; p = p->ifa_next)
    {
        if (p->ifa_addr == nullptr || p->ifa_addr->sa_family != AF_INET)
            continue;
        auto *sin = reinterpret_cast<struct sockaddr_in *>(p->ifa_addr);
        const std::uint32_t host = ntohl(sin->sin_addr.s_addr);
        if ((host >> 24) == 127) // 127.0.0.0/8 loopback
            continue;
        char buf[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof buf) != nullptr)
        {
            out = buf;
            break;
        }
    }
    freeifaddrs(list);
    return out;
}
} // namespace psplay
