// PS Play v10.02 - Manga (kind "manga"): MangaDex's public API (api.mangadex.org - free, no key, no account needed to read).
//   ""             grid sections: Popular, Latest updates, Top rated (+ Search in the Menu section)
//   mg:q:<text>    search results (grid)
//   mg:m:<id>      that manga's chapters in your language (else English), oldest first
//   mg:c:<id>      the chapter's pages (type "Page") -> PS Play's reader, book view included
// Covers: uploads.mangadex.org/covers/<manga>/<file>.256.jpg. Pages: at-home server (data-saver quality on request).
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/i18n.hpp"
#include "psplay/region.hpp"
#include "psplay/url_auth.hpp"

#include <sys/stat.h>
#include <cstdio>

#include <string>
#include <cstring>
#include <ctime>
#include <vector>

namespace psplay
{
namespace ms
{
namespace manga
{
inline const char *kApi = "https://api.mangadex.org";
// v10.02: "[" and "]" percent-encoded - the console's HTTP client sent them raw and the request failed (no connection)
inline std::string mdx(std::string u)
{
    std::string o;
    for (char c : u) { if (c == '[') o += "%5B"; else if (c == ']') o += "%5D"; else o += c; }
    return o;
}
inline const std::string &ua_hdr()
{
    static const std::string h = "User-Agent: PSPlay/10.02 (PS5 homebrew media player)\r\nAccept: application/json\r\n";
    return h;
}
// v1.005: the cover server answers image requests only from a browser-like client coming from mangadex.org (the covers
// stayed empty). Registered once: every http_get to uploads.mangadex.org (the picture cache included) adds them.
inline void register_cover_headers()
{
    static bool done = false;
    if (done) return;
    done = true;
    url_auth::set("https://uploads.mangadex.org/",
                  "Referer: https://mangadex.org/\r\n"
                  "User-Agent: Mozilla/5.0 (PlayStation; PlayStation 5/9.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.0 Safari/605.1.15\r\n"
                  "Accept: image/jpeg,image/png,image/*;q=0.8");
}
inline std::string title_of(const cJSON *attr)
{
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(attr, "title");
    if (const cJSON *en = cJSON_GetObjectItemCaseSensitive(t, "en"); cJSON_IsString(en)) return en->valuestring;
    for (const cJSON *c = t ? t->child : nullptr; c; c = c->next)
        if (cJSON_IsString(c)) return c->valuestring;
    return "?";
}
// a page of manga as grid items of a section
inline bool manga_grid(const std::string &query, const char *section, std::vector<Item> &out, std::string &err, int offset = 0)
{
    register_cover_headers();
    std::string body;
    const std::string url = std::string(kApi) + "/manga?limit=100&offset=" + std::to_string(offset) + // v1.005: 100 (the API's max), paged
                            "&includes[]=cover_art&contentRating[]=safe&contentRating[]=suggestive"
                            "&hasAvailableChapters=true" + query;
    const int st = api_req("GET", mdx(url), ua_hdr(), "", body, 4 << 20);
    if (st != 200) { err = "MangaDex HTTP " + std::to_string(st); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(r, "data");
    for (int i = 0; cJSON_IsArray(data) && i < cJSON_GetArraySize(data); ++i)
    {
        const cJSON *m = cJSON_GetArrayItem(data, i);
        const std::string id = js(m, "id");
        const cJSON *attr = cJSON_GetObjectItemCaseSensitive(m, "attributes");
        std::string cover;
        const cJSON *rel = cJSON_GetObjectItemCaseSensitive(m, "relationships");
        for (int k = 0; cJSON_IsArray(rel) && k < cJSON_GetArraySize(rel); ++k)
        {
            const cJSON *x = cJSON_GetArrayItem(rel, k);
            if (js(x, "type") == "cover_art")
            {
                const std::string fn = js(cJSON_GetObjectItemCaseSensitive(x, "attributes"), "fileName");
                if (!fn.empty()) cover = "https://uploads.mangadex.org/covers/" + id + "/" + fn + ".256.jpg";
            }
        }
        Item it;
        it.id = "mg:m:" + id;
        it.title = title_of(attr);
        it.image = cover;
        it.year = js(attr, "year");
        it.type = "Series";
        it.folder = true;
        it.section = L(section);
        if (const cJSON *d = cJSON_GetObjectItemCaseSensitive(attr, "description"))
            if (const cJSON *en = cJSON_GetObjectItemCaseSensitive(d, "en"); cJSON_IsString(en)) it.overview = en->valuestring;
        out.push_back(std::move(it));
    }
    const int got = cJSON_IsArray(data) ? cJSON_GetArraySize(data) : 0;
    const int total = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(r, "total")) ? cJSON_GetObjectItemCaseSensitive(r, "total")->valueint : 0;
    cJSON_Delete(r);
    if (got == 100 && offset + 100 < std::min(total, 10000)) // v1.005: "More..." - the next page of this list (MangaDex caps offsets at 10000)
    {
        Item more;
        // v1.005 b39: inside a single list (an opened section, search results) the next page is APPENDED by itself ("more:");
        // on the sectioned home it still opens that section's list
        const bool single = std::strcmp(section, "More...") == 0 || std::strcmp(section, "Results") == 0;
        more.id = std::string(single ? "more:" : "") + "mg:p:" + std::to_string(offset + 100) + ":" + query;
        more.title = L("More...");
        more.sub = std::to_string(offset + 101) + "-" + std::to_string(std::min(total, offset + 200)) + " / " + std::to_string(total);
        more.folder = true;
        more.type = "Series";
        more.section = L(section);
        out.push_back(std::move(more));
    }
    return true;
}
// ---- v1.005: MANGA Plus (the chapters MangaDex links to mangaplus.shueisha.co.jp) ----
// The web viewer API answers protobuf; each page has an image URL and a hex XOR key (the image is encrypted).
// No schema compiled in: the reply is walked and every message holding a URL (field 1) and a long hex key (field 5) is a page.
inline bool pb_varint(const std::uint8_t *&p, const std::uint8_t *e, std::uint64_t &v)
{
    v = 0;
    for (int sh = 0; p < e && sh < 64; sh += 7) { const std::uint8_t b = *p++; v |= std::uint64_t(b & 0x7F) << sh; if (!(b & 0x80)) return true; }
    return false;
}
inline bool pb_walk(const std::uint8_t *p, const std::uint8_t *e, int depth, std::vector<std::pair<std::string, std::string>> &pages)
{
    if (depth > 12) return false;
    std::string url, key;
    while (p < e)
    {
        std::uint64_t tag;
        if (!pb_varint(p, e, tag)) return false;
        const int wt = int(tag & 7), fn = int(tag >> 3);
        if (fn == 0) return false;
        if (wt == 0) { std::uint64_t v; if (!pb_varint(p, e, v)) return false; }
        else if (wt == 1) { if (e - p < 8) return false; p += 8; }
        else if (wt == 5) { if (e - p < 4) return false; p += 4; }
        else if (wt == 2)
        {
            std::uint64_t n;
            if (!pb_varint(p, e, n) || n > std::uint64_t(e - p)) return false;
            const std::uint8_t *q = p;
            p += n;
            const std::string str(reinterpret_cast<const char *>(q), std::size_t(n));
            if (fn == 1 && str.rfind("http", 0) == 0) url = str;
            else if (fn == 5 && n >= 32 && str.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) key = str;
            else if (n > 2) { std::vector<std::pair<std::string, std::string>> sub; if (pb_walk(q, q + n, depth + 1, sub)) pages.insert(pages.end(), sub.begin(), sub.end()); }
        }
        else return false;
    }
    if (!url.empty() && !key.empty()) pages.push_back({url, key});
    return true;
}
inline bool mangaplus_pages(const std::string &chapter, std::vector<Item> &out, std::string &err)
{
    std::string body;
    // v1.005 b39: the parameters and headers today's clients send (the bare request got HTTP 200 with an error message and
    // no pages): reading flags, viewer mode, Origin and a random SESSION-TOKEN
    const std::string url = "https://jumpg-webapi.tokyo-cdn.com/api/manga_viewer?chapter_id=" + chapter +
                            "&split=yes&img_quality=high&ticket_reading=no&free_reading=yes&subscription_reading=no&viewer_mode=horizontal";
    char tok[40];
    {
        unsigned r[4] = {0, 0, 0, 0};
        if (FILE *u = std::fopen("/dev/urandom", "rb")) { if (std::fread(r, 1, sizeof r, u) != sizeof r) r[0] = static_cast<unsigned>(std::time(nullptr)); std::fclose(u); }
        else r[0] = static_cast<unsigned>(std::time(nullptr));
        std::snprintf(tok, sizeof tok, "%08x-%04x-4%03x-a%03x-%04x%08x", r[0], r[1] & 0xFFFF, (r[1] >> 16) & 0xFFF, r[2] & 0xFFF, (r[2] >> 16) & 0xFFFF, r[3]);
    }
    const int st = api_req("GET", url, std::string("User-Agent: Mozilla/5.0\r\nReferer: https://mangaplus.shueisha.co.jp/\r\n"
                                                   "Origin: https://mangaplus.shueisha.co.jp\r\nSESSION-TOKEN: ") + tok + "\r\n", "", body, 4 << 20);
    std::vector<std::pair<std::string, std::string>> pages;
    if (st == 200) pb_walk(reinterpret_cast<const std::uint8_t *>(body.data()), reinterpret_cast<const std::uint8_t *>(body.data()) + body.size(), 0, pages);
    if (pages.empty())
    {   // v1.005 b39: the server's own words (its error message is readable text inside the protobuf) instead of "HTTP 200"
        std::string said, run;
        for (unsigned char ch : body)
        {
            if (ch >= 32 && ch < 127) run += static_cast<char>(ch);
            else { if (run.size() >= 12 && said.size() < 160) said += (said.empty() ? "" : " / ") + run; run.clear(); }
        }
        if (run.size() >= 12 && said.size() < 160) said += (said.empty() ? "" : " / ") + run;
        err = std::string(L("MANGA Plus: chapter not available")) + (said.empty() ? " (HTTP " + std::to_string(st) + ")" : ": " + said.substr(0, 160));
        return false;
    }
    const std::string dir = std::string("/data/ps_play/cache/mangaplus/") + chapter;
    ::mkdir("/data/ps_play/cache", 0777);
    ::mkdir("/data/ps_play/cache/mangaplus", 0777);
    ::mkdir(dir.c_str(), 0777);
    for (std::size_t i = 0; i < pages.size(); ++i)
    {
        const std::string f = dir + "/" + std::to_string(i + 1) + ".jpg";
        struct stat stt {};
        if (::stat(f.c_str(), &stt) != 0 || stt.st_size < 256) // not cached yet: download + decrypt
        {
            std::string img;
            if (api_req("GET", pages[i].first, "User-Agent: Mozilla/5.0\r\n", "", img, 16 << 20) != 200 || img.empty()) continue;
            std::vector<std::uint8_t> k;
            for (std::size_t j = 0; j + 1 < pages[i].second.size(); j += 2) k.push_back(std::uint8_t(std::strtol(pages[i].second.substr(j, 2).c_str(), nullptr, 16)));   // v1.005 b38: not std::stoi - with -fno-exceptions a non-hex pair aborted the app
            if (!k.empty()) for (std::size_t j = 0; j < img.size(); ++j) img[j] = char(std::uint8_t(img[j]) ^ k[j % k.size()]);
            if (FILE *o = std::fopen(f.c_str(), "wb")) { std::fwrite(img.data(), 1, img.size(), o); std::fclose(o); }
        }
        Item it;
        it.type = "Page";
        it.title = std::to_string(i + 1);
        it.play = f;
        out.push_back(std::move(it));
    }
    if (out.empty()) { err = L("MANGA Plus: the pages could not be downloaded"); return false; }
    return true;
}
inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    if (node.empty())
    {
        out.push_back(act_item("mg:search", L("Search a manga")));
        std::string e;
        manga_grid("&order[followedCount]=desc", "Popular", out, e);
        manga_grid("&order[latestUploadedChapter]=desc", "Latest updates", out, e);
        manga_grid("&order[rating]=desc", "Top rated", out, e);
        if (out.size() <= 1) { err = e.empty() ? L("MangaDex not reachable") : e; return false; }
        return true;
    }
    if (node.rfind("mg:p:", 0) == 0) // v1.005: "More..." - mg:p:<offset>:<query>
    {
        const std::string rest = node.substr(5);
        const std::size_t c = rest.find(':');
        if (c == std::string::npos) { err = "bad node"; return false; }
        const std::string q = rest.substr(c + 1);   // v1.005 b39: search pages keep the "Results" section when appended
        return manga_grid(q, q.find("&title=") != std::string::npos ? "Results" : "More...", out, err, std::atoi(rest.substr(0, c).c_str()));
    }
    if (node.rfind("mp:c:", 0) == 0) return mangaplus_pages(node.substr(5), out, err); // v1.005: a MANGA Plus chapter
    if (node.rfind("mg:q:", 0) == 0) return manga_grid("&title=" + urlenc(node.substr(5)) + "&order[relevance]=desc", "Results", out, err);
    if (node.rfind("mg:m:", 0) == 0) // chapters: your language, else English
    {
        const std::string id = node.substr(5);
        for (const std::string lang : {region::lang(), std::string("en")})
        {
            for (int off = 0; off < 2000; off += 500) // v1.005: paged - long series have more than 500 chapters
            {
            const std::string url = std::string(kApi) + "/manga/" + id + "/feed?limit=500&offset=" + std::to_string(off) +
                                    "&order[volume]=asc&order[chapter]=asc"
                                    "&translatedLanguage[]=" + lang + "&contentRating[]=safe&contentRating[]=suggestive";
            if (api_req("GET", mdx(url), ua_hdr(), "", body, 8 << 20) != 200) break;
            cJSON *r = cJSON_Parse(body.c_str());
            const int page_n = cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(r, "data")) ? cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(r, "data")) : 0;
            const cJSON *data = cJSON_GetObjectItemCaseSensitive(r, "data");
            for (int i = 0; cJSON_IsArray(data) && i < cJSON_GetArraySize(data); ++i)
            {
                const cJSON *c = cJSON_GetArrayItem(data, i);
                const cJSON *a = cJSON_GetObjectItemCaseSensitive(c, "attributes");
                std::string mp_id; // v1.005: a chapter hosted on MANGA Plus - read through its viewer API (was skipped)
                if (const cJSON *xu = cJSON_GetObjectItemCaseSensitive(a, "externalUrl"); cJSON_IsString(xu))
                {
                    const std::string ext = xu->valuestring;
                    const std::size_t v = ext.find("mangaplus.shueisha.co.jp/viewer/");
                    if (v == std::string::npos) continue; // another site: nothing to read here
                    mp_id = ext.substr(v + 32);
                    mp_id = mp_id.substr(0, mp_id.find_first_not_of("0123456789"));
                    if (mp_id.empty()) continue;
                }
                Item it;
                it.id = mp_id.empty() ? "mg:c:" + js(c, "id") : "mp:c:" + mp_id;
                const std::string ch = js(a, "chapter"), ti = js(a, "title"), vol = js(a, "volume");
                it.title = std::string(L("Chapter ")) + (ch.empty() ? "?" : ch) + (ti.empty() ? "" : "  \xC2\xB7  " + ti);
                it.sub = (vol.empty() ? std::string() : std::string(L("Volume ")) + vol + "  \xC2\xB7  ") +
                         (mp_id.empty() ? js(a, "pages") + L(" pages") : std::string("MANGA Plus")) + "  \xC2\xB7  " + lang;
                it.folder = true;
                it.type = "Book";
                out.push_back(std::move(it));
            }
            cJSON_Delete(r);
            if (page_n < 500) break; // the last page of the feed
            }
            if (!out.empty()) return true;
        }
        err = L("no chapters to read here (MangaDex links them to another site, or not in your language)");
        return false;
    }
    if (node.rfind("mg:c:", 0) == 0) // the pages
    {
        if (api_req("GET", mdx(std::string(kApi) + "/at-home/server/" + node.substr(5)), ua_hdr(), "", body, 1 << 20) != 200) { err = L("chapter not available"); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string base = js(r, "baseUrl");
        const cJSON *ch = cJSON_GetObjectItemCaseSensitive(r, "chapter");
        const std::string hash = js(ch, "hash");
        const cJSON *files = cJSON_GetObjectItemCaseSensitive(ch, "data");
        for (int i = 0; cJSON_IsArray(files) && i < cJSON_GetArraySize(files); ++i)
        {
            const cJSON *f = cJSON_GetArrayItem(files, i);
            if (!cJSON_IsString(f)) continue;
            Item it;
            it.type = "Page";
            it.title = std::to_string(i + 1);
            it.play = base + "/data/" + hash + "/" + f->valuestring;
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) { err = L("chapter not available"); return false; }
        return true;
    }
    err = "unknown node";
    return false;
}
} // namespace manga
} // namespace ms
} // namespace psplay
