// PS Play 3.0 - Rilevamento dispositivi Bluetooth via HCI netgraph (FreeBSD).
// Apre il socket HCI raw sul controller (ubt0), manda INQUIRY e raccoglie i
// BDADDR dei dispositivi in portata. Fallimento = niente panico: il chiamante
// mostra una nota e propone l'aggiunta manuale.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <sys/bitstring.h>

#include <netgraph/bluetooth/include/ng_hci.h>
#include <netgraph/bluetooth/include/ng_l2cap.h>
#include <netgraph/bluetooth/include/ng_bluetooth.h>
#include <netgraph/bluetooth/include/ng_btsocket.h>

namespace psplay
{

#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 32 // FreeBSD
#endif

// Inquiry HCI: ritorna 0 e riempie macs ("AA:BB:CC:DD:EE:FF"), o <0 errore:
// -1 socket, -2 controller ubt0 assente, -3 invio fallito
inline int bt_inquiry(std::vector<std::string> &macs)
{
    macs.clear();
    const int fd = ::socket(AF_BLUETOOTH, SOCK_RAW, BLUETOOTH_PROTO_HCI);
    if (fd < 0)
        return -1;
    sockaddr_hci sa {};
    sa.hci_len = sizeof(sa);
    sa.hci_family = AF_BLUETOOTH;
    std::strncpy(sa.hci_node, "ubt0", sizeof(sa.hci_node) - 1);
    if (::bind(fd, reinterpret_cast<sockaddr *>(&sa), sizeof(sa)) != 0)
    {
        ::close(fd);
        return -2;
    }
    // HCI_Inquiry: opcode 0x0401, LAP GIAC 0x9E8B33, durata 0x08 (~10s), 0 risposte
    const std::uint8_t cmd[8] = {0x01, 0x04, 0x05, 0x33, 0x8B, 0x9E, 0x08, 0x00};
    if (::send(fd, cmd, sizeof(cmd), 0) != static_cast<ssize_t>(sizeof(cmd)))
    {
        ::close(fd);
        return -3;
    }
    timeval tv {3, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (int guard = 0; guard < 6; ++guard) // ~18s max
    {
        std::uint8_t ev[260];
        const ssize_t n = ::recv(fd, ev, sizeof(ev), 0);
        if (n <= 2)
            continue;
        const std::uint8_t code = ev[0], plen = ev[1];
        if (code == 0x01) // Inquiry Complete
            break;
        if (code == 0x02 || code == 0x0F) // Inquiry Result (+RSSI)
        {
            const int num = ev[2];
            for (int i = 0; i < num && 3 + i * 6 + 5 < n; ++i)
            {
                const std::uint8_t *b = ev + 3 + i * 6;
                char mac[20];
                std::snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X", b[5],
                              b[4], b[3], b[2], b[1], b[0]);
                bool dup = false;
                for (const std::string &m : macs)
                    if (m == mac)
                        dup = true;
                if (!dup)
                    macs.push_back(mac);
            }
        }
        (void)plen;
    }
    ::close(fd);
    return 0;
}

} // namespace psplay
