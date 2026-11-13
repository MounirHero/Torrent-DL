// PS Play v10.02 - photos on the media-server framework (psplay::ms):
//   "immich": Immich server (API key in the password field) - timeline, albums, favourites, people, smart search,
//             videos; the key is registered in url_auth so thumbnails, photos and videos load with x-api-key.
//   "photos": online pictures - NASA Astronomy Picture of the Day (no key needed) and Unsplash. Every list has "Use for the screensaver": up to 30 pictures saved under
//             /data/ps_play/screensaver/<source>/ (the photo screensaver scans /data/ps_play).
#pragma once

#include "psplay/secret.hpp" // v10.03
#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/url_auth.hpp"
#include "psplay/app_keys.hpp"

#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{

// ================================================================== Immich
inline std::string im_hdr(const Account &a) { return "x-api-key: " + a.pass + "\r\nContent-Type: application/json\r\nAccept: application/json\r\n"; }
inline void im_register(const Account &a) { url_auth::set(a.url + "/api/", "x-api-key: " + a.pass); }
inline bool im_login(Account &a, std::string &err)
{
    std::string body;
    int st = api_req("GET", a.url + "/api/users/me", im_hdr(a), "", body);
    if (st == 404) st = api_req("GET", a.url + "/api/user/me", im_hdr(a), "", body); // older servers
    if (st != 200) { err = st == 401 ? L("API key rejected (it goes in the Password field)") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    a.token = "-";
    im_register(a);
    return true;
}
inline void im_asset(const Account &a, const cJSON *x, std::vector<Item> &out)
{
    Item it;
    const std::string id = js(x, "id");
    it.title = js(x, "originalFileName");
    const bool video = js(x, "type") == "VIDEO";
    it.type = video ? "Video" : "Photo";
    it.id = "im:asset:" + id;
    it.image = a.url + "/api/assets/" + id + "/thumbnail?size=thumbnail";
    it.play = video ? a.url + "/api/assets/" + id + "/video/playback" : a.url + "/api/assets/" + id + "/thumbnail?size=preview";
    std::string d = js(x, "fileCreatedAt");
    if (d.size() > 10) d.resize(10);
    it.sub = d;
    if (video) { std::string du = js(x, "duration"); const std::size_t dot = du.find('.'); if (dot != std::string::npos) du.resize(dot); it.sub += "  \xC2\xB7  " + du; }
    if (const cJSON *ex = cJSON_GetObjectItemCaseSensitive(x, "exifInfo"))
    {
        const std::string city = js(ex, "city"), cam = js(ex, "model");
        if (!city.empty()) it.genres = city;
        if (!cam.empty()) it.overview = "Fotocamera: " + js(ex, "make") + " " + cam;
    }
    if (!id.empty()) out.push_back(std::move(it));
}
inline bool im_search(const Account &a, const char *ep, const std::string &json, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const int st = api_req("POST", a.url + ep, im_hdr(a), json, body, 32 << 20);
    if (st != 200) { err = "Immich HTTP " + std::to_string(st); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "assets"), "items");
    for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i) im_asset(a, cJSON_GetArrayItem(items, i), out);
    cJSON_Delete(r);
    if (out.empty()) err = L("no photos");
    return !out.empty();
}
inline bool im_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    im_register(a);
    std::string body;
    if (node.empty())
    {
        out.push_back(act_item("im:timeline", L("Timeline"), L("The latest photos")));
        out.push_back(act_item("im:albums", "Album"));
        out.push_back(act_item("im:favorites", L("Favourites")));
        out.push_back(act_item("im:people", L("People")));
        out.push_back(act_item("im:videos", "Video"));
        out.push_back(act_item("im:search", L("Search"), "Ricerca intelligente: \"spiaggia\", \"cane\", \"neve\"..."));
        return true;
    }
    if (node == "im:timeline") return im_search(a, "/api/search/metadata", "{\"page\":1,\"size\":300,\"order\":\"desc\",\"withExif\":true}", out, err);
    if (node == "im:favorites") return im_search(a, "/api/search/metadata", "{\"page\":1,\"size\":500,\"isFavorite\":true,\"order\":\"desc\"}", out, err);
    if (node == "im:videos") return im_search(a, "/api/search/metadata", "{\"page\":1,\"size\":300,\"type\":\"VIDEO\",\"order\":\"desc\"}", out, err);
    if (node.rfind("im:q:", 0) == 0)
    {
        std::string q;
        for (char ch : node.substr(5)) { if (ch == '"' || ch == '\\') q += '\\'; q += ch; }
        return im_search(a, "/api/search/smart", "{\"query\":\"" + q + "\",\"size\":200}", out, err);
    }
    if (node.rfind("im:person:", 0) == 0)
        return im_search(a, "/api/search/metadata", "{\"page\":1,\"size\":500,\"order\":\"desc\",\"personIds\":[\"" + node.substr(10) + "\"]}", out, err);
    if (node == "im:albums" || node == "im:people")
    {
        const bool people = node == "im:people";
        if (api_req("GET", a.url + (people ? "/api/people?withHidden=false" : "/api/albums"), im_hdr(a), "", body, 16 << 20) != 200)
        { err = L("Immich: list not available"); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = people ? cJSON_GetObjectItemCaseSensitive(r, "people") : r;
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const std::string id = js(x, "id");
            Item it = act_item(people ? "im:person:" + id : "im:album:" + id, people ? js(x, "name") : js(x, "albumName"));
            if (people && it.title.empty()) continue; // unnamed faces
            it.image = people ? a.url + "/api/people/" + id + "/thumbnail" : a.url + "/api/assets/" + js(x, "albumThumbnailAssetId") + "/thumbnail?size=thumbnail";
            if (!people) it.sub = js(x, "assetCount") + L(" items");
            it.type = people ? "Person" : "Album";
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = people ? L("no named people") : L("no albums");
        return !out.empty();
    }
    if (node.rfind("im:album:", 0) == 0)
    {
        if (api_req("GET", a.url + "/api/albums/" + node.substr(9), im_hdr(a), "", body, 32 << 20) != 200) { err = L("album not available"); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "assets");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i) im_asset(a, cJSON_GetArrayItem(arr, i), out);
        cJSON_Delete(r);
        if (out.empty()) err = L("empty album");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}

