// PS Play v10.02 - reading on the media-server framework. Opening a book returns its pages as items of type
// "Page" (an image URL or a local file) or "TextPage" (text in .overview); the UI then switches to the reader.
//   "komga":  Komga (Basic auth): libraries, series, books, Keep reading, On deck, search; pages rendered by the
//             server (comics, manga and PDF); progress saved with PATCH read-progress.
//   "kavita": Kavita (API key in the password field -> JWT): libraries, series, volumes/chapters, search; pages from
//             /api/Reader/image with the key; progress saved with /api/Reader/progress.
//   "opds":   any OPDS catalogue - Calibre-Web (/opds), Kavita, Komga, others: navigation feeds; books through the
//             page-streaming extension when offered, else CBZ (pages extracted) or EPUB (text extracted, paginated).
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/url_auth.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{
namespace ms
{

inline Item page_item(const std::string &url, int n, const std::string &book, double resume_page)
{
    Item it;
    it.type = "Page";
    it.play = url;
    it.id = url;
    it.title = L("Page ") + std::to_string(n);
    it.album = book;           // the book the progress belongs to
    it.resume_s = resume_page; // only meaningful on the first item: where to open
    return it;
}

// ================================================================== ZIP (central directory) and EPUB text
struct ZipEntry { std::string name; std::string data; };
inline std::vector<ZipEntry> zip_all(const std::string &zip, bool (*want)(const std::string &), std::size_t max_total = 600u << 20)
{
    std::vector<ZipEntry> out;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(zip.data());
    auto le16 = [&](std::size_t o) { return static_cast<unsigned>(p[o] | (p[o + 1] << 8)); };
    auto le32 = [&](std::size_t o) { return static_cast<std::uint32_t>(p[o] | (p[o + 1] << 8) | (p[o + 2] << 16) | (std::uint32_t(p[o + 3]) << 24)); };
    if (zip.size() < 22) return out;
    std::size_t eocd = std::string::npos;
    for (std::size_t i = zip.size() - 22; i + 1 > 0 && zip.size() - i < 70000; --i)
        if (le32(i) == 0x06054b50u) { eocd = i; break; }
    if (eocd == std::string::npos) return out;
    const unsigned n = le16(eocd + 10);
    std::size_t cd = le32(eocd + 16), total = 0;
    for (unsigned k = 0; k < n && cd + 46 <= zip.size(); ++k)
    {
        if (le32(cd) != 0x02014b50u) break;
        const unsigned method = le16(cd + 10), nlen = le16(cd + 28), xlen = le16(cd + 30), clen = le16(cd + 32);
        const std::uint32_t csize = le32(cd + 20), usize = le32(cd + 24), lho = le32(cd + 42);
        const std::string name = zip.substr(cd + 46, nlen);
        cd += 46 + nlen + xlen + clen;
        if (name.empty() || name.back() == '/' || !want(name) || lho + 30 > zip.size()) continue;
        const std::size_t data = lho + 30 + le16(lho + 26) + le16(lho + 28);
        if (data + csize > zip.size() || usize > (64u << 20) || total + usize > max_total) continue;
        ZipEntry e;
        e.name = name;
        if (method == 0) e.data = zip.substr(data, csize);
        else if (method == 8)
        {
            e.data.resize(usize);
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) continue;
            zs.next_in = const_cast<Bytef *>(p + data);
            zs.avail_in = csize;
            zs.next_out = reinterpret_cast<Bytef *>(&e.data[0]);
            zs.avail_out = usize;
            const int r = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (r != Z_STREAM_END) continue;
        }
        else continue;
        total += e.data.size();
        out.push_back(std::move(e));
    }
    return out;
}
inline bool is_image_name(const std::string &n)
{
    std::string l;
    for (char c : n) l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *e : {".jpg", ".jpeg", ".png", ".webp", ".gif"})
    {
        const std::size_t k = std::strlen(e);
        if (l.size() > k && l.compare(l.size() - k, k, e) == 0 && l.find("__macosx") == std::string::npos) return true;
    }
    return false;
}
inline bool any_name(const std::string &) { return true; }
inline std::string fnv_hex(const std::string &s)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
}
// CBZ -> page files under /data/ps_play/cache/reader/<hash>/ (kept: reopening is instant)
inline bool cbz_pages(const std::string &url, const std::string &hdr, std::vector<Item> &out, std::string &err)
{
    const std::string dir = std::string(dp("/data/ps_play")) + "/cache/reader/" + fnv_hex(url);
    std::vector<std::string> files;
    const std::string index = dir + "/pages.txt";
    if (FILE *f = std::fopen(index.c_str(), "rb"))
    {
        char ln[600];
        while (std::fgets(ln, sizeof ln, f)) { std::string s = ln; while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); if (!s.empty()) files.push_back(s); }
        std::fclose(f);
    }
    if (files.empty())
    {
        std::string zip;
        const int st = api_req("GET", url, hdr, "", zip, 700 << 20);
        if (st != 200) { err = L("download failed (HTTP ") + std::to_string(st) + ")"; return false; }
        auto entries = zip_all(zip, is_image_name);
        zip.clear();
        if (entries.empty()) { err = L("no pages (CBR and PDF are not supported here)"); return false; }
        std::sort(entries.begin(), entries.end(), [](const ZipEntry &a, const ZipEntry &b) { return a.name < b.name; });
        ::mkdir((std::string(dp("/data/ps_play")) + "/cache").c_str(), 0777);
        ::mkdir((std::string(dp("/data/ps_play")) + "/cache/reader").c_str(), 0777);
        ::mkdir(dir.c_str(), 0777);
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const std::string &n = entries[i].name;
            char nm[32];
            std::snprintf(nm, sizeof nm, "/%04zu%s", i, n.substr(n.find_last_of('.')).c_str());
            if (FILE *f = std::fopen((dir + nm).c_str(), "wb")) { std::fwrite(entries[i].data.data(), 1, entries[i].data.size(), f); std::fclose(f); files.push_back(dir + nm); }
        }
        if (FILE *f = std::fopen(index.c_str(), "wb")) { for (const auto &s : files) std::fprintf(f, "%s\n", s.c_str()); std::fclose(f); }
    }
    for (std::size_t i = 0; i < files.size(); ++i) out.push_back(page_item(files[i], static_cast<int>(i + 1), "", 0));
    return !out.empty();
}
// EPUB -> text pages (spine order, tags removed, ~1500 characters a page cut at paragraph ends)
inline std::string html_text(const std::string &h)
{
    std::string o;
    bool in = false;
    std::string tag;
    for (std::size_t i = 0; i < h.size(); ++i)
    {
        const char c = h[i];
        if (c == '<') { in = true; tag.clear(); continue; }
        if (in)
        {
            if (c == '>')
            {
                in = false;
                std::string t;
                for (char ch : tag) t += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (t.rfind("/p", 0) == 0 || t.rfind("br", 0) == 0 || t.rfind("/h", 0) == 0 || t.rfind("/div", 0) == 0 || t.rfind("/li", 0) == 0) o += "\n";
            }
            else tag += c;
            continue;
        }
        o += (c == '\r' || c == '\t') ? ' ' : (c == '\n' ? ' ' : c);
    }
    o = xml_unescape(o);
    std::string r;
    for (char c : o)
        if (!((c == ' ' && !r.empty() && (r.back() == ' ' || r.back() == '\n')) || (c == '\n' && r.size() > 1 && r.back() == '\n' && r[r.size() - 2] == '\n'))) r += c;
    return r;
}
inline bool epub_pages(const std::string &url, const std::string &hdr, std::vector<Item> &out, std::string &err)
{
    std::string zip;
    const int st = api_req("GET", url, hdr, "", zip, 200 << 20);
    if (st != 200) { err = L("download failed (HTTP ") + std::to_string(st) + ")"; return false; }
    auto entries = zip_all(zip, any_name, 200u << 20);
    zip.clear();
    auto find = [&](const std::string &n) -> const std::string * { for (const auto &e : entries) if (e.name == n) return &e.data; return nullptr; };
    const std::string *container = find("META-INF/container.xml");
    if (!container) { err = L("invalid EPUB"); return false; }
    const std::string opf_path = xml_attr(*container, "rootfile", "full-path");
    const std::string *opf = find(opf_path);
    if (!opf) { err = L("EPUB without an index"); return false; }
    const std::string base = opf_path.find('/') == std::string::npos ? "" : opf_path.substr(0, opf_path.rfind('/') + 1);
    const std::string x = dav_strip_ns(*opf);
    std::vector<std::pair<std::string, std::string>> manifest; // id -> href
    for (std::size_t p = x.find("<item "); p != std::string::npos; p = x.find("<item ", p + 6))
        manifest.push_back({xml_attr(x, "item", "id", p), xml_attr(x, "item", "href", p)});
    std::string text;
    for (std::size_t p = x.find("<itemref"); p != std::string::npos; p = x.find("<itemref", p + 8))
    {
        const std::string idref = xml_attr(x, "itemref", "idref", p);
        for (const auto &m : manifest)
            if (m.first == idref)
            {
                if (const std::string *h = find(base + url_decode(m.second))) text += html_text(*h) + "\n\n";
                break;
            }
    }
    if (text.empty()) { err = L("no text in the EPUB"); return false; }
    std::size_t at = 0;
    int n = 0;
    while (at < text.size())
    {
        std::size_t end = std::min(text.size(), at + 1500);
        if (end < text.size())
        {
            const std::size_t para = text.rfind('\n', end);
            const std::size_t sp = text.rfind(' ', end);
            end = para != std::string::npos && para > at + 600 ? para + 1 : sp != std::string::npos && sp > at ? sp + 1 : end;
        }
        Item it = page_item("", ++n, url, 0);
        it.type = "TextPage";
        it.overview = text.substr(at, end - at);
        it.id = url + "#" + std::to_string(n);
        out.push_back(std::move(it));
        at = end;
    }
    return true;
}

