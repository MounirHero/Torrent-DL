// PS Play v1.005 b46 - helpers of the style B pages: a baseline JPEG encoder (the profile photo) and an mDNS lookup of
// Android's wireless debugging services (_adb-tls-pairing._tcp while the pairing dialog is open, _adb-tls-connect._tcp
// while Wireless debugging is on), so the pairing page fills in the phone's IP and both ports by itself.
// No PS Play dependency: tools can build it on a PC (tools/bp_util_test.cpp).
#pragma once
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace bp
{
// ------------------------------------------------ JPEG (baseline, 4:4:4, standard tables) ------------------------------------------------
inline std::string jpeg_encode(const std::uint8_t *rgb, int w, int h, int quality)
{
    static const unsigned char kZz[64] = {0, 1, 5, 6, 14, 15, 27, 28, 2, 4, 7, 13, 16, 26, 29, 42, 3, 8, 12, 17, 25, 30, 41, 43, 9, 11,
                                          18, 24, 31, 40, 44, 53, 10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38, 46, 51, 55, 60, 21, 34,
                                          37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63};
    static const int kYqt[64] = {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56,
                                 14, 17, 22, 29, 51, 87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
                                 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
    static const unsigned char kDcBits[17] = {0, 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
    static const unsigned char kDcVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    static const unsigned char kAcBits[17] = {0, 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
    static const unsigned char kAcVals[162] = {
        0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
        0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18,
        0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
        0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
        0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
        0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
        0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5,
        0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
    static const float kAasf[8] = {1.0f * 2.828427125f, 1.387039845f * 2.828427125f, 1.306562965f * 2.828427125f, 1.175875602f * 2.828427125f,
                                   1.0f * 2.828427125f, 0.785694958f * 2.828427125f, 0.541196100f * 2.828427125f, 0.275899379f * 2.828427125f};
    // Huffman codes from the standard BITS / HUFFVAL lists (Annex C)
    unsigned short dc_co[256] = {0}, ac_co[256] = {0};
    unsigned char dc_si[256] = {0}, ac_si[256] = {0};
    auto build = [](const unsigned char *bits, const unsigned char *vals, unsigned short *co, unsigned char *si) {
        int code = 0, k = 0;
        for (int len = 1; len <= 16; ++len)
        {
            for (int i = 0; i < bits[len]; ++i) { co[vals[k]] = static_cast<unsigned short>(code); si[vals[k]] = static_cast<unsigned char>(len); ++code; ++k; }
            code <<= 1;
        }
    };
    build(kDcBits, kDcVals, dc_co, dc_si);
    build(kAcBits, kAcVals, ac_co, ac_si);
    quality = std::clamp(quality, 1, 100);
    const int qs = quality < 50 ? 5000 / quality : 200 - quality * 2;
    unsigned char qt[64];
    float fd[64];
    for (int i = 0; i < 64; ++i) qt[kZz[i]] = static_cast<unsigned char>(std::clamp((kYqt[i] * qs + 50) / 100, 1, 255));
    for (int r = 0, k = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c, ++k) fd[k] = 1.0f / (qt[kZz[k]] * kAasf[r] * kAasf[c]);

    std::string out;
    auto b8 = [&](int v) { out += static_cast<char>(v & 0xff); };
    auto b16 = [&](int v) { b8(v >> 8); b8(v); };
    b16(0xFFD8);
    b16(0xFFE0); b16(16); out += std::string("JFIF\0", 5); b8(1); b8(1); b8(0); b16(1); b16(1); b8(0); b8(0);
    b16(0xFFDB); b16(67); b8(0); for (int i = 0; i < 64; ++i) b8(qt[i]);
    b16(0xFFC0); b16(17); b8(8); b16(h); b16(w); b8(3);
    for (int c = 1; c <= 3; ++c) { b8(c); b8(0x11); b8(0); }
    b16(0xFFC4); b16(2 + 1 + 16 + 12 + 1 + 16 + 162);
    b8(0x00); for (int i = 1; i <= 16; ++i) b8(kDcBits[i]); for (int i = 0; i < 12; ++i) b8(kDcVals[i]);
    b8(0x10); for (int i = 1; i <= 16; ++i) b8(kAcBits[i]); for (int i = 0; i < 162; ++i) b8(kAcVals[i]);
    b16(0xFFDA); b16(12); b8(3); for (int c = 1; c <= 3; ++c) { b8(c); b8(0x00); } b8(0); b8(63); b8(0);

    std::uint32_t acc = 0;
    int nb = 0;
    auto put = [&](unsigned code, int len) {
        acc = (acc << len) | (code & ((1u << len) - 1));
        nb += len;
        while (nb >= 8)
        {
            const int byte = static_cast<int>((acc >> (nb - 8)) & 0xff);
            out += static_cast<char>(byte);
            if (byte == 0xff) out += '\0';   // byte stuffing
            nb -= 8;
        }
        acc &= (1u << nb) - 1;
    };
    auto cat = [](int v) { int a = v < 0 ? -v : v, n = 0; while (a) { ++n; a >>= 1; } return n; };
    auto dct1 = [](float *d, int s) {
        float t0 = d[0] + d[7 * s], t7 = d[0] - d[7 * s], t1 = d[s] + d[6 * s], t6 = d[s] - d[6 * s];
        float t2 = d[2 * s] + d[5 * s], t5 = d[2 * s] - d[5 * s], t3 = d[3 * s] + d[4 * s], t4 = d[3 * s] - d[4 * s];
        float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
        d[0] = t10 + t11; d[4 * s] = t10 - t11;
        const float z1 = (t12 + t13) * 0.707106781f;
        d[2 * s] = t13 + z1; d[6 * s] = t13 - z1;
        t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
        const float z5 = (t10 - t12) * 0.382683433f, z2 = t10 * 0.541196100f + z5, z4 = t12 * 1.306562965f + z5, z3 = t11 * 0.707106781f;
        const float z11 = t7 + z3, z13 = t7 - z3;
        d[5 * s] = z13 + z2; d[3 * s] = z13 - z2; d[s] = z11 + z4; d[7 * s] = z11 - z4;
    };
    int pred[3] = {0, 0, 0};
    float blk[3][64];
    for (int by = 0; by < h; by += 8)
        for (int bx = 0; bx < w; bx += 8)
        {
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                {
                    const int px = std::min(bx + x, w - 1), py = std::min(by + y, h - 1);
                    const std::uint8_t *p = rgb + (static_cast<std::size_t>(py) * w + px) * 3;
                    const float r = p[0], g = p[1], b = p[2];
                    blk[0][y * 8 + x] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
                    blk[1][y * 8 + x] = -0.168736f * r - 0.331264f * g + 0.5f * b;
                    blk[2][y * 8 + x] = 0.5f * r - 0.418688f * g - 0.081312f * b;
                }
            for (int c = 0; c < 3; ++c)
            {
                float *d = blk[c];
                for (int i = 0; i < 8; ++i) dct1(d + i * 8, 1);
                for (int i = 0; i < 8; ++i) dct1(d + i, 8);
                int q[64];
                for (int i = 0; i < 64; ++i) { const float v = d[i] * fd[i]; q[kZz[i]] = static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f); }
                const int diff = q[0] - pred[c];
                pred[c] = q[0];
                const int dn = cat(diff);
                put(dc_co[dn], dc_si[dn]);
                if (dn) put(static_cast<unsigned>(diff < 0 ? diff + (1 << dn) - 1 : diff), dn);
                int last = 63;
                while (last > 0 && q[last] == 0) --last;
                for (int i = 1, run = 0; i <= last; ++i)
                {
                    if (q[i] == 0) { ++run; continue; }
                    while (run >= 16) { put(ac_co[0xF0], ac_si[0xF0]); run -= 16; }
                    const int n = cat(q[i]);
                    const int sym = (run << 4) | n;
                    put(ac_co[sym], ac_si[sym]);
                    put(static_cast<unsigned>(q[i] < 0 ? q[i] + (1 << n) - 1 : q[i]), n);
                    run = 0;
                }
                if (last < 63) put(ac_co[0x00], ac_si[0x00]);   // EOB
            }
        }
    if (nb > 0) put(0x7f, 8 - nb);   // pad with 1 bits
    b16(0xFFD9);
    return out;
}

// ------------------------------------------------ mDNS: Android's wireless debugging ------------------------------------------------
struct AdbService
{
    std::string ip, instance;
    int port = 0;
    bool pairing = false;   // _adb-tls-pairing._tcp (the pairing dialog), else _adb-tls-connect._tcp
};
// a DNS name at off (compression pointers followed, bounded); returns false on a malformed packet
inline bool dns_name(const std::uint8_t *p, std::size_t n, std::size_t &off, std::string &name)
{
    name.clear();
    std::size_t at = off;
    bool jumped = false;
    for (int guard = 0; guard < 64; ++guard)
    {
        if (at >= n) return false;
        const std::uint8_t len = p[at];
        if (len == 0) { if (!jumped) off = at + 1; return true; }
        if ((len & 0xC0) == 0xC0)
        {
            if (at + 1 >= n) return false;
            if (!jumped) off = at + 2;
            at = static_cast<std::size_t>(((len & 0x3F) << 8) | p[at + 1]);
            jumped = true;
            continue;
        }
        if (at + 1 + len > n) return false;
        if (!name.empty()) name += '.';
        name.append(reinterpret_cast<const char *>(p + at + 1), len);
        at += 1 + len;
    }
    return false;
}
// the SRV records of one answer: instance "adb-XXXX._adb-tls-connect._tcp.local" -> port; the address is the A record
// of its target, or the sender's when there is none
inline void mdns_parse(const std::uint8_t *p, std::size_t n, const std::string &sender, std::vector<AdbService> &out)
{
    if (n < 12) return;
    const int qd = (p[4] << 8) | p[5], rr = ((p[6] << 8) | p[7]) + ((p[8] << 8) | p[9]) + ((p[10] << 8) | p[11]);
    std::size_t off = 12;
    std::string nm;
    for (int i = 0; i < qd; ++i) { if (!dns_name(p, n, off, nm) || off + 4 > n) return; off += 4; }
    struct Srv { std::string inst, target; int port; };
    std::vector<Srv> srv;
    std::vector<std::pair<std::string, std::string>> a;
    for (int i = 0; i < rr; ++i)
    {
        if (!dns_name(p, n, off, nm) || off + 10 > n) return;
        const int type = (p[off] << 8) | p[off + 1];
        const std::size_t rdlen = static_cast<std::size_t>((p[off + 8] << 8) | p[off + 9]);
        off += 10;
        if (off + rdlen > n) return;
        if (type == 33 && rdlen >= 7)
        {
            std::size_t t = off + 6;
            std::string target;
            if (dns_name(p, n, t, target)) srv.push_back({nm, target, (p[off + 4] << 8) | p[off + 5]});
        }
        else if (type == 1 && rdlen == 4)
        {
            char ip[32];
            std::snprintf(ip, sizeof ip, "%u.%u.%u.%u", p[off], p[off + 1], p[off + 2], p[off + 3]);
            a.push_back({nm, ip});
        }
        off += rdlen;
    }
    for (const auto &s : srv)
    {
        std::string lo = s.inst;
        for (char &c : lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool pair = lo.find("._adb-tls-pairing._tcp") != std::string::npos;
        if (!pair && lo.find("._adb-tls-connect._tcp") == std::string::npos) continue;
        AdbService x;
        x.instance = s.inst.substr(0, s.inst.find("._adb"));
        x.port = s.port;
        x.pairing = pair;
        x.ip = sender;
        for (const auto &r : a) if (r.first == s.target) x.ip = r.second;
        bool dup = false;
        for (auto &o : out) if (o.pairing == x.pairing && o.instance == x.instance) { o = x; dup = true; }
        if (!dup) out.push_back(x);
    }
}
inline std::string mdns_query()   // PTR questions for the two services, "unicast response" bit set
{
    std::string q("\0\0\0\0\0\x02\0\0\0\0\0\0", 12);
    for (const char *svc : {"_adb-tls-pairing", "_adb-tls-connect"})
    {
        for (const char *lab : {svc, "_tcp", "local"}) { q += static_cast<char>(std::strlen(lab)); q += lab; }
        q += '\0';
        q += std::string("\0\x0c\x80\x01", 4);   // type PTR, class IN + QU
    }
    return q;
}
// one lookup of about timeout_ms: a legacy unicast query from a free port (responders answer to that port) and,
// when it can be bound, a listener on 5353 for the multicast answers
inline void mdns_find_adb(std::vector<AdbService> &out, int timeout_ms = 1500)
{
    const std::string q = mdns_query();
    sockaddr_in grp{};
    grp.sin_family = AF_INET;
    grp.sin_port = htons(5353);
    grp.sin_addr.s_addr = inet_addr("224.0.0.251");
    int fds[2] = {-1, -1};
    fds[0] = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fds[0] >= 0)
    {
        const unsigned char ttl = 255;
        ::setsockopt(fds[0], IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    }
    fds[1] = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fds[1] >= 0)
    {
        const int one = 1;
        ::setsockopt(fds[1], SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
        ::setsockopt(fds[1], SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
        sockaddr_in any{};
        any.sin_family = AF_INET;
        any.sin_port = htons(5353);
        any.sin_addr.s_addr = htonl(INADDR_ANY);
        ip_mreq mr{};
        mr.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
        mr.imr_interface.s_addr = htonl(INADDR_ANY);
        if (::bind(fds[1], reinterpret_cast<sockaddr *>(&any), sizeof any) != 0 ||
            ::setsockopt(fds[1], IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof mr) != 0) { ::close(fds[1]); fds[1] = -1; }
    }
    if (fds[0] < 0 && fds[1] < 0) return;
    for (int k = 0; k < 2; ++k)
        if (fds[k] >= 0)
        {
            timeval tv{0, 150 * 1000};
            ::setsockopt(fds[k], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        }
    for (int send_n = 0; send_n < 2; ++send_n)   // twice: a lost datagram is common on Wi-Fi
    {
        const int s = fds[0] >= 0 ? fds[0] : fds[1];
        ::sendto(s, q.data(), q.size(), 0, reinterpret_cast<sockaddr *>(&grp), sizeof grp);
        for (int waited = 0; waited < timeout_ms / 2; waited += 150)
            for (int k = 0; k < 2; ++k)
            {
                if (fds[k] < 0) continue;
                std::uint8_t buf[2048];
                sockaddr_in from{};
                socklen_t fl = sizeof from;
                const long r = ::recvfrom(fds[k], buf, sizeof buf, 0, reinterpret_cast<sockaddr *>(&from), &fl);
                if (r > 12 && (buf[2] & 0x80)) mdns_parse(buf, static_cast<std::size_t>(r), inet_ntoa(from.sin_addr), out);
            }
    }
    for (int k = 0; k < 2; ++k) if (fds[k] >= 0) ::close(fds[k]);
}
} // namespace bp
} // namespace psplay
