#include <cstdint>
#include <cstring>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
namespace gt {
struct PctPatch { std::uint16_t module, len; std::uint64_t offset; std::uint8_t on[64]; std::uint16_t off_len = 0, pad = 0; std::uint8_t off[64]; };
inline int hexbyte(const char *h) { auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }; return (v(h[0]) << 4) | v(h[1]); }
// v1.005: "90 90 90", "0x9090", "9090" -> bytes (cheat files write them all three ways; the JSON reader took fixed
// pairs of characters, so a space shifted every byte after it)
inline int hex_bytes(const std::string &in, std::uint8_t *out, int max)
{
    std::string h;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        if (in[i] == '0' && i + 1 < in.size() && (in[i + 1] == 'x' || in[i + 1] == 'X')) { ++i; continue; }
        if (std::isxdigit(static_cast<unsigned char>(in[i]))) h += in[i];
    }
    int n = 0;
    for (std::size_t i = 0; i + 1 < h.size() && n < max; i += 2) out[n++] = static_cast<std::uint8_t>(hexbyte(h.c_str() + i));
    return n;
}
inline int pct_write(const std::vector<PctPatch> &patches, const std::string &title_id, const std::string &out_dir)
{
    ::mkdir(out_dir.c_str(), 0777);
    const std::string outp = out_dir + "/" + title_id + ".pct";
    if (patches.empty()) { ::unlink(outp.c_str()); return 0; }
    // v1.005: the engine reads PACKED records (144 bytes: module@0 len@2 offset@4 on@12 off_len@76 pad@78 off@80).
    // fwrite(&PctPatch) wrote the compiler's padded struct (152 bytes, offset@8): every cheat landed at a wrong address.
    // Records are now serialised field by field, little-endian, exactly as the engine expects.
    FILE *o = std::fopen(outp.c_str(), "wb");
    if (!o) return -1;
    struct { char magic[4]; std::uint32_t version; char title[16]; std::uint32_t count; } hdr{{'P','P','C','T'}, 2, {}, static_cast<std::uint32_t>(patches.size())};
    std::snprintf(hdr.title, sizeof hdr.title, "%s", title_id.c_str());
    std::fwrite(&hdr, sizeof hdr, 1, o);
    static_assert(sizeof hdr == 28, "the .pct header is 28 bytes");
    for (const auto &p : patches)
    {
        std::uint8_t r[144] = {};
        std::memcpy(r + 0, &p.module, 2); std::memcpy(r + 2, &p.len, 2); std::memcpy(r + 4, &p.offset, 8);
        std::memcpy(r + 12, p.on, 64); std::memcpy(r + 76, &p.off_len, 2); std::memcpy(r + 80, p.off, 64);
        std::fwrite(r, sizeof r, 1, o);
    }
    const bool ok = std::fclose(o) == 0;
    return ok ? static_cast<int>(patches.size()) : -1;
}
}
int main() {
  std::vector<gt::PctPatch> v(2);
  v[0].module = 0; v[0].offset = 0xA1B2C3; v[0].len = gt::hex_bytes("90 90", v[0].on, 64); v[0].off_len = gt::hex_bytes("0x89C8", v[0].off, 64);
  v[1].module = 0; v[1].offset = 0x1234;   v[1].len = gt::hex_bytes("C7 05 01 00 00 00", v[1].on, 64); v[1].off_len = gt::hex_bytes("C705 0000 0000", v[1].off, 64);
  gt::pct_write(v, "CUSA00001", "new");
  // the OLD writer: fwrite of the padded struct
  FILE *o = fopen("old/CUSA00001.pct", "wb");
  struct { char magic[4]; std::uint32_t version; char title[16]; std::uint32_t count; } hdr{{'P','P','C','T'}, 2, {}, 2};
  snprintf(hdr.title, sizeof hdr.title, "CUSA00001"); fwrite(&hdr, sizeof hdr, 1, o); for (auto &p : v) fwrite(&p, sizeof p, 1, o); fclose(o);
}