// Risoluzione magnet:?xt=urn:btih: per PS Play.
// DHT (libdht di pacbrew) per trovare i peer + ut_metadata (BEP 9)
// per scaricare l'info dict e ricostruire un .torrent single-file.
#pragma once

#include "psplay/net.hpp"

#ifdef __PROSPERO__
#include <dht/dht.h>
#endif
#include <mbedtls/sha1.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netdb.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

// glue libdht (dht_sendto/dht_blacklisted/dht_hash/dht_random_bytes):
// definito in src/psplay/dhtglue.cpp

namespace psplay
{

inline std::string mg_sha1(const void *data, std::size_t len)
{
    unsigned char out[20];
    mbedtls_sha1_context ctx;
    mbedtls_sha1_init(&ctx);
    mbedtls_sha1_starts(&ctx);
    mbedtls_sha1_update(&ctx, static_cast<const unsigned char *>(data), len);
    mbedtls_sha1_finish(&ctx, out);
    mbedtls_sha1_free(&ctx);
    return std::string(reinterpret_cast<char *>(out), 20);
}

// bencode minimo: salta un valore a partire da p
inline bool mg_skip(const std::string &b, std::size_t &p)
{
    if (p >= b.size())
        return false;
    const char c = b[p];
    if (c == 'i')
    {
        const std::size_t e = b.find('e', p);
        if (e == std::string::npos)
            return false;
        p = e + 1;
        return true;
    }
    if (c == 'l' || c == 'd')
    {
        ++p;
        while (p < b.size() && b[p] != 'e')
            if (!mg_skip(b, p))
                return false;
        if (p >= b.size())
            return false;
        ++p;
        return true;
    }
    if (c >= '0' && c <= '9')
    {
        const std::size_t colon = b.find(':', p);
        if (colon == std::string::npos)
            return false;
        const long long n = std::atoll(b.substr(p, colon - p).c_str());
        if (n < 0 || colon + 1 + static_cast<std::size_t>(n) > b.size())
            return false;
        p = colon + 1 + static_cast<std::size_t>(n);
        return true;
    }
    return false;
}

// int bencode alla posizione 'i'
inline bool mg_int_at(const std::string &b, std::size_t i_pos, long long &out)
{
    if (i_pos >= b.size() || b[i_pos] != 'i')
        return false;
    const std::size_t e = b.find('e', i_pos);
    if (e == std::string::npos)
        return false;
    out = std::atoll(b.substr(i_pos + 1, e - i_pos - 1).c_str());
    return true;
}

inline std::string mg_urldec(const std::string &s)
{
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size())
        {
            const auto hv = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            const int hi = hv(s[i + 1]), lo = hv(s[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out += static_cast<char>((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

// parse magnet:?xt=urn:btih:HASH (hex 40 o base32 32); riempie ih20
inline bool magnet_parse(const std::string &link, std::string &ih20, std::string &name)
{
    std::size_t p = link.find("xt=urn:btih:");
    if (p == std::string::npos)
        return false;
    p += 12;
    std::string h;
    while (p < link.size() && link[p] != '&')
        h += link[p++];
    ih20.clear();
    if (h.size() == 40)
    {
        for (int i = 0; i < 40; i += 2)
        {
            const auto hv = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            const int hi = hv(h[i]), lo = hv(h[i + 1]);
            if (hi < 0 || lo < 0)
                return false;
            ih20 += static_cast<char>((hi << 4) | lo);
        }
    }
    else if (h.size() == 32) // base32
    {
        const char *alpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
        int bits = 0, val = 0;
        for (char c : h)
        {
            const char *q = std::strchr(alpha, c >= 'a' && c <= 'z' ? c - 32 : c);
            if (!q)
                return false;
            val = (val << 5) | static_cast<int>(q - alpha);
            bits += 5;
            if (bits >= 8)
            {
                bits -= 8;
                ih20 += static_cast<char>((val >> bits) & 0xff);
            }
        }
        if (ih20.size() != 20)
            return false;
    }
    else
        return false;
    name.clear();
    p = link.find("dn=");
    if (p != std::string::npos)
    {
        p += 3;
        std::string raw;
        while (p < link.size() && link[p] != '&')
            raw += link[p++];
        name = mg_urldec(raw);
    }
    return true;
}

#ifdef __PROSPERO__
struct DhtCtx
{
    std::vector<std::pair<std::string, int>> peers;
    bool done = false;
};

inline void dht_cb(void *closure, int event, const unsigned char *, const void *data,
                   size_t data_len)
{
    auto *ctx = static_cast<DhtCtx *>(closure);
    if (event == DHT_EVENT_VALUES)
    {
        const auto *e = static_cast<const unsigned char *>(data);
        for (std::size_t i = 0; i + 6 <= data_len && ctx->peers.size() < 40; i += 6)
        {
            char ip[24];
            std::snprintf(ip, sizeof(ip), "%u.%u.%u.%u", e[i], e[i + 1], e[i + 2], e[i + 3]);
            const int port = (e[i + 4] << 8) | e[i + 5];
            if (port > 0)
                ctx->peers.push_back({ip, port});
        }
    }
    else if (event == DHT_EVENT_SEARCH_DONE)
        ctx->done = true;
}

// Cerca peer via DHT per info_hash; riempie peers (max ~seconds secondi)
inline bool dht_get_peers(const std::string &ih20,
                          std::vector<std::pair<std::string, int>> &peers, int seconds,
                          const std::atomic<bool> &stop)
{
    const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return false;
    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(2125);
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(s, reinterpret_cast<sockaddr *>(&bind_addr), sizeof(bind_addr)) != 0)
    {
        ::close(s);
        return false;
    }
    unsigned char myid[20];
    std::memcpy(myid, "PSPLY300", 8);
    for (int i = 8; i < 20; ++i)
        myid[i] = static_cast<unsigned char>(std::rand() & 0xff);
    if (dht_init(s, -1, myid, reinterpret_cast<const unsigned char *>("PS")) != 0)
    {
        ::close(s);
        return false;
    }
    // bootstrap
    const char *boot[] = {"router.bittorrent.com", "dht.transmissionbt.com",
                          "router.utorrent.com"};
    for (const char *host : boot)
    {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo *res = nullptr;
        if (::getaddrinfo(host, "6881", &hints, &res) == 0 && res)
        {
            dht_ping_node(res->ai_addr, static_cast<int>(res->ai_addrlen));
            ::freeaddrinfo(res);
        }
    }
    DhtCtx ctx;
    time_t tosleep = 1;
    bool searched = false;
    int elapsed = 0, since_search = 0;
    while (elapsed < seconds && !stop.load() && !ctx.done)
    {
        pollfd pfd{s, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 500);
        char buf[2048];
        sockaddr_in from{};
        socklen_t fl = sizeof(from);
        ssize_t n = 0;
        if (pr > 0 && (pfd.revents & POLLIN))
            n = ::recvfrom(s, buf, sizeof(buf), 0, reinterpret_cast<sockaddr *>(&from), &fl);
        if (n > 0)
            dht_periodic(buf, static_cast<std::size_t>(n),
                         reinterpret_cast<sockaddr *>(&from), fl, &tosleep, dht_cb, &ctx);
        else
            dht_periodic(nullptr, 0, nullptr, 0, &tosleep, dht_cb, &ctx);
        ++since_search;
        if (!searched || since_search >= 6) // ogni ~3s
        {
            dht_search(reinterpret_cast<const unsigned char *>(ih20.data()), 2125, AF_INET,
                       dht_cb, &ctx);
            searched = true;
            since_search = 0;
        }
        ++elapsed; // ~0.5s per giro
        elapsed += 0; // (granularita' poll)
        if (!ctx.peers.empty() && elapsed > seconds / 2)
            break; // abbastanza peer raccolti
        // elapsed conta mezzi secondi
        ++elapsed;
    }
    dht_uninit();
    ::close(s);
    peers = ctx.peers;
    return !peers.empty();
}
#else
inline bool dht_get_peers(const std::string &, std::vector<std::pair<std::string, int>> &, int, const std::atomic_bool &) { return false; }
#endif

// recv con deadline e check di stop
inline bool mg_recv_all(int fd, void *out, std::size_t n, const std::atomic<bool> &stop,
                        int deadline_sec = 10)
{
    auto *p = static_cast<unsigned char *>(out);
    std::size_t got = 0;
    int spins = 0;
    while (got < n)
    {
        if (stop.load() || spins > deadline_sec * 5)
            return false;
        pollfd pfd{fd, POLLIN, 0};
        if (::poll(&pfd, 1, 200) <= 0)
        {
            ++spins;
            continue;
        }
        const ssize_t r = ::recv(fd, p + got, n - got, 0);
        if (r <= 0)
            return false;
        got += static_cast<std::size_t>(r);
    }
    return true;
}

// ut_metadata (BEP 9): scarica l'info dict dal peer
inline bool ut_metadata_fetch(const std::pair<std::string, int> &peer,
                              const std::string &ih20, std::string &info_out,
                              const std::atomic<bool> &stop)
{
    const int fd = tcp_connect(peer.first, peer.second, 8);
    if (fd < 0)
        return false;
    bool ok = false;
    std::string hs;
    hs += static_cast<char>(19);
    hs += "BitTorrent protocol";
    hs.append(8, '\0');
    hs[25] = static_cast<char>(0x10); // extension protocol
    hs += ih20;
    hs += "-PS3000-";
    for (int i = 0; i < 12; ++i)
        hs += static_cast<char>('0' + (std::rand() % 10));
    char rsp[68];
    if (!send_all(fd, hs.data(), hs.size()) || !mg_recv_all(fd, rsp, 68, stop) ||
        rsp[0] != 19 || std::memcmp(rsp + 28, ih20.data(), 20) != 0 ||
        !(static_cast<unsigned char>(rsp[25]) & 0x10))
    {
        ::close(fd);
        return false;
    }
    // extended handshake: {"m":{"ut_metadata":1}}
    const std::string eh = "d1:md11:ut_metadatai1eee";
    unsigned char wh[6];
    const unsigned wl = static_cast<unsigned>(2 + eh.size());
    wh[0] = static_cast<unsigned char>(wl >> 24);
    wh[1] = static_cast<unsigned char>(wl >> 16);
    wh[2] = static_cast<unsigned char>(wl >> 8);
    wh[3] = static_cast<unsigned char>(wl);
    wh[4] = 20;
    wh[5] = 0;
    if (!send_all(fd, wh, 6) || !send_all(fd, eh.data(), eh.size()))
    {
        ::close(fd);
        return false;
    }
    // leggi messaggi finche' non arriva l'extended handshake del peer
    long long peer_ut = -1, msize = -1;
    for (int msgs = 0; msgs < 30 && !stop.load(); ++msgs)
    {
        unsigned char lh[4];
        if (!mg_recv_all(fd, lh, 4, stop))
            break;
        const unsigned mlen = (static_cast<unsigned>(lh[0]) << 24) |
                              (static_cast<unsigned>(lh[1]) << 16) |
                              (static_cast<unsigned>(lh[2]) << 8) | lh[3];
        if (mlen == 0 || mlen > (2u << 20))
            continue;
        std::string msg(mlen, '\0');
        if (!mg_recv_all(fd, &msg[0], mlen, stop))
            break;
        if (static_cast<unsigned char>(msg[0]) != 20 || msg[1] != 0)
            continue;
        // payload: d1:md11:ut_metadataiNe...12:metadata_sizeiMee
        std::size_t p = msg.find("11:ut_metadatai", 2);
        if (p != std::string::npos)
            mg_int_at(msg, p + 14, peer_ut);
        p = msg.find("12:metadata_sizei", 2);
        if (p != std::string::npos)
            mg_int_at(msg, p + 16, msize);
        break;
    }
    if (peer_ut <= 0 || msize <= 0 || msize > (8 << 20))
    {
        ::close(fd);
        return false;
    }
    // richiedi i pezzi di metadata da 16KB
    info_out.clear();
    const int total_pieces = static_cast<int>((msize + 16383) / 16384);
    for (int k = 0; k < total_pieces && !stop.load(); ++k)
    {
        const std::string req = "d8:msg_typei0e5:piecei" + std::to_string(k) + "ee";
        const unsigned rl = static_cast<unsigned>(2 + req.size());
        unsigned char rh[6];
        rh[0] = static_cast<unsigned char>(rl >> 24);
        rh[1] = static_cast<unsigned char>(rl >> 16);
        rh[2] = static_cast<unsigned char>(rl >> 8);
        rh[3] = static_cast<unsigned char>(rl);
        rh[4] = 20;
        rh[5] = static_cast<unsigned char>(peer_ut);
        if (!send_all(fd, rh, 6) || !send_all(fd, req.data(), req.size()))
            break;
        // risposta: puo' arrivare altra roba prima; cerca ext msg con ext id == peer_ut... in realta' il peer risponde con ext id = il NOSTRO ut (1)? No: con il valore che abbiamo dichiarato (1).
        bool got_piece = false;
        for (int msgs = 0; msgs < 20 && !got_piece; ++msgs)
        {
            unsigned char lh[4];
            if (!mg_recv_all(fd, lh, 4, stop))
                break;
            const unsigned mlen = (static_cast<unsigned>(lh[0]) << 24) |
                                  (static_cast<unsigned>(lh[1]) << 16) |
                                  (static_cast<unsigned>(lh[2]) << 8) | lh[3];
            if (mlen == 0 || mlen > (1u << 20))
                continue;
            std::string msg(mlen, '\0');
            if (!mg_recv_all(fd, &msg[0], mlen, stop))
                break;
            if (static_cast<unsigned char>(msg[0]) != 20)
                continue;
            // dict di risposta: salta il bencode per trovare l'inizio dei dati
            std::size_t dp = 2;
            if (msg.size() < 4 || msg[2] != 'd' || !mg_skip(msg, dp))
                continue;
            if (msg.find("8:msg_typei1e", 2) == std::string::npos)
                continue; // reject o altro
            info_out.append(msg, dp, std::string::npos);
            got_piece = true;
        }
        if (!got_piece)
            break;
    }
    ::close(fd);
    if (static_cast<long long>(info_out.size()) != msize)
        return false;
    if (mg_sha1(info_out.data(), info_out.size()) != ih20)
        return false;
    ok = true;
    return ok;
}

// Risolve un magnet in un file .torrent in out_dir; peer DHT in g_magnet_peers
inline std::vector<std::pair<std::string, int>> &magnet_peer_cache()
{
    static std::vector<std::pair<std::string, int>> cache;
    return cache;
}

inline bool magnet_resolve(const std::string &link, const std::string &out_dir,
                           std::string &torrent_path, void (*setphase)(const char *),
                           const std::atomic<bool> &stop)
{
    std::string ih20, name;
    if (!magnet_parse(link, ih20, name))
        return false;
    if (name.empty())
        name = "magnet-download";
    if (setphase)
        setphase("magnet: DHT search");
    std::vector<std::pair<std::string, int>> peers;
    if (!dht_get_peers(ih20, peers, 90, stop) || stop.load())
        return false;
    if (setphase)
        setphase("magnet: metadata");
    std::string info;
    bool got = false;
    for (const auto &pr : peers)
    {
        if (stop.load())
            return false;
        if (ut_metadata_fetch(pr, ih20, info, stop))
        {
            got = true;
            break;
        }
    }
    if (!got)
        return false;
    magnet_peer_cache() = peers;
    // ricostruisci un .torrent minimale (senza tracker: useremo i peer DHT)
    char hex[41];
    for (int i = 0; i < 20; ++i)
        std::snprintf(hex + i * 2, 3, "%02x", static_cast<unsigned char>(ih20[i]));
    hex[40] = '\0';
    torrent_path = out_dir + "/" + hex + ".torrent";
    FILE *f = std::fopen(torrent_path.c_str(), "wb");
    if (!f)
        return false;
    const std::string head = "d8:announce0:4:info";
    std::fwrite(head.data(), 1, head.size(), f);
    std::fwrite(info.data(), 1, info.size(), f);
    std::fwrite("e", 1, 1, f);
    std::fclose(f);
    return true;
}

} // namespace psplay
