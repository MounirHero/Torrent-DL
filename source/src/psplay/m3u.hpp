// PS Play 3.0 - parser playlist M3U/M3U8 per la pagina IPTV.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace psplay
{

struct M3uChannel
{
    std::string name;
    std::string group;
    std::string logo;
    std::string url;
    std::string tvg_id{}; // v7.9: chiave XMLTV per la guida programmi
};

inline std::string m3u_attr(const std::string &line, const char *key)
{
    const std::string pattern = std::string(key) + "=\"";
    const std::size_t at = line.find(pattern);
    if (at == std::string::npos)
        return "";
    const std::size_t begin = at + pattern.size();
    const std::size_t end = line.find('"', begin);
    return end == std::string::npos ? "" : line.substr(begin, end - begin);
}

// Legge un file .m3u/.m3u8 e ritorna i canali. Max 2000 per sicurezza.
inline std::vector<M3uChannel> m3u_load(const char *path)
{
    std::vector<M3uChannel> out;
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return out;
    char line[4096];
    M3uChannel pending;
    bool has_pending = false;
    while (std::fgets(line, sizeof(line), f) && out.size() < 2000)
    {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        if (s.rfind("#EXTINF:", 0) == 0)
        {
            pending = M3uChannel{};
            pending.group = m3u_attr(s, "group-title");
            pending.logo = m3u_attr(s, "tvg-logo");
            pending.tvg_id = m3u_attr(s, "tvg-id");
            const std::size_t comma = s.rfind(',');
            pending.name = comma == std::string::npos ? "Canale" : s.substr(comma + 1);
            has_pending = true;
        }
        else if (!s.empty() && s[0] != '#' && has_pending)
        {
            pending.url = s;
            if (pending.group.empty())
                pending.group = "Generale";
            out.push_back(pending);
            has_pending = false;
        }
    }
    std::fclose(f);
    return out;
}

} // namespace psplay
