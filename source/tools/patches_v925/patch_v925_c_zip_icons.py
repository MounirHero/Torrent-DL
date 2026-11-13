# v9.25 (c): Homebrew evoX - the app's own icon instead of the author's GitHub picture (user). The catalog has no
#  pictures; every app is a ZIP whose sce_sys/icon0.png IS the icon. With HTTP Range requests (GitHub release files
#  support them) only the ZIP's last 64 KB (central directory) and that one file are downloaded - a few KB per app,
#  not the whole ZIP. Same libcurl + CA list as the browser (probe 6: works). Background thread, one app at a time,
#  cached in <data>/cache/zipicons; each found icon replaces the poster live (the Shop grid reads posters at draw
#  time); an app without icon0.png keeps the author picture.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
save('src/psplay/zip_icon.hpp', r'''#pragma once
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
    if (!get(url, "-65536", t)) { err = "tail request failed (HTTP " + std::to_string(t.code) + ")"; return false; }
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
''')
p = load('src/concepts/psplay.cpp')
inc = '#include "psplay/ns_probe.hpp" // v9.14\n'
p = rep(p, inc, inc + '#include "psplay/zip_icon.hpp" // v9.25\n')
p = rep(p, '''    ui::ListView shs_list_;                   // v9.17: Shop settings page''', '''    ui::ListView shs_list_;                   // v9.17: Shop settings page
    std::mutex zi_mx_;                        // v9.25: evoX app icons from their ZIPs (url -> local png, "" = none)
    std::map<std::string, std::string> zi_done_;
    std::atomic<int> zi_ver_{0};
    int zi_seen_ = -1;
    bool zi_started_ = false;''')
p = rep(p, '''    void shop_poll()
    {''', '''    // v9.25: Homebrew evoX - the app icons inside the ZIPs, in the background, applied to the posters as they arrive
    void zi_tick()
    {
        if (!shop_is_evox() || shop_items_.empty())
            return;
        if (!zi_started_)
        {
            zi_started_ = true;
            std::vector<std::string> urls;
            for (const StoreItem &it : shop_items_)
                if (it.url.size() > 4 && psplay::catalog::lower(it.url.substr(it.url.size() - 4)) == ".zip") urls.push_back(it.url);
            const std::string dir = psplay::data_root() + "/cache/zipicons";
            std::thread([this, urls, dir] {
                psplay::log::thread_enter("zip_icons");
                ::mkdir((psplay::data_root() + "/cache").c_str(), 0777);
                ::mkdir(dir.c_str(), 0777);
                int found = 0, cached = 0;
                for (const std::string &u : urls)
                {
                    std::uint64_t hsh = 1469598103934665603ull;
                    for (unsigned char ch : u) { hsh ^= ch; hsh *= 1099511628211ull; }
                    char nm[40];
                    std::snprintf(nm, sizeof nm, "/%016llx.png", static_cast<unsigned long long>(hsh));
                    const std::string path = dir + nm;
                    std::string res;
                    struct stat st;
                    if (::stat(path.c_str(), &st) == 0 && st.st_size > 8) { res = path; ++cached; }
                    else if (::stat((path + ".none").c_str(), &st) != 0)
                    {
                        std::vector<unsigned char> png;
                        std::string err;
                        if (psplay::zipicon::fetch(u, png, err))
                        {
                            if (FILE *f = std::fopen(path.c_str(), "wb")) { std::fwrite(png.data(), 1, png.size(), f); std::fclose(f); res = path; ++found; }
                        }
                        else
                        {
                            PPL_I("shop", "zip icon: %s - %s", psplay::redact_url(u).c_str(), err.c_str());
                            if (FILE *f = std::fopen((path + ".none").c_str(), "wb")) std::fclose(f); // do not ask again
                        }
                    }
                    {
                        std::lock_guard<std::mutex> lk(zi_mx_);
                        zi_done_[u] = res;
                    }
                    zi_ver_.fetch_add(1);
                }
                PPL_I("shop", "zip icons: %d downloaded, %d from cache, %zu apps", found, cached, urls.size());
            }).detach();
        }
        const int v = zi_ver_.load();
        if (v == zi_seen_)
            return;
        zi_seen_ = v;
        std::lock_guard<std::mutex> lk(zi_mx_);
        auto apply = [this](std::vector<StoreItem> &items) {
            for (StoreItem &it : items)
            {
                const auto f = zi_done_.find(it.url);
                if (f != zi_done_.end() && !f->second.empty()) it.poster = f->second;
            }
        };
        apply(shop_items_); // the grid reads posters while drawing - no rebuild
        const auto m = shop_mem_.find(shop_cur_url_);
        if (m != shop_mem_.end()) apply(m->second);
    }
    void shop_poll()
    {
        zi_tick(); // v9.25''')
save('src/concepts/psplay.cpp', p)
print('patch_v925_c_zip_icons: ok')
