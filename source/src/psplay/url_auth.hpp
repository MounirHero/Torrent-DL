// PS Play v10.02 - extra request headers for URLs that need them (Authorization: Bearer for Google Drive files,
// x-api-key for Immich pictures...). A service registers "URL prefix -> header line(s)"; http_get() (covers, photos)
// and the player's libcurl reader (CurlIO) add the header to every request whose URL starts with that prefix.
#pragma once

#include <map>
#include <mutex>
#include <string>

namespace psplay
{
namespace url_auth
{
inline std::mutex &mx() { static std::mutex m; return m; }
inline std::map<std::string, std::string> &table() { static std::map<std::string, std::string> t; return t; }
// header: "Name: value" (no CRLF needed); empty removes the prefix
inline void set(const std::string &prefix, const std::string &header)
{
    std::lock_guard<std::mutex> lk(mx());
    if (header.empty()) table().erase(prefix);
    else table()[prefix] = header;
}
// the header for this URL (longest matching prefix), "" when none
inline std::string get(const std::string &url)
{
    std::lock_guard<std::mutex> lk(mx());
    std::string best_p, best_h;
    for (const auto &e : table())
        if (url.compare(0, e.first.size(), e.first) == 0 && e.first.size() > best_p.size()) { best_p = e.first; best_h = e.second; }
    return best_h;
}

// v10.02: streams encrypted at rest (MEGA): AES-128-CTR key and 8-byte nonce for one download URL. The player's
// libcurl reader decrypts every byte by its absolute offset; MEGA servers take the byte range as a "/start-end"
// URL suffix, so the size is kept too.
struct Ctr
{
    unsigned char key[16];
    unsigned char nonce[8];
    long long size = 0;
};
inline std::map<std::string, Ctr> &ctr_table() { static std::map<std::string, Ctr> t; return t; }
inline void set_ctr(const std::string &url, const Ctr &c)
{
    std::lock_guard<std::mutex> lk(mx());
    if (ctr_table().size() > 64) ctr_table().clear();
    ctr_table()[url] = c;
}
inline bool get_ctr(const std::string &url, Ctr &out)
{
    std::lock_guard<std::mutex> lk(mx());
    const auto it = ctr_table().find(url);
    if (it == ctr_table().end()) return false;
    out = it->second;
    return true;
}
} // namespace url_auth
} // namespace psplay