// ================================================================== Komga
inline std::string kg_hdr(const Account &a) { return "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\nAccept: application/json\r\nContent-Type: application/json\r\n"; }
inline bool kg_login(Account &a, std::string &err)
{
    std::string body;
    const int st = api_req("GET", a.url + "/api/v2/users/me", kg_hdr(a), "", body);
    if (st != 200) { err = st == 401 ? L("credentials rejected") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    a.token = "-";
    url_auth::set(a.url + "/api/", "Authorization: Basic " + b64(a.user + ":" + a.pass));
    return true;
}
inline void kg_books(const Account &a, const cJSON *arr, std::vector<Item> &out)
{
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *b = cJSON_GetArrayItem(arr, i);
        const std::string id = js(b, "id");
        const cJSON *md = cJSON_GetObjectItemCaseSensitive(b, "metadata"), *media = cJSON_GetObjectItemCaseSensitive(b, "media"),
                    *rp = cJSON_GetObjectItemCaseSensitive(b, "readProgress");
        Item it = act_item("kg:book:" + id, js(md, "title"), js(b, "seriesTitle"));
        it.type = "Book";
        it.image = a.url + "/api/v1/books/" + id + "/thumbnail";
        it.overview = js(md, "summary");
        const std::string pages = js(media, "pagesCount");
        if (rp) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(rp, "completed")) ? std::string("\xE2\x9C\x93 letto")
                                                                                                                                     : "pag. " + js(rp, "page") + "/" + pages);
        else if (!pages.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + pages + L(" pages");
        out.push_back(std::move(it));
    }
}
inline bool kg_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    url_auth::set(a.url + "/api/", "Authorization: Basic " + b64(a.user + ":" + a.pass));
    std::string body;
    auto get = [&](const std::string &p) {
        const int st = api_req("GET", a.url + p, kg_hdr(a), "", body, 16 << 20);
        if (st != 200) err = st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return st == 200;
    };
    auto content = [&]() { cJSON *r = cJSON_Parse(body.c_str()); return r; };
    if (node.empty())
    {
        out.push_back(act_item("kg:progress", L("Continue reading")));
        out.push_back(act_item("kg:ondeck", L("Up next")));
        out.push_back(act_item("kg:search", L("Search a series")));
        if (!get("/api/v1/libraries")) return false;
        cJSON *r = content();
        for (int i = 0; cJSON_IsArray(r) && i < cJSON_GetArraySize(r); ++i)
            out.push_back(act_item("kg:lib:" + js(cJSON_GetArrayItem(r, i), "id"), js(cJSON_GetArrayItem(r, i), "name"), L("Library")));
        cJSON_Delete(r);
        return true;
    }
    if (node == "kg:progress" || node == "kg:ondeck")
    {
        if (!get(node == "kg:ondeck" ? "/api/v1/books/ondeck?size=60" : "/api/v1/books?read_status=IN_PROGRESS&sort=readProgress.readDate,desc&size=60")) return false;
        cJSON *r = content();
        kg_books(a, cJSON_GetObjectItemCaseSensitive(r, "content"), out);
        cJSON_Delete(r);
        if (out.empty()) err = L("nothing here");
        return !out.empty();
    }
    if (node.rfind("kg:lib:", 0) == 0 || node.rfind("kg:q:", 0) == 0)
    {
        if (!get(node.rfind("kg:lib:", 0) == 0 ? "/api/v1/series?size=1000&sort=metadata.titleSort,asc&library_id=" + node.substr(7)
                                               : "/api/v1/series?size=100&search=" + urlenc(node.substr(5)))) return false;
        cJSON *r = content();
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "content");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *s = cJSON_GetArrayItem(arr, i);
            const std::string id = js(s, "id");
            Item it = act_item("kg:series:" + id, js(cJSON_GetObjectItemCaseSensitive(s, "metadata"), "title"),
                               js(s, "booksCount") + L(" books  \xC2\xB7  ") + js(s, "booksUnreadCount") + L(" to read"));
            it.type = "Series";
            it.image = a.url + "/api/v1/series/" + id + "/thumbnail";
            it.overview = js(cJSON_GetObjectItemCaseSensitive(s, "metadata"), "summary");
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no series");
        return !out.empty();
    }
    if (node.rfind("kg:series:", 0) == 0)
    {
        if (!get("/api/v1/series/" + node.substr(10) + "/books?size=1000&sort=metadata.numberSort,asc")) return false;
        cJSON *r = content();
        kg_books(a, cJSON_GetObjectItemCaseSensitive(r, "content"), out);
        cJSON_Delete(r);
        return !out.empty();
    }
    if (node.rfind("kg:book:", 0) == 0) // the pages, rendered by Komga (images; PDF pages too)
    {
        const std::string id = node.substr(8);
        if (!get("/api/v1/books/" + id)) return false;
        cJSON *r = content();
        const int pages = std::atoi(js(cJSON_GetObjectItemCaseSensitive(r, "media"), "pagesCount").c_str());
        const cJSON *rp = cJSON_GetObjectItemCaseSensitive(r, "readProgress");
        const int at = rp && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(rp, "completed")) ? std::atoi(js(rp, "page").c_str()) - 1 : 0;
        cJSON_Delete(r);
        for (int p = 1; p <= pages; ++p)
            out.push_back(page_item(a.url + "/api/v1/books/" + id + "/pages/" + std::to_string(p), p, "kg:" + id, at));
        if (out.empty()) err = L("the book has no pages (EPUB: open it from Komga's OPDS)");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}

