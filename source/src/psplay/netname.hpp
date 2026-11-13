// b100: the name this console shows on the network - DLNA, AirPlay, Miracast, YouTube Cast, Plex
// (Settings > Network > Receivers > "Name of the console on the network"; /data/ps_play/config/net_name.txt)
#pragma once
#include <cstdio>
#include <mutex>
#include <string>
#include <sys/stat.h>

namespace psplay
{
inline const char *net_name_file() { return "/data/ps_play/config/net_name.txt"; }
inline std::string net_name()
{
    static std::mutex mx;
    static std::string cached;
    static long long mt = -2;
    std::lock_guard<std::mutex> lk(mx);
    struct stat st {};
    const long long m = ::stat(net_name_file(), &st) == 0 ? static_cast<long long>(st.st_mtime) : -1;
    if (m != mt)
    {   // read again only when the file changed; XML-safe (it goes into UPnP / DIAL descriptions), at most 40 bytes
        mt = m;
        cached.clear();
        if (FILE *f = std::fopen(net_name_file(), "rb"))
        {
            char b[128] = {0};
            if (std::fgets(b, sizeof b, f))
                for (const char *p = b; *p && cached.size() < 40; ++p)
                    if (static_cast<unsigned char>(*p) >= 32 && *p != '<' && *p != '>' && *p != '&' && *p != '"') cached += *p;
            std::fclose(f);
        }
        while (!cached.empty() && cached.back() == ' ') cached.pop_back();
    }
    return cached.empty() ? std::string("PS5 (PS Play)") : cached;
}
} // namespace psplay
