// Host test of src/psplay/bp_util.hpp (JPEG encoder + mDNS parser). Build on a PC:
//   g++ -std=c++17 -O2 -Isrc tools/bp_util_test.cpp -o bp_util_test && ./bp_util_test   (needs a 256x256 RGB file ref.rgb)
// Checked in b46: q90 32835 B, PSNR 38.5 dB (PIL), odd 37x21 OK, SRV+A with a compressed target parsed, truncated packet safe.
#include "psplay/bp_util.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
int main()
{
    std::ifstream f("ref.rgb", std::ios::binary);
    std::vector<std::uint8_t> rgb((std::istreambuf_iterator<char>(f)), {});
    for (int q : {90, 75})
    {
        const std::string j = psplay::bp::jpeg_encode(rgb.data(), 256, 256, q);
        std::ofstream o("out" + std::to_string(q) + ".jpg", std::ios::binary); o << j;
        std::printf("q%d: %zu bytes\n", q, j.size());
    }
    // odd size: edge blocks
    std::vector<std::uint8_t> small(37 * 21 * 3);
    for (std::size_t i = 0; i < small.size(); ++i) small[i] = static_cast<std::uint8_t>(i * 7);
    { const std::string j = psplay::bp::jpeg_encode(small.data(), 37, 21, 85); std::ofstream o("odd.jpg", std::ios::binary); o << j; }
    // an mDNS answer like Android's: SRV for the connect and the pairing service, A for the host, a compressed target
    std::string p("\0\0\x84\0\0\0\0\0\0\0\0\x03", 12);
    auto name = [&](std::initializer_list<const char *> l) { for (const char *x : l) { p += char(std::strlen(x)); p += x; } p += '\0'; };
    auto rec = [&](int type, const std::string &rd) { p += char(type >> 8); p += char(type); p += "\x80\x01"; p += std::string("\0\0\0\x78", 4); p += char(rd.size() >> 8); p += char(rd.size()); p += rd; };
    const std::size_t host_at = p.size();
    name({"Android-7", "local"});
    rec(1, std::string("\xc0\xa8\x01\x17", 4));   // 192.168.1.23
    name({"adb-AB12CD-x1Y2z3", "_adb-tls-connect", "_tcp", "local"});
    std::string srv("\0\0\0\0\xa5\x0b", 6);         // port 42251
    srv += char(0xC0); srv += char(host_at);         // target: pointer to Android-7.local
    rec(33, srv);
    name({"adb-AB12CD-x1Y2z3", "_adb-tls-pairing", "_tcp", "local"});
    std::string srv2("\0\0\0\0\x91\x8f", 6);        // port 37263
    srv2 += char(0xC0); srv2 += char(host_at);
    rec(33, srv2);
    std::vector<psplay::bp::AdbService> out;
    psplay::bp::mdns_parse(reinterpret_cast<const std::uint8_t *>(p.data()), p.size(), "10.0.0.9", out);
    for (const auto &s : out) std::printf("%s %s:%d %s\n", s.pairing ? "PAIR" : "CONN", s.ip.c_str(), s.port, s.instance.c_str());
    std::string bad = p.substr(0, 40);   // truncated: must not crash
    psplay::bp::mdns_parse(reinterpret_cast<const std::uint8_t *>(bad.data()), bad.size(), "x", out);
    const std::string q = psplay::bp::mdns_query();
    std::printf("query %zu bytes\n", q.size());
    std::ofstream("query.bin", std::ios::binary) << q;
}