// ================================================================== Kavita
inline bool kv_login(Account &a, std::string &err)
{
    std::string body;
    const int st = api_req("POST", a.url + "/api/Plugin/authenticate?apiKey=" + urlenc(a.pass) + "&pluginName=PSPlay", "Content-Type: application/json\r\n", "", body);
    cJSON *r = cJSON_Parse(body.c_str());
    a.token = js(r, "token");
    cJSON_Delete(r);
    if (a.token.empty()) { err = st == 401 ? L("API key rejected (it goes in the Password field)") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    return true;
}
inline std::string kv_hdr(const Account &a) { return "Authorization: Bearer " + a.token + "\r\nContent-Type: application/json\r\nAccept: application/json\r\n"; }
inline bool kv_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    auto call = [&](const char *m, const std::string &p, const std::string &pl) {
        const int st = api_req(m, a.url + p, kv_hdr(a), pl, body, 16 << 20);
        if (st != 200) err = st == 401 ? L("session expired: sign in again") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return st == 200;
    };
    const std::string key = "apiKey=" + urlenc(a.pass);
    auto series_item = [&](const cJSON *s) {
        const std::string id = js(s, "id").empty() ? js(s, "seriesId") : js(s, "id");
        Item it = act_item("kv:series:" + id + ":" + js(s, "libraryId"), js(s, "name"), js(s, "pages") + L(" pages"));
        it.type = "Series";
        it.image = a.url + "/api/Image/series-cover?seriesId=" + id + "&" + key;
        out.push_back(std::move(it));
    };
    if (node.empty())
    {
        out.push_back(act_item("kv:ondeck", L("Continue reading")));
        out.push_back(act_item("kv:search", L("Search")));
        if (!call("GET", "/api/Library/libraries", "")) { if (!call("GET", "/api/Library", "")) return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(r) && i < cJSON_GetArraySize(r); ++i)
            out.push_back(act_item("kv:lib:" + js(cJSON_GetArrayItem(r, i), "id"), js(cJSON_GetArrayItem(r, i), "name"), L("Library")));
        cJSON_Delete(r);
        return true;
    }
    if (node == "kv:ondeck" || node.rfind("kv:lib:", 0) == 0)
    {
        const bool deck = node == "kv:ondeck";
        if (!call("POST", deck ? "/api/Series/on-deck?PageNumber=1&PageSize=60" : "/api/Series/all?PageNumber=1&PageSize=1000&libraryId=" + node.substr(7), "{}")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(r) && i < cJSON_GetArraySize(r); ++i) series_item(cJSON_GetArrayItem(r, i));
        cJSON_Delete(r);
        if (out.empty()) err = L("nothing here");
        return !out.empty();
    }
    if (node.rfind("kv:q:", 0) == 0)
    {
        if (!call("GET", "/api/Search/search?queryString=" + urlenc(node.substr(5)), "")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "series");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i) series_item(cJSON_GetArrayItem(arr, i));
        cJSON_Delete(r);
        if (out.empty()) err = L("no results");
        return !out.empty();
    }
    if (node.rfind("kv:series:", 0) == 0) // volumes and their chapters
    {
        const std::string rest = node.substr(10);
        const std::string sid = rest.substr(0, rest.find(':')), lib = rest.find(':') == std::string::npos ? "" : rest.substr(rest.find(':') + 1);
        if (!call("GET", "/api/Series/volumes?seriesId=" + sid, "")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        for (int v = 0; cJSON_IsArray(r) && v < cJSON_GetArraySize(r); ++v)
        {
            const cJSON *vol = cJSON_GetArrayItem(r, v);
            const cJSON *chs = cJSON_GetObjectItemCaseSensitive(vol, "chapters");
            for (int c = 0; cJSON_IsArray(chs) && c < cJSON_GetArraySize(chs); ++c)
            {
                const cJSON *ch = cJSON_GetArrayItem(chs, c);
                std::string t = js(ch, "titleName");
                if (t.empty()) t = "Volume " + js(vol, "name") + "  \xC2\xB7  Capitolo " + js(ch, "range");
                const std::string cid = js(ch, "id");
                Item it = act_item("kv:ch:" + cid + ":" + js(ch, "pages") + ":" + js(vol, "id") + ":" + sid + ":" + lib, t,
                                   js(ch, "pagesRead") + "/" + js(ch, "pages") + L(" pages"));
                it.type = "Book";
                it.image = a.url + "/api/Image/chapter-cover?chapterId=" + cid + "&" + key;
                out.push_back(std::move(it));
            }
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no chapters");
        return !out.empty();
    }
    if (node.rfind("kv:ch:", 0) == 0) // kv:ch:<chapter>:<pages>:<volume>:<series>:<library>
    {
        int ch = 0, pages = 0, vol = 0, ser = 0, lib = 0;
        std::sscanf(node.c_str() + 6, "%d:%d:%d:%d:%d", &ch, &pages, &vol, &ser, &lib);
        int at = 0;
        if (call("GET", "/api/Reader/get-progress?chapterId=" + std::to_string(ch), ""))
        {
            cJSON *r = cJSON_Parse(body.c_str());
            at = std::atoi(js(r, "pageNum").c_str());
            cJSON_Delete(r);
        }
        char book[96];
        std::snprintf(book, sizeof book, "kv:%d:%d:%d:%d", ch, vol, ser, lib);
        for (int p = 0; p < pages; ++p)
            out.push_back(page_item(a.url + "/api/Reader/image?chapterId=" + std::to_string(ch) + "&page=" + std::to_string(p) + "&" + key, p + 1, book,
                                    at >= pages ? 0 : at));
        if (out.empty()) err = L("chapter without pages");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}

// ================================================================== OPDS (Calibre-Web and others)
inline std::string opds_hdr(const Account &a) { return a.user.empty() ? "" : "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n"; }
inline bool opds_login(Account &a, std::string &err)
{
    std::string body;
    std::string url = a.url;
    if (url.find("/opds") == std::string::npos) url += "/opds"; // Calibre-Web's catalogue
    const int st = api_req("GET", url, opds_hdr(a), "", body, 4 << 20);
    if (st != 200 || body.find("<feed") == std::string::npos)
    { err = st == 401 ? L("credentials rejected") : st <= 0 ? L("server not reachable") : L("no OPDS catalogue at this address"); return false; }
    a.url = url;
    a.token = "-";
    url_auth::set(dav_origin(a.url) + "/", a.user.empty() ? "" : "Authorization: Basic " + b64(a.user + ":" + a.pass));
    return true;
}
inline bool opds_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const std::string origin = dav_origin(a.url);
    url_auth::set(origin + "/", a.user.empty() ? "" : "Authorization: Basic " + b64(a.user + ":" + a.pass));
    auto absu = [&](const std::string &h) { return h.rfind("http", 0) == 0 ? h : h.rfind("/", 0) == 0 ? origin + h : a.url + "/" + h; };
    if (node.rfind("opds:cbz:", 0) == 0) return cbz_pages(node.substr(9), opds_hdr(a), out, err);
    if (node.rfind("opds:epub:", 0) == 0) return epub_pages(node.substr(10), opds_hdr(a), out, err);
    if (node.rfind("opds:pse:", 0) == 0) // page-streaming template "<url with {pageNumber}>|<count>"
    {
        const std::string v = node.substr(9);
        const std::size_t bar = v.rfind('|');
        const std::string tpl = v.substr(0, bar);
        const int count = std::atoi(v.c_str() + bar + 1);
        for (int p = 0; p < count; ++p)
        {
            std::string u = tpl;
            const std::size_t k = u.find("{pageNumber}");
            if (k != std::string::npos) u.replace(k, 12, std::to_string(p));
            out.push_back(page_item(u, p + 1, "", 0));
        }
        return !out.empty();
    }
    std::string url = node.rfind("opds:q:", 0) == 0 ? a.url + "/search?query=" + urlenc(node.substr(7)) : node.rfind("opds:", 0) == 0 ? node.substr(5) : a.url;
    std::string body;
    const int st = api_req("GET", url, opds_hdr(a), "", body, 16 << 20);
    if (st != 200) { err = "HTTP " + std::to_string(st); return false; }
    const std::string x = dav_strip_ns(body);
    if (node.empty()) out.push_back(act_item("opds:search", L("Search")));
    for (std::size_t p = x.find("<entry"); p != std::string::npos; p = x.find("<entry", p + 6))
    {
        const std::size_t e = x.find("</entry>", p);
        if (e == std::string::npos) break;
        Item it;
        it.title = xml_tag(x, "title", p, e);
        it.sub = xml_tag(x, "name", p, e); // author
        it.overview = strip_tags(xml_tag(x, "content", p, e)).substr(0, 800);
        if (it.overview.empty()) it.overview = strip_tags(xml_tag(x, "summary", p, e)).substr(0, 800);
        std::string nav, cbz, epub, pse, pse_count;
        for (std::size_t l = x.find("<link", p); l != std::string::npos && l < e; l = x.find("<link", l + 5))
        {
            const std::size_t le = x.find('>', l);
            const std::string rel = xml_attr(x, "link", "rel", l, le + 1), type = xml_attr(x, "link", "type", l, le + 1),
                              href = absu(xml_attr(x, "link", "href", l, le + 1));
            if (rel.find("thumbnail") != std::string::npos || (rel.find("image") != std::string::npos && it.image.empty())) it.image = href;
            else if (rel.find("opds-pse/stream") != std::string::npos) { pse = href; pse_count = xml_attr(x, "link", "count", l, le + 1); }
            else if (type.find("cbz") != std::string::npos || type.find("comicbook+zip") != std::string::npos) cbz = href;
            else if (type.find("epub") != std::string::npos) epub = href;
            else if (type.find("atom+xml") != std::string::npos && nav.empty()) nav = href;
        }
        if (!pse.empty() && !pse_count.empty()) it.id = "opds:pse:" + pse + "|" + pse_count;
        else if (!cbz.empty()) it.id = "opds:cbz:" + cbz;
        else if (!epub.empty()) it.id = "opds:epub:" + epub;
        else if (!nav.empty()) it.id = "opds:" + nav;
        else continue; // only PDF or other formats
        it.folder = true;
        it.type = nav.empty() || it.id.rfind("opds:pse:", 0) == 0 || it.id.rfind("opds:cbz:", 0) == 0 || it.id.rfind("opds:epub:", 0) == 0 ? "Book" : "Folder";
        if (it.type == "Book") it.sub += std::string(it.sub.empty() ? "" : "  \xC2\xB7  ") + (it.id.rfind("opds:epub:", 0) == 0 ? "EPUB" : "fumetto");
        out.push_back(std::move(it));
    }
    // v1.005 b39: the feed's own next page (OPDS paging, <link rel="next">) as an endless-list item - catalogues such as
    // Project Gutenberg stopped at their first page. "opds:<url>" is already a node, so "more:opds:<url>" appends it.
    if (!out.empty())
        for (std::size_t l = x.find("<link"); l != std::string::npos; l = x.find("<link", l + 5))
        {
            const std::size_t le = x.find('>', l);
            if (le == std::string::npos) break;
            if (xml_attr(x, "link", "rel", l, le + 1) != "next") continue;
            const std::string href = xml_attr(x, "link", "href", l, le + 1);
            if (!href.empty())
            {
                Item m; m.id = "more:opds:" + absu(href); m.title = L("More results"); m.folder = true;
                out.push_back(std::move(m));
            }
            break;
        }
    if (out.empty()) err = L("nothing readable here");
    return !out.empty();
}

// reading progress (page index from 0); book = "kg:<id>" or "kv:<chapter>:<volume>:<series>:<library>"
inline void read_progress(const Account &a, const std::string &book, int page, bool done)
{
    std::string body;
    if (book.rfind("kg:", 0) == 0)
        api_req("PATCH", a.url + "/api/v1/books/" + book.substr(3) + "/read-progress", kg_hdr(a),
                done ? "{\"completed\":true}" : "{\"page\":" + std::to_string(page + 1) + "}", body, 64 << 10);
    else if (book.rfind("kv:", 0) == 0)
    {
        int ch = 0, vol = 0, ser = 0, lib = 0;
        std::sscanf(book.c_str() + 3, "%d:%d:%d:%d", &ch, &vol, &ser, &lib);
        char pl[200];
        std::snprintf(pl, sizeof pl, "{\"chapterId\":%d,\"volumeId\":%d,\"seriesId\":%d,\"libraryId\":%d,\"pageNum\":%d}", ch, vol, ser, lib, page + (done ? 1 : 0));
        api_req("POST", a.url + "/api/Reader/progress", kv_hdr(a), pl, body, 64 << 10);
    }
}

} // namespace ms
} // namespace psplay
