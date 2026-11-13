#pragma once
// v9.25: the icon (sce_sys/icon0.png) of a homebrew app inside a remote ZIP, fetched with HTTP Range requests:
// the last 64 KB (end of central directory + directory), then only the icon's bytes; inflated with zlib.
#include <curl/curl.h>
#include <zlib.h>
#include <cstdint>
#include <cstring>
#include <strings.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace psplay::zipicon
{
struct Buf
{
    std::vector<unsigned char> d;
    std::string range; // Content-Range header
    long code = 0;
};
inline std::size_t on_data(char *p, std::size_t s, std::size_t n, void *u)
{
    Buf *b = static_cast<Buf *>(u);
    if (b->d.size() + s * n > (8u << 20)) return 0; // never more than 8 MB
    b->d.insert(b->d.end(), p, p + s * n);
    return s * n;
}
inline std::size_t on_head(char *p, std::size_t s, std::size_t n, void *u)
{
    if (s * n > 14 && strncasecmp(p, "content-range:", 14) == 0)
        static_cast<Buf *>(u)->range.assign(p + 14, s * n - 14);
    return s * n;
}
inline bool get(const std::string &url, const std::string &range, Buf &b)
{
    CURL *c = curl_easy_init();
    if (!c) return false;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_RANGE, range.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PS Play");
    if (::access("/app0/assets/browser/res/ca-bundle.pem", R_OK) == 0)
        curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_head);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &b);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &b.code);
    curl_easy_cleanup(c);
    return rc == CURLE_OK && (b.code == 206 || b.code == 200);
}
inline std::uint32_t le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t(p[3]) << 24); }
inline std::uint16_t le16(const unsigned char *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
inline bool ends_with_icon(const char *n, std::size_t len)
{
    static const char k[] = "sce_sys/icon0.png";
    const std::size_t kl = sizeof k - 1;
    return len >= kl && strncasecmp(n + len - kl, k, kl) == 0;
}
// png = the icon bytes; false + err when the ZIP has none or a request fails
inline bool fetch(const std::string &url, std::vector<unsigned char> &png, std::string &err)
{
    Buf t;
    if (!get(url, "-65536", t))
    {
        /* v9.63: GitHub release storage answers 501 to suffix ranges - ask the size (bytes=0-0), then an explicit range */
        Buf h;
        long long total = 0;
        if (get(url, "0-0", h))
        {
            const std::size_t sl = h.range.rfind('/');
            if (sl != std::string::npos) total = std::atoll(h.range.c_str() + sl + 1);
        }
        t = Buf();
        if (total <= 0 || !get(url, std::to_string(total > 65536 ? total - 65536 : 0) + "-" + std::to_string(total - 1), t))
        { err = "tail request failed (HTTP " + std::to_string(t.code) + ")"; return false; }
    }
    unsigned long long total = 0;
    if (t.code == 200) total = t.d.size(); // the server sent the whole file
    else if (const char *sl = std::strchr(t.range.c_str(), '/')) total = std::strtoull(sl + 1, nullptr, 10);
    if (total < t.d.size() || t.d.size() < 22) { err = "no size"; return false; }
    const unsigned long long tail0 = total - t.d.size();
    long e = -1;
    for (long i = static_cast<long>(t.d.size()) - 22; i >= 0; --i)
        if (le32(&t.d[static_cast<std::size_t>(i)]) == 0x06054b50u) { e = i; break; }
    if (e < 0) { err = "not a ZIP"; return false; }
    const std::uint32_t cd_size = le32(&t.d[static_cast<std::size_t>(e) + 12]), cd_off = le32(&t.d[static_cast<std::size_t>(e) + 16]);
    std::vector<unsigned char> cdv;
    const unsigned char *cd = nullptr;
    if (cd_off >= tail0 && cd_off + cd_size <= total)
        cd = &t.d[static_cast<std::size_t>(cd_off - tail0)];
    else
    {
        Buf b;
        if (!get(url, std::to_string(cd_off) + "-" + std::to_string(cd_off + cd_size - 1), b) || b.d.size() < cd_size) { err = "directory"; return false; }
        cdv.swap(b.d);
        cd = cdv.data();
    }
    for (std::uint32_t p = 0; p + 46 <= cd_size;)
    {
        if (le32(cd + p) != 0x02014b50u) break;
        const std::uint16_t method = le16(cd + p + 10), nl = le16(cd + p + 28), xl = le16(cd + p + 30), cl = le16(cd + p + 32);
        const std::uint32_t csz = le32(cd + p + 20), usz = le32(cd + p + 24), lho = le32(cd + p + 42);
        if (p + 46 + nl > cd_size) break;
        if (ends_with_icon(reinterpret_cast<const char *>(cd + p + 46), nl))
        {
            if (usz == 0 || usz > (4u << 20) || (method != 0 && method != 8)) { err = "icon too big or packed oddly"; return false; }
            Buf h;
            if (!get(url, std::to_string(lho) + "-" + std::to_string(lho + 29), h) || h.d.size() < 30 || le32(h.d.data()) != 0x04034b50u)
            { err = "local header"; return false; }
            const unsigned long long d0 = lho + 30ull + le16(&h.d[26]) + le16(&h.d[28]);
            Buf d;
            if (!get(url, std::to_string(d0) + "-" + std::to_string(d0 + csz - 1), d) || d.d.size() < csz) { err = "icon data"; return false; }
            png.assign(usz, 0);
            if (method == 0)
                png.assign(d.d.begin(), d.d.begin() + csz);
            else
            {
                z_stream zs{};
                if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { err = "zlib"; return false; }
                zs.next_in = d.d.data(); zs.avail_in = csz; zs.next_out = png.data(); zs.avail_out = usz;
                const int zr = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (zr != Z_STREAM_END) { err = "inflate"; return false; }
            }
            if (png.size() < 8 || std::memcmp(png.data(), "\x89PNG", 4) != 0) { err = "not a PNG"; return false; }
            return true;
        }
        p += 46u + nl + xl + cl;
    }
    err = "no sce_sys/icon0.png in the ZIP";
    return false;
}
} // namespace psplay::zipicon
