// v8.92: the cover art stored inside music files - MP3 (ID3v2.2/2.3/2.4 APIC/PIC), FLAC (PICTURE block), M4A/MP4 (covr).
// extract_cached(track, cache_dir) writes the picture once to cache_dir/<hash>.jpg|png and returns that path ("" when the
// file has none or is not a local file). Only reads: the head of the file (ID3/FLAC) or the atom tree (M4A, moov may be at
// the end). Size caps keep a broken file from costing much.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay::music_art
{
inline std::uint32_t be32(const unsigned char *p) { return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3]; }
inline std::uint32_t syncsafe(const unsigned char *p) { return ((p[0] & 0x7Fu) << 21) | ((p[1] & 0x7Fu) << 14) | ((p[2] & 0x7Fu) << 7) | (p[3] & 0x7Fu); }
inline const char *image_ext(const unsigned char *p, std::size_t n)
{
    if (n >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) return ".jpg";
    if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0) return ".png";
    return nullptr;
}
inline bool read_at(FILE *f, long off, std::vector<unsigned char> &out, std::size_t n)
{
    out.resize(n);
    if (std::fseek(f, off, SEEK_SET) != 0) return false;
    return std::fread(out.data(), 1, n, f) == n;
}
// skips a text field of an ID3 frame (encodings 1/2 end with two zero bytes)
inline std::size_t skip_text(const unsigned char *p, std::size_t n, std::size_t i, int enc)
{
    if (enc == 1 || enc == 2)
    {
        while (i + 1 < n && !(p[i] == 0 && p[i + 1] == 0)) i += 2;
        return i + 2;
    }
    while (i < n && p[i] != 0) ++i;
    return i + 1;
}
inline bool from_id3(FILE *f, std::vector<unsigned char> &img)
{
    std::vector<unsigned char> h;
    if (!read_at(f, 0, h, 10) || std::memcmp(h.data(), "ID3", 3) != 0) return false;
    const int ver = h[3];
    const std::uint32_t size = syncsafe(&h[6]);
    if (size == 0 || size > (32u << 20) || (h[5] & 0x80)) return false; // whole-tag unsynchronisation: not handled
    std::vector<unsigned char> t;
    if (!read_at(f, 10, t, size)) return false;
    std::size_t i = 0;
    if (ver >= 3 && (h[5] & 0x40) && size >= 4) i += ver == 4 ? syncsafe(&t[0]) : be32(&t[0]) + 4; // extended header
    const std::size_t idlen = ver == 2 ? 3 : 4, hdr = ver == 2 ? 6 : 10;
    while (i + hdr <= t.size())
    {
        const unsigned char *fr = &t[i];
        if (fr[0] == 0) break; // padding
        std::uint32_t fs = ver == 2 ? (std::uint32_t(fr[3]) << 16) | (std::uint32_t(fr[4]) << 8) | fr[5] : ver == 4 ? syncsafe(&fr[4]) : be32(&fr[4]);
        if (fs == 0 || i + hdr + fs > t.size()) break;
        const bool apic = idlen == 4 ? std::memcmp(fr, "APIC", 4) == 0 : std::memcmp(fr, "PIC", 3) == 0;
        if (apic)
        {
            const unsigned char *d = fr + hdr;
            std::size_t k = 0;
            const int enc = d[k++];
            if (idlen == 4) k = skip_text(d, fs, k, 0); // mime type (latin-1)
            else k += 3;                                 // v2.2: 3-char image format
            k += 1;                                      // picture type
            k = skip_text(d, fs, k, enc);                // description
            if (k < fs && image_ext(d + k, fs - k)) { img.assign(d + k, d + fs); return true; }
        }
        i += hdr + fs;
    }
    return false;
}
inline bool from_flac(FILE *f, std::vector<unsigned char> &img)
{
    std::vector<unsigned char> h;
    if (!read_at(f, 0, h, 4) || std::memcmp(h.data(), "fLaC", 4) != 0) return false;
    long off = 4;
    for (int guard = 0; guard < 64; ++guard)
    {
        if (!read_at(f, off, h, 4)) return false;
        const bool last = (h[0] & 0x80) != 0;
        const int type = h[0] & 0x7F;
        const std::uint32_t len = (std::uint32_t(h[1]) << 16) | (std::uint32_t(h[2]) << 8) | h[3];
        if (type == 6 && len < (32u << 20))
        {
            std::vector<unsigned char> b;
            if (!read_at(f, off + 4, b, len)) return false;
            std::size_t k = 4;                                  // picture type
            if (k + 4 > b.size()) return false;
            k += 4 + be32(&b[k]);                               // mime
            if (k + 4 > b.size()) return false;
            k += 4 + be32(&b[k]);                               // description
            k += 16;                                            // width, height, depth, colours
            if (k + 4 > b.size()) return false;
            const std::uint32_t dl = be32(&b[k]);
            k += 4;
            if (k + dl <= b.size() && image_ext(&b[k], dl)) { img.assign(b.begin() + static_cast<long>(k), b.begin() + static_cast<long>(k + dl)); return true; }
        }
        off += 4 + static_cast<long>(len);
        if (last) break;
    }
    return false;
}
// MP4: walk the atoms (moov > udta > meta > ilst > covr > data); a top-level mdat is skipped with fseek
inline bool mp4_find(FILE *f, long start, long end, const char *const *path, int depth, std::vector<unsigned char> &img)
{
    long off = start;
    std::vector<unsigned char> h;
    for (int guard = 0; off + 8 <= end && guard < 4096; ++guard)
    {
        if (!read_at(f, off, h, 8)) return false;
        std::uint64_t size = be32(&h[0]);
        long hdr = 8;
        if (size == 1) { std::vector<unsigned char> x; if (!read_at(f, off + 8, x, 8)) return false; size = (std::uint64_t(be32(&x[0])) << 32) | be32(&x[4]); hdr = 16; }
        else if (size == 0) size = static_cast<std::uint64_t>(end - off);
        if (size < static_cast<std::uint64_t>(hdr) || off + static_cast<long>(size) > end) return false;
        if (std::memcmp(&h[4], path[depth], 4) == 0)
        {
            long body = off + hdr;
            if (std::strcmp(path[depth], "meta") == 0) body += 4; // version + flags
            if (std::strcmp(path[depth], "data") == 0)
            {
                const long n = static_cast<long>(size) - hdr - 8; // type + locale
                if (n <= 0 || n > (32L << 20)) return false;
                std::vector<unsigned char> b;
                if (!read_at(f, body + 8, b, static_cast<std::size_t>(n))) return false;
                if (!image_ext(b.data(), b.size())) return false;
                img.swap(b);
                return true;
            }
            if (mp4_find(f, body, off + static_cast<long>(size), path, depth + 1, img)) return true;
        }
        off += static_cast<long>(size);
    }
    return false;
}
inline bool from_mp4(FILE *f, std::vector<unsigned char> &img)
{
    std::vector<unsigned char> h;
    if (!read_at(f, 4, h, 4) || std::memcmp(h.data(), "ftyp", 4) != 0) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) return false;
    const long end = std::ftell(f);
    static const char *const kPath[] = {"moov", "udta", "meta", "ilst", "covr", "data"};
    return mp4_find(f, 0, end, kPath, 0, img);
}
inline std::string extract_cached(const std::string &track, const std::string &cache_dir)
{
    if (track.empty() || track[0] != '/') return ""; // local files only (not smb://, http://...)
    struct stat st {};
    if (::stat(track.c_str(), &st) != 0) return "";
    std::uint32_t hsh = 2166136261u;
    for (char c : track) hsh = (hsh ^ static_cast<std::uint8_t>(c)) * 16777619u;
    hsh ^= static_cast<std::uint32_t>(st.st_size);
    char name[32];
    std::snprintf(name, sizeof(name), "/%08x", hsh);
    const std::string base = cache_dir + name;
    for (const char *e : {".jpg", ".png"})
        if (::access((base + e).c_str(), R_OK) == 0) return base + e;
    if (::access((base + ".none").c_str(), F_OK) == 0) return ""; // looked before: no picture
    std::vector<unsigned char> img;
    if (FILE *f = std::fopen(track.c_str(), "rb"))
    {
        if (!from_id3(f, img) && !from_flac(f, img)) from_mp4(f, img);
        std::fclose(f);
    }
    ::mkdir(cache_dir.c_str(), 0777);
    const char *ext = img.empty() ? nullptr : image_ext(img.data(), img.size());
    if (!ext)
    {
        if (FILE *n = std::fopen((base + ".none").c_str(), "wb")) std::fclose(n);
        return "";
    }
    const std::string out = base + ext;
    if (FILE *o = std::fopen(out.c_str(), "wb"))
    {
        std::fwrite(img.data(), 1, img.size(), o);
        std::fclose(o);
        return out;
    }
    return "";
}
} // namespace psplay::music_art
