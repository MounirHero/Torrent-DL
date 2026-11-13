#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
struct PctPatch { std::uint16_t module, len; std::uint64_t offset; std::uint8_t on[64]; std::uint16_t off_len = 0, pad = 0; std::uint8_t off[64]; };
inline int pct_write_file(const std::string &path, const std::vector<PctPatch> &patches, const std::string &title_id)
{
    // v1.005: the engine reads PACKED records (144 bytes: module@0 len@2 offset@4 on@12 off_len@76 pad@78 off@80).
    // fwrite(&PctPatch) wrote the compiler's padded struct (152 bytes, offset@8): every cheat landed at a wrong address.
    // Records are now serialised field by field, little-endian, exactly as the engine expects.
    FILE *o = std::fopen(path.c_str(), "wb");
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
inline std::vector<PctPatch> pct_read_file(const std::string &path)   // packed (144-byte) records only
{
    std::vector<PctPatch> v;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return v;
    std::uint8_t h[28];
    if (std::fread(h, 1, 28, f) == 28 && !std::memcmp(h, "PPCT", 4))
    {
        std::uint32_t n; std::memcpy(&n, h + 24, 4);
        std::uint8_t r[144];
        for (std::uint32_t i = 0; i < n && i < 4096 && std::fread(r, 1, 144, f) == 144; ++i)
        {
            PctPatch p{};
            std::memcpy(&p.module, r + 0, 2); std::memcpy(&p.len, r + 2, 2); std::memcpy(&p.offset, r + 4, 8);
            std::memcpy(p.on, r + 12, 64); std::memcpy(&p.off_len, r + 76, 2); std::memcpy(p.off, r + 80, 64);
            v.push_back(p);
        }
    }
    std::fclose(f);
    return v;
}
inline int pct_write(const std::vector<PctPatch> &patches, const std::string &title_id, const std::string &out_dir, const char *role = "cheats")
{
    ::mkdir(out_dir.c_str(), 0777);
    const std::string outp = out_dir + "/" + title_id + ".pct";
    const bool is_patches = std::strcmp(role, "patches") == 0;
    const std::string mine = out_dir + "/" + title_id + (is_patches ? ".patches.pcs" : ".cheats.pcs");
    const std::string other = out_dir + "/" + title_id + (is_patches ? ".cheats.pcs" : ".patches.pcs");
    // migration: a table written before the sources existed holds cheats only - keep them when patches come first
    if (is_patches && ::access(other.c_str(), F_OK) != 0 && ::access(mine.c_str(), F_OK) != 0 && ::access(outp.c_str(), F_OK) == 0)
    {
        const std::vector<PctPatch> legacy = pct_read_file(outp);
        if (!legacy.empty()) pct_write_file(other, legacy, title_id);
    }
    if (patches.empty()) ::unlink(mine.c_str());
    else if (pct_write_file(mine, patches, title_id) < 0) return -1;
    std::vector<PctPatch> all = patches;
    const std::vector<PctPatch> rest = pct_read_file(other);
    all.insert(all.end(), rest.begin(), rest.end());
    if (all.empty()) { ::unlink(outp.c_str()); return 0; }
    const int w = pct_write_file(outp, all, title_id);
    return w < 0 ? -1 : static_cast<int>(patches.size());
}

static std::vector<PctPatch> mk(int n, std::uint64_t base) { std::vector<PctPatch> v; for (int i = 0; i < n; ++i) { PctPatch p{}; p.offset = base + i; p.len = 1; p.on[0] = (std::uint8_t)i; v.push_back(p); } return v; }
static void show(const char *step) {
    auto t = pct_read_file("act/T.pct"); std::printf("%-34s .pct=%zu [", step, t.size());
    for (auto &p : t) std::printf("%llx ", (unsigned long long)p.offset);
    std::printf("] cheats.pcs=%s patches.pcs=%s\n", access("act/T.cheats.pcs", 0) == 0 ? "yes" : "no", access("act/T.patches.pcs", 0) == 0 ? "yes" : "no");
}
int main() {
    pct_write(mk(2, 0x100), "T", "act"); show("1 cheats on (2)");
    pct_write(mk(3, 0x900), "T", "act", "patches"); show("2 patches on (3)");
    pct_write({}, "T", "act"); show("3 cheats off");
    pct_write({}, "T", "act", "patches"); show("4 patches off");
    pct_write_file("act/T.pct", mk(2, 0x500), "T"); show("5a legacy table only");
    pct_write(mk(1, 0xA00), "T", "act", "patches"); show("5b a patch on top of it");
    return 0;
}
