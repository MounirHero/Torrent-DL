// PS Play v10.02 - MDBList: the user's lists (and the most liked public lists) as a built-in Stremio addon "mdblist:".
// Needs the free API key from mdblist.com/preferences. Config: /data/ps_play/config/mdblist.cfg  (key=...)
// API: https://api.mdblist.com  (/lists/user, /lists/top, /lists/{id}/items) - check the field names at the first
// test on the console: the answer is logged ("mdblist") when a list comes back empty.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

namespace psplay
{
namespace mdblist
{

inline const char *cfg_path() { return "/data/ps_play/config/mdblist.cfg"; }
static const char *kApi = "https://api.mdblist.com";

inline std::string load_key()
{
    std::string k;
    if (FILE *f = std::fopen(dp(cfg_path()), "rb"))
    {
        char ln[256] = {0};
        if (std::fgets(ln, sizeof ln, f)) k = ln;
        std::fclose(f);
    }
    if (k.rfind("key=", 0) == 0) k = k.substr(4);
    while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
    return k;
}
inline bool save_key(const std::string &k)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (k.empty()) return ::unlink(dp(cfg_path())) == 0;
    FILE *f = std::fopen(dp(cfg_path()), "wb");
    if (!f) return false;
    std::fprintf(f, "key=%s\n", k.c_str());
    std::fclose(f);
    return true;
}
inline std::string js(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
    if (cJSON_IsNumber(v)) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v->valuedouble); return b; }
    return "";
}
inline std::string esc(const std::string &s)
{
    std::string o;
    for (char ch : s)
    {
        if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
        else if (static_cast<unsigned char>(ch) < 0x20) o += ' ';
        else o += ch;
    }
    return o;
}

// catalogs: one per list and per media type it holds
inline void add_lists(const std::string &key, const char *which, const char *prefix, std::string &cats, int &n, int max_lists)
{
    std::string body;
    if (api_req("GET", std::string(kApi) + which + "?apikey=" + key, "", "", body) != 200) return;
    cJSON *arr = cJSON_Parse(body.c_str());
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && i < max_lists; ++i)
    {
        const cJSON *l = cJSON_GetArrayItem(arr, i);
        const std::string id = js(l, "id"), name = esc(std::string(prefix) + js(l, "name")), mt = js(l, "mediatype");
        if (id.empty()) continue;
        if (mt != "show")
            cats += std::string(n++ ? "," : "") + "{\"type\":\"movie\",\"id\":\"mdbl_" + id + "\",\"name\":\"" + name + "\"}";
        if (mt != "movie")
            cats += std::string(n++ ? "," : "") + "{\"type\":\"series\",\"id\":\"mdbl_" + id + "\",\"name\":\"" + name + "\"}";
    }
    cJSON_Delete(arr);
}

inline bool serve(const std::string &url, std::string &out)
{
    const std::string key = load_key();
    const std::string path = url.substr(url.find(':') + 1);
    if (path == "/manifest.json")
    {
        std::string cats;
        int n = 0;
        if (!key.empty())
        {
            add_lists(key, "/lists/user", "", cats, n, 40);
            add_lists(key, "/lists/top", "Top: ", cats, n, 10);
        }
        out = "{\"id\":\"psplay.mdblist\",\"version\":\"1.0.0\",\"name\":\"MDBList\",\"resources\":[\"catalog\"],"
              "\"types\":[\"movie\",\"series\"],\"idPrefixes\":[\"tt\"],\"catalogs\":[" + cats + "]}";
        return true;
    }
    if (path.rfind("/catalog/", 0) != 0 || key.empty()) return false;
    const bool movie = path.rfind("/catalog/movie/", 0) == 0;
    const std::size_t a = path.find("mdbl_");
    if (a == std::string::npos) return false;
    std::string id = path.substr(a + 5);
    int skip = 0;
    if (const std::size_t sk = id.find("/skip="); sk != std::string::npos) { skip = std::atoi(id.c_str() + sk + 6); id.resize(sk); }
    else if (id.size() > 5) id.resize(id.size() - 5); // ".json"
    std::string body;
    const int st = api_req("GET", std::string(kApi) + "/lists/" + id + "/items?apikey=" + key + "&limit=100&offset=" +
                                      std::to_string(skip), "", "", body, 16 << 20);
    if (st != 200) { PPL_W("mdblist", "list %s -> HTTP %d", id.c_str(), st); return false; }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_IsArray(root) ? root : cJSON_GetObjectItemCaseSensitive(root, movie ? "movies" : "shows");
    out = "{\"metas\":[";
    int n = 0;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *m = cJSON_GetArrayItem(arr, i);
        std::string imdb = js(m, "imdb_id");
        if (imdb.empty()) imdb = js(cJSON_GetObjectItemCaseSensitive(m, "ids"), "imdb");
        const std::string mt = js(m, "mediatype");
        if (imdb.rfind("tt", 0) != 0 || (!mt.empty() && (mt == "movie") != movie)) continue;
        out += std::string(n++ ? "," : "") + "{\"id\":\"" + imdb + "\",\"type\":\"" + (movie ? "movie" : "series") + "\",\"name\":\"" +
               esc(js(m, "title")) + "\",\"releaseInfo\":\"" + js(m, "release_year") +
               "\",\"poster\":\"https://images.metahub.space/poster/medium/" + imdb + "/img\"}";
    }
    if (n == 0) PPL_W("mdblist", "list %s: no items parsed (%zu B answer)", id.c_str(), body.size());
    cJSON_Delete(root);
    out += "]}";
    return true;
}

} // namespace mdblist
} // namespace psplay