// ================================================================== online pictures
inline std::string key_file(const char *name)
{
    std::string k;
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name).c_str(), "rb"))
    {
        char ln[1024] = {0}; // v10.03: room for an encrypted key
        if (std::fgets(ln, sizeof ln, f)) k = ln;
        std::fclose(f);
    }
    while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
    return secret::open(k); // v10.03
}
inline void key_save(const char *name, const std::string &v)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name).c_str(), "wb")) { std::fprintf(f, "%s\n", secret::seal(v).c_str()); std::fclose(f); }
}
inline Item photo_item(const std::string &title, const std::string &thumb, const std::string &full, const std::string &sub,
                       const std::string &text = "")
{
    Item it;
    it.title = title;
    it.image = thumb;
    it.play = full;
    it.id = full;
    it.sub = sub;
    it.overview = text.substr(0, 900);
    it.type = "Photo";
    return it;
}
inline bool apod_list(int count, std::vector<Item> &out, std::string &err)
{
    std::string key = key_file("nasa.key");
    if (key.empty()) key = "DEMO_KEY";
    std::string body;
    const int st = api_req("GET", "https://api.nasa.gov/planetary/apod?thumbs=true&count=" + std::to_string(count) + "&api_key=" + key, "", "", body, 8 << 20);
    if (st != 200) // v10.02: APOD not reachable (log #61: -1) -> the NASA Image and Video Library, no key needed
    {
        static const char *kQ[] = {"galaxy", "nebula", "hubble", "earth from space", "aurora", "saturn", "jupiter", "mars surface"};
        const char *q = kQ[static_cast<unsigned>(std::time(nullptr) / 600) % 8];
        std::string b2;
        if (api_req("GET", std::string("https://images-api.nasa.gov/search?media_type=image&page_size=") + std::to_string(count) +
                               "&q=" + urlenc(q), "", "", b2, 8 << 20) == 200)
        {
            cJSON *r = cJSON_Parse(b2.c_str());
            const cJSON *items = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "collection"), "items");
            for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i)
            {
                const cJSON *it = cJSON_GetArrayItem(items, i);
                const cJSON *d0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(it, "data"), 0);
                const cJSON *l0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(it, "links"), 0);
                const std::string thumb = js(l0, "href");
                if (thumb.empty()) continue;
                std::string big = thumb; // ~thumb.jpg -> ~medium.jpg (larger, still light)
                if (const std::size_t p = big.rfind("~thumb."); p != std::string::npos) big.replace(p, 7, "~medium.");
                out.push_back(photo_item(js(d0, "title"), thumb, big, js(d0, "date_created").substr(0, 10) + "  \xC2\xB7  NASA", js(d0, "description")));
            }
            cJSON_Delete(r);
        }
        if (!out.empty()) return true;
        err = st == 429 ? L("DEMO key limit reached: try again in an hour") : "NASA HTTP " + std::to_string(st);
        return false;
    }
    cJSON *arr = cJSON_Parse(body.c_str());
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        if (js(x, "media_type") != "image") continue;
        const std::string url = js(x, "url"), hd = js(x, "hdurl");
        // b101: APOD's "url" is the whole picture (1-4 MB, up to 2000 px): as a grid thumbnail every tile took seconds to
        // download and decode, and the grid filled slowly. The thumbnail goes through an image resizer (wsrv.nl, 480 px
        // JPEG, ~30 KB); the whole picture stays for viewing and for the wallpaper.
        const std::string thumb = url.empty() ? url : "https://wsrv.nl/?url=" + urlenc(url) + "&w=480&h=300&fit=cover&output=jpg&q=72";
        out.push_back(photo_item(js(x, "title"), thumb, hd.empty() ? url : hd, js(x, "date") + "  \xC2\xB7  NASA APOD", js(x, "explanation")));
    }
    cJSON_Delete(arr);
    if (out.empty()) err = L("no pictures");
    return !out.empty();
}
// v1.005: Unsplash API guideline - when a photo is actually downloaded, ping its links.download_location so the
// photographer gets the download credited. Called from the photo fetch. Fire-and-forget; failure is harmless.
inline void unsplash_track_download(const std::string &download_location)
{
    if (download_location.empty() || download_location.find("api.unsplash.com") == std::string::npos) return;
    std::string key = key_file("unsplash.key");
    if (key.empty()) key = keys::kUnsplashAccessKey;
    const std::string url = download_location + (download_location.find('?') == std::string::npos ? "?" : "&") + "client_id=" + key;
    std::string body;
    api_req("GET", url, "", "", body, 1 << 16); // headers, payload empty; response ignored on purpose
}
inline bool unsplash_list(const std::string &path, std::vector<Item> &out, std::string &err)
{
    std::string key = key_file("unsplash.key");
    if (key.empty()) key = keys::kUnsplashAccessKey; // v10.02: PS Play's own Unsplash app
    std::string body;
    const int st = api_req("GET", "https://api.unsplash.com" + path + (path.find('?') == std::string::npos ? "?" : "&") + "per_page=30&orientation=landscape&client_id=" + key, "",
                           "", body, 8 << 20);
    if (st != 200) { err = st == 401 ? L("Unsplash Access Key not valid") : "Unsplash HTTP " + std::to_string(st); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_IsArray(r) ? r : cJSON_GetObjectItemCaseSensitive(r, "results");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        { // v1.004: wallpapers are landscape - skip portrait / square shots (some endpoints ignore orientation=)
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(x, "width"), *h = cJSON_GetObjectItemCaseSensitive(x, "height");
            if (cJSON_IsNumber(w) && cJSON_IsNumber(h) && w->valuedouble <= h->valuedouble) continue;
        }
        const cJSON *u = cJSON_GetObjectItemCaseSensitive(x, "urls");
        const cJSON *lnk = cJSON_GetObjectItemCaseSensitive(x, "links"); // v1.005: for download tracking
        std::string t = js(x, "alt_description");
        if (t.empty()) t = L("Photos");
        std::string full = js(u, "full");
        const std::string dloc = js(lnk, "download_location");
        if (!dloc.empty()) full += "#usdl=" + dloc; // v1.005: the fetch pings this, then strips it
        out.push_back(photo_item(t, js(u, "small"), full, L("by ") + js(cJSON_GetObjectItemCaseSensitive(x, "user"), "name") + " su Unsplash",
                                 js(x, "description")));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no photos");
    return !out.empty();
}
// the pictures of a list saved for the screensaver (replaces what that source had saved before)
inline std::string save_for_saver(const std::string &source, const std::vector<Item> &items)
{
    const std::string dir = std::string(dp("/data/ps_play")) + "/screensaver";
    ::mkdir(dir.c_str(), 0777);
    const std::string sd = dir + "/" + source;
    ::mkdir(sd.c_str(), 0777);
    if (DIR *d = ::opendir(sd.c_str()))
    {
        while (dirent *e = ::readdir(d))
            if (e->d_name[0] != '.') ::unlink((sd + "/" + e->d_name).c_str());
        ::closedir(d);
    }
    int n = 0;
    for (const Item &it : items)
    {
        if (it.type != "Photo" || it.play.empty() || n >= 30) continue;
        std::string body;
        if (http_get(it.play, body, 24 << 20) != 200 || body.size() < 1024) continue;
        const unsigned char *p = reinterpret_cast<const unsigned char *>(body.data());
        const char *ext = p[0] == 0xFF && p[1] == 0xD8 ? "jpg" : p[0] == 0x89 && p[1] == 'P' ? "png" : nullptr;
        if (!ext) continue;
        char name[64];
        std::snprintf(name, sizeof name, "/%02d.%s", n, ext);
        if (FILE *f = std::fopen((sd + name).c_str(), "wb")) { std::fwrite(body.data(), 1, body.size(), f); std::fclose(f); ++n; }
    }
    PPL_I("photos", "screensaver: %d pictures from %s", n, source.c_str());
    return std::to_string(n) + L(" pictures saved for the screensaver (it updates at the next start)");
}

inline bool photos_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        out.push_back(act_item("ph:apod", L("NASA: astronomy picture of the day"), L("No key needed")));
        out.push_back(act_item("ph:unsplash", "Unsplash", L("High-quality photography")));
        return true;
    }
    // keys typed on the keyboard
    if (node.rfind("unkey:q:", 0) == 0) { key_save("unsplash.key", node.substr(8)); return photos_list("ph:unsplash", out, err); }
    if (node.rfind("nasakey:q:", 0) == 0) { key_save("nasa.key", node.substr(10)); return photos_list("ph:apod", out, err); }
    // "sv:<list node>": the pictures of that list for the screensaver
    if (node.rfind("sv:", 0) == 0)
    {
        std::vector<Item> items;
        if (!photos_list(node.substr(3), items, err)) return false;
        const std::string src = node.find("apod") != std::string::npos ? "nasa" : "unsplash";
        out.push_back(act_item("", save_for_saver(src, items)));
        return true;
    }
    if (node == "ph:apod")
    {
        out.push_back(act_item("ph:apod:random", L("40 random pictures from the archive")));
        out.push_back(act_item("sv:ph:apod:random", L("Use for the screensaver")));
        out.push_back(act_item("nasakey:search", L("Personal NASA key (optional)"), "Gratis su api.nasa.gov: niente limite orario"));
        return true;
    }
    if (node == "ph:apod:random")   // v1.005 b39: + a "more" item: every page is 40 more random pictures (endless)
    {
        if (!apod_list(40, out, err)) return false;
        Item more; more.id = "more:ph:apod:random"; more.title = L("More results"); more.folder = true; out.push_back(std::move(more));
        return true;
    }
    if (node == "ph:unsplash")
    {
        out.push_back(act_item("ph:us:/photos?order_by=popular", L("Popular")));
        for (const char *t : {"nature", "travel", "architecture-interior", "animals", "wallpapers", "street-photography"})
            out.push_back(act_item(std::string("ph:us:/topics/") + t + "/photos", t));
        out.push_back(act_item("us:search", L("Search")));
        out.push_back(act_item("sv:ph:us:/photos?order_by=popular", L("Use the popular ones for the screensaver")));
        return true;
    }
    // v1.005 b39: Unsplash pages ("|p=N" on the node) + a "more:" item while full pages come back (endless lists)
    if (node.rfind("ph:us:", 0) == 0 || node.rfind("us:q:", 0) == 0)
    {
        std::string base = node; int page = 1;
        const std::size_t bar = base.rfind("|p=");
        if (bar != std::string::npos) { page = std::max(1, std::atoi(base.c_str() + bar + 3)); base.resize(bar); }
        std::string path = base.rfind("ph:us:", 0) == 0 ? base.substr(6) : "/search/photos?query=" + urlenc(base.substr(5));
        if (page > 1) path += (path.find('?') == std::string::npos ? "?page=" : "&page=") + std::to_string(page);
        const std::size_t before = out.size();
        if (!unsplash_list(path, out, err)) return page > 1 && out.size() > before;
        if (out.size() - before >= 30)
        {
            Item more; more.id = "more:" + base + "|p=" + std::to_string(page + 1); more.title = L("More results"); more.folder = true;
            out.push_back(std::move(more));
        }
        return true;
    }
    err = "unknown node";
    return false;
}

} // namespace ms
} // namespace psplay
