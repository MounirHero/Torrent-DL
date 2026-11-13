// PS Play v10.02 - artist / title / album of a local music file: ID3v2.2-2.4 (MP3) and Vorbis comments (FLAC);
// otherwise "Artist - Title" from the file name. Used for the synced lyrics and the scrobblers.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace psplay
{
namespace music_tags
{

struct Tags
{
    std::string artist, title, album;
};

inline void put_utf8(std::string &o, unsigned cp)
{
    if (cp < 0x80) o += static_cast<char>(cp);
    else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    else { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
}

// ID3 text frame payload: encoding byte + text
inline std::string id3_text(const unsigned char *p, std::size_t n)
{
    if (n < 2) return "";
    const int enc = p[0];
    std::string o;
    if (enc == 1 || enc == 2) // UTF-16 (with BOM) / UTF-16BE
    {
        bool be = enc == 2;
        std::size_t i = 1;
        if (enc == 1 && n >= 3) { be = p[1] == 0xFE; i = 3; }
        for (; i + 1 < n; i += 2)
        {
            const unsigned cp = be ? (p[i] << 8) | p[i + 1] : (p[i + 1] << 8) | p[i];
            if (cp == 0) break;
            put_utf8(o, cp);
        }
    }
    else
        for (std::size_t i = 1; i < n && p[i]; ++i)
        {
            if (enc == 0) put_utf8(o, p[i]); // Latin-1
            else o += static_cast<char>(p[i]);
        }
    while (!o.empty() && (o.back() == ' ')) o.pop_back();
    return o;
}

inline bool read_id3(FILE *f, Tags &t)
{
    unsigned char h[10];
    if (std::fread(h, 1, 10, f) != 10 || std::memcmp(h, "ID3", 3) != 0) return false;
    const int ver = h[3];
    const std::uint32_t size = ((h[6] & 0x7Fu) << 21) | ((h[7] & 0x7Fu) << 14) | ((h[8] & 0x7Fu) << 7) | (h[9] & 0x7Fu);
    if (size == 0 || size > (4u << 20)) return false;
    std::vector<unsigned char> b(size);
    if (std::fread(b.data(), 1, size, f) != size) return false;
    std::size_t i = 0;
    const std::size_t hs = ver == 2 ? 6 : 10;
    while (i + hs < size)
    {
        if (b[i] == 0) break;
        std::uint32_t fs;
        std::string id;
        if (ver == 2) { id.assign(reinterpret_cast<char *>(&b[i]), 3); fs = (b[i + 3] << 16) | (b[i + 4] << 8) | b[i + 5]; }
        else
        {
            id.assign(reinterpret_cast<char *>(&b[i]), 4);
            fs = ver == 4 ? ((b[i + 4] & 0x7Fu) << 21) | ((b[i + 5] & 0x7Fu) << 14) | ((b[i + 6] & 0x7Fu) << 7) | (b[i + 7] & 0x7Fu)
                          : (std::uint32_t(b[i + 4]) << 24) | (b[i + 5] << 16) | (b[i + 6] << 8) | b[i + 7];
        }
        if (fs == 0 || i + hs + fs > size) break;
        const unsigned char *p = &b[i + hs];
        if (id == "TPE1" || id == "TP1") t.artist = id3_text(p, fs);
        else if (id == "TIT2" || id == "TT2") t.title = id3_text(p, fs);
        else if (id == "TALB" || id == "TAL") t.album = id3_text(p, fs);
        i += hs + fs;
    }
    return !t.title.empty();
}

inline bool read_flac(FILE *f, Tags &t)
{
    unsigned char m[4];
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(m, 1, 4, f) != 4 || std::memcmp(m, "fLaC", 4) != 0) return false;
    for (int guard = 0; guard < 64; ++guard)
    {
        unsigned char bh[4];
        if (std::fread(bh, 1, 4, f) != 4) return false;
        const bool last = bh[0] & 0x80;
        const int type = bh[0] & 0x7F;
        const std::uint32_t len = (bh[1] << 16) | (bh[2] << 8) | bh[3];
        if (type == 4 && len < (1u << 20)) // VORBIS_COMMENT
        {
            std::vector<unsigned char> v(len);
            if (std::fread(v.data(), 1, len, f) != len) return false;
            auto le = [&](std::size_t o) { return o + 4 <= len ? std::uint32_t(v[o]) | (v[o + 1] << 8) | (v[o + 2] << 16) | (std::uint32_t(v[o + 3]) << 24) : 0u; };
            std::size_t o = 4 + le(0);
            const std::uint32_t n = le(o);
            o += 4;
            for (std::uint32_t k = 0; k < n && o + 4 <= len; ++k)
            {
                const std::uint32_t cl = le(o);
                o += 4;
                if (o + cl > len) break;
                const std::string c(reinterpret_cast<char *>(&v[o]), cl);
                o += cl;
                const std::size_t eq = c.find('=');
                if (eq == std::string::npos) continue;
                std::string key = c.substr(0, eq);
                for (char &ch : key) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
                if (key == "ARTIST" && t.artist.empty()) t.artist = c.substr(eq + 1);
                else if (key == "TITLE") t.title = c.substr(eq + 1);
                else if (key == "ALBUM") t.album = c.substr(eq + 1);
            }
            return !t.title.empty();
        }
        if (std::fseek(f, len, SEEK_CUR) != 0 || last) return false;
    }
    return false;
}

inline Tags read(const std::string &path)
{
    Tags t;
    if (FILE *f = std::fopen(path.c_str(), "rb"))
    {
        if (!read_id3(f, t)) { t = Tags(); read_flac(f, t); }
        std::fclose(f);
    }
    if (t.title.empty()) // "Artist - Title.ext"
    {
        std::string name = path.substr(path.find_last_of('/') + 1);
        const std::size_t d = name.find_last_of('.');
        if (d != std::string::npos) name.resize(d);
        const std::size_t sep = name.find(" - ");
        if (sep != std::string::npos) { t.artist = name.substr(0, sep); t.title = name.substr(sep + 3); }
        else t.title = name;
        // "01 Title" / "01. Title": drop the track number
        std::size_t k = 0;
        while (k < t.title.size() && t.title[k] >= '0' && t.title[k] <= '9') ++k;
        if (k > 0 && k < 4 && k < t.title.size() && (t.title[k] == ' ' || t.title[k] == '.' || t.title[k] == '-'))
            t.title = t.title.substr(t.title.find_first_not_of(" .-", k));
    }
    return t;
}

} // namespace music_tags
} // namespace psplay
