// PS Play 3.0 - lettore ZIP minimale: elenca ed estrae (stored + deflate).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "zlib/zlib.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{

struct ZipEntry
{
    std::string name;
    std::uint32_t method = 0;
    std::uint32_t comp_size = 0;
    std::uint32_t size = 0;
    std::uint32_t local_off = 0;
    bool is_dir = false;
};

inline std::uint16_t rd16(const unsigned char *p)
{
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint32_t rd32(const unsigned char *p)
{
    return static_cast<std::uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) |
                                      (static_cast<std::uint32_t>(p[3]) << 24));
}

// Legge il central directory. Ritorna false se non e' uno zip valido.
inline bool zip_list(const char *path, std::vector<ZipEntry> &out)
{
    out.clear();
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long total = std::ftell(f);
    if (total < 22)
    {
        std::fclose(f);
        return false;
    }
    // cerca End Of Central Directory negli ultimi 64KB
    const long tail = total < 66000 ? total : 66000;
    std::vector<unsigned char> buf(static_cast<std::size_t>(tail));
    std::fseek(f, total - tail, SEEK_SET);
    std::fread(buf.data(), 1, buf.size(), f);
    long eocd = -1;
    for (long i = tail - 22; i >= 0; --i)
        if (rd32(&buf[static_cast<std::size_t>(i)]) == 0x06054b50)
        {
            eocd = i;
            break;
        }
    if (eocd < 0)
    {
        std::fclose(f);
        return false;
    }
    const std::uint16_t count = rd16(&buf[static_cast<std::size_t>(eocd + 10)]);
    const std::uint32_t cd_off = rd32(&buf[static_cast<std::size_t>(eocd + 16)]);
    std::fseek(f, static_cast<long>(cd_off), SEEK_SET);
    for (int i = 0; i < count; ++i)
    {
        unsigned char hdr[46];
        if (std::fread(hdr, 1, 46, f) != 46 || rd32(hdr) != 0x02014b50)
            break;
        ZipEntry e;
        e.method = rd16(hdr + 10);
        e.comp_size = rd32(hdr + 20);
        e.size = rd32(hdr + 24);
        e.local_off = rd32(hdr + 42);
        const std::uint16_t nlen = rd16(hdr + 28);
        const std::uint16_t elen = rd16(hdr + 30);
        const std::uint16_t clen = rd16(hdr + 32);
        char name[1024];
        if (std::fread(name, 1, nlen < 1023 ? nlen : 1023, f) == 0)
            break;
        name[nlen < 1023 ? nlen : 1023] = 0;
        e.name = name;
        e.is_dir = !e.name.empty() && e.name.back() == '/';
        std::fseek(f, static_cast<long>(elen + clen), SEEK_CUR);
        out.push_back(std::move(e));
    }
    std::fclose(f);
    return true;
}

// Estrae una singola entry. `dest_dir` deve esistere.
inline bool zip_extract_one(FILE *f, const ZipEntry &e, const std::string &dest)
{
    unsigned char lhdr[30];
    std::fseek(f, static_cast<long>(e.local_off), SEEK_SET);
    if (std::fread(lhdr, 1, 30, f) != 30 || rd32(lhdr) != 0x04034b50)
        return false;
    const std::uint16_t nlen = rd16(lhdr + 26);
    const std::uint16_t elen = rd16(lhdr + 28);
    std::fseek(f, static_cast<long>(nlen + elen), SEEK_CUR);

    FILE *out = std::fopen(dest.c_str(), "wb");
    if (!out)
        return false;
    bool ok = true;
    if (e.method == 0) // stored
    {
        std::vector<unsigned char> buf(e.comp_size);
        if (std::fread(buf.data(), 1, buf.size(), f) == buf.size())
            std::fwrite(buf.data(), 1, buf.size(), out);
        else
            ok = false;
    }
    else if (e.method == 8) // deflate raw
    {
        std::vector<unsigned char> comp(e.comp_size);
        if (std::fread(comp.data(), 1, comp.size(), f) != comp.size())
            ok = false;
        else
        {
            z_stream zs {};
            if (inflateInit2(&zs, -15) == Z_OK)
            {
                std::vector<unsigned char> plain(65536);
                zs.next_in = comp.data();
                zs.avail_in = static_cast<uInt>(comp.size());
                int rc;
                do
                {
                    zs.next_out = plain.data();
                    zs.avail_out = static_cast<uInt>(plain.size());
                    rc = inflate(&zs, Z_NO_FLUSH);
                    if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR)
                    {
                        ok = false;
                        break;
                    }
                    const std::size_t produced = plain.size() - zs.avail_out;
                    std::fwrite(plain.data(), 1, produced, out);
                } while (rc != Z_STREAM_END && zs.avail_in > 0);
                inflateEnd(&zs);
            }
            else
            {
                ok = false;
            }
        }
    }
    else
    {
        ok = false;
    }
    std::fclose(out);
    return ok;
}

// Estrae tutto lo zip in dest_dir (crea sottocartelle). Ritorna i file estratti.
inline int zip_extract_all(const char *path, const char *dest_dir,
                           void (*progress)(int, int, void *) = nullptr,
                           void *progress_arg = nullptr)
{
    std::vector<ZipEntry> entries;
    if (!zip_list(path, entries))
        return -1;
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return -1;
    int done = 0, extracted = 0;
    for (const ZipEntry &e : entries)
    {
        std::string dest = std::string(dest_dir) + "/" + e.name;
        if (e.is_dir)
        {
            ::mkdir(dest.c_str(), 0755);
        }
        else
        {
            // crea i livelli intermedi
            for (std::size_t i = 0; i < dest.size(); ++i)
                if (dest[i] == '/' && i > 1)
                {
                    dest[i] = 0;
                    ::mkdir(dest.c_str(), 0755);
                    dest[i] = '/';
                }
            if (zip_extract_one(f, e, dest))
                ++extracted;
        }
        ++done;
        if (progress)
            progress(done, static_cast<int>(entries.size()), progress_arg);
    }
    std::fclose(f);
    return extracted;
}

} // namespace psplay
