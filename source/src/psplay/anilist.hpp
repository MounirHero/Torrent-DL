// PS Play v10.02 - AniList: the episode watched in Stremio (anime with Kitsu ids, "kitsu:<id>:<episode>") is saved to
// the user's AniList list. The Kitsu id is mapped to AniList with arm.haglund.dev; the progress is written with the
// SaveMediaListEntry mutation. The access token (AniList > Settings > Developer > create a client with redirect
// https://anilist.co/api/v2/oauth/pin, then open the authorize link) is long: it is sent from the phone,
// web panel /api/anilist?token=..., and kept in /data/ps_play/config/anilist.token.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <sys/stat.h>

namespace psplay
{
namespace anilist
{

inline std::string token()
{
    std::string t;
    if (FILE *f = std::fopen(dp("/data/ps_play/config/anilist.token"), "rb"))
    {
        char buf[4096] = {0};
        const std::size_t n = std::fread(buf, 1, sizeof buf - 1, f);
        t.assign(buf, n);
        std::fclose(f);
    }
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    return t;
}

struct Job { int kitsu, episode; };
inline void *thunk(void *p)
{
    Job *j = static_cast<Job *>(p);
    const std::string tok = token();
    std::string body;
    int anilist = 0;
    if (!tok.empty() && api_req("GET", "https://arm.haglund.dev/api/v2/ids?source=kitsu&id=" + std::to_string(j->kitsu), "", "", body, 1 << 20) == 200)
    {
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(r, "anilist");
        if (cJSON_IsNumber(a)) anilist = a->valueint;
        cJSON_Delete(r);
    }
    if (anilist > 0)
    {
        char pl[400];
        std::snprintf(pl, sizeof pl,
                      "{\"query\":\"mutation($id:Int,$p:Int){SaveMediaListEntry(mediaId:$id,progress:$p,status:CURRENT){id progress}}\","
                      "\"variables\":{\"id\":%d,\"p\":%d}}", anilist, j->episode);
        const int st = api_req("POST", "https://graphql.anilist.co",
                               "Content-Type: application/json\r\nAccept: application/json\r\nAuthorization: Bearer " + tok + "\r\n", pl, body, 1 << 20);
        PPL_I("anilist", "kitsu %d -> anilist %d, episode %d -> HTTP %d", j->kitsu, anilist, j->episode, st);
    }
    else if (!tok.empty())
        PPL_W("anilist", "kitsu %d: no AniList id", j->kitsu);
    delete j;
    return nullptr;
}
// video id "kitsu:<id>:<episode>" watched to the end (>= 80 %)
inline void episode_watched(const std::string &video_id)
{
    if (video_id.rfind("kitsu:", 0) != 0 || token().empty()) return;
    int id = 0, ep = 1;
    if (std::sscanf(video_id.c_str() + 6, "%d:%d", &id, &ep) < 1 || id <= 0) return;
    auto *j = new Job{id, ep};
    if (!spawn_worker("anilist", &thunk, j)) delete j;
}


// ------------------------------------------------------------------ v10.02: built-in Stremio addon "anilist:"
// Catalogs: the user's lists (watching, planning, completed - with the token) and trending / this season / all-time
// popular. AniList ids become Kitsu ids (arm.haglund.dev, cached in /data/ps_play/cache/anilist_kitsu.txt) so the
// source addons (Torrentio, Kitsu) find the episodes; meta requests are passed to the Kitsu addon.
inline std::map<int, int> &kitsu_cache()
{
    static std::map<int, int> m;
    static bool loaded = false;
    if (!loaded)
    {
        loaded = true;
        if (FILE *f = std::fopen(dp("/data/ps_play/cache/anilist_kitsu.txt"), "rb"))
        {
            int a = 0, k = 0;
            while (std::fscanf(f, "%d %d", &a, &k) == 2) m[a] = k;
            std::fclose(f);
        }
    }
    return m;
}
inline int to_kitsu(int anilist)
{
    static std::mutex mx;
    {
        std::lock_guard<std::mutex> lk(mx);
        const auto it = kitsu_cache().find(anilist);
        if (it != kitsu_cache().end()) return it->second;
    }
    std::string body;
    int k = 0;
    if (api_req("GET", "https://arm.haglund.dev/api/v2/ids?source=anilist&id=" + std::to_string(anilist), "", "", body, 1 << 20) == 200)
    {
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(r, "kitsu");
        if (cJSON_IsNumber(v)) k = v->valueint;
        cJSON_Delete(r);
    }
    std::lock_guard<std::mutex> lk(mx);
    kitsu_cache()[anilist] = k;
    ::mkdir(dp("/data/ps_play/cache"), 0777);
    if (FILE *f = std::fopen(dp("/data/ps_play/cache/anilist_kitsu.txt"), "ab")) { std::fprintf(f, "%d %d\n", anilist, k); std::fclose(f); }
    return k;
}
inline std::string jesc(const std::string &s)
{
    std::string o;
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (static_cast<unsigned char>(c) >= 0x20) o += c; }
    return o;
}
inline int gql(const std::string &query, const std::string &vars, std::string &body, bool auth)
{
    std::string q;
    for (char c : query) { if (c == '"' || c == '\\') q += '\\'; q += c; }
    const std::string tok = auth ? token() : "";
    return api_req("POST", "https://graphql.anilist.co", "Content-Type: application/json\r\nAccept: application/json\r\n" +
                                                         (tok.empty() ? std::string() : "Authorization: Bearer " + tok + "\r\n"),
                   "{\"query\":\"" + q + "\",\"variables\":" + vars + "}", body, 8 << 20);
}
// AniList media objects -> Stremio metas (series / movie by format), only those with a Kitsu id
inline void metas_from(const cJSON *arr, bool wrapped, const std::string &want_type, std::string &out, int &n)
{
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && n < 60; ++i)
    {
        const cJSON *m = cJSON_GetArrayItem(arr, i);
        if (wrapped) m = cJSON_GetObjectItemCaseSensitive(m, "media");
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(m, "id");
        if (!cJSON_IsNumber(id)) continue;
        const cJSON *fmt = cJSON_GetObjectItemCaseSensitive(m, "format");
        const std::string type = cJSON_IsString(fmt) && std::string(fmt->valuestring) == "MOVIE" ? "movie" : "series";
        if (type != want_type) continue;
        const int k = to_kitsu(id->valueint);
        if (k <= 0) continue;
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(m, "title");
        const cJSON *en = cJSON_GetObjectItemCaseSensitive(t, "english"), *ro = cJSON_GetObjectItemCaseSensitive(t, "romaji");
        const std::string title = cJSON_IsString(en) ? en->valuestring : cJSON_IsString(ro) ? ro->valuestring : "Anime";
        const cJSON *cov = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(m, "coverImage"), "large");
        const cJSON *yr = cJSON_GetObjectItemCaseSensitive(m, "seasonYear");
        out += std::string(n++ ? "," : "") + "{\"id\":\"kitsu:" + std::to_string(k) + "\",\"type\":\"" + type + "\",\"name\":\"" + jesc(title) +
               "\",\"poster\":\"" + (cJSON_IsString(cov) ? jesc(cov->valuestring) : "") + "\",\"releaseInfo\":\"" +
               (cJSON_IsNumber(yr) ? std::to_string(yr->valueint) : "") + "\"}";
    }
}
inline bool serve(const std::string &url, std::string &out)
{
    const std::string path = url.substr(url.find(':') + 1);
    if (path == "/manifest.json")
    {
        std::string cats;
        for (const char *t : {"series", "movie"})
        {
            const std::string ty = t;
            if (!token().empty())
                cats += "{\"type\":\"" + ty + "\",\"id\":\"al_current\",\"name\":\"Watching\"},{\"type\":\"" + ty + "\",\"id\":\"al_planning\",\"name\":\"Plan to watch\"},"
                        "{\"type\":\"" + ty + "\",\"id\":\"al_completed\",\"name\":\"Completed\"},";
            cats += "{\"type\":\"" + ty + "\",\"id\":\"al_trending\",\"name\":\"Trending\"},{\"type\":\"" + ty + "\",\"id\":\"al_season\",\"name\":\"This season\"},"
                    "{\"type\":\"" + ty + "\",\"id\":\"al_popular\",\"name\":\"Most popular\"},";
        }
        cats.pop_back();
        out = "{\"id\":\"psplay.anilist\",\"version\":\"1.0.0\",\"name\":\"AniList\",\"resources\":[\"catalog\",\"meta\"],"
              "\"types\":[\"series\",\"movie\"],\"idPrefixes\":[\"kitsu\"],\"catalogs\":[" + cats + "]}";
        return true;
    }
    if (path.rfind("/meta/", 0) == 0) // episodes and details from the Kitsu addon
        return api_req("GET", "https://anime-kitsu.strem.fun" + path, "", "", out, 4 << 20) == 200;
    if (path.rfind("/catalog/", 0) != 0) return false;
    const std::string type = path.compare(9, 6, "movie/") == 0 ? "movie" : "series";
    const std::size_t a = path.find("al_");
    if (a == std::string::npos) return false;
    std::string id = path.substr(a);
    id = id.substr(0, id.find_first_of("/."));
    const int page = path.find("/skip=") != std::string::npos ? std::atoi(path.c_str() + path.find("/skip=") + 6) / 50 + 2 : 1;
    std::string body;
    int n = 0;
    out = "{\"metas\":[";
    static const char *kMedia = "id format seasonYear title{romaji english} coverImage{large}";
    if (id == "al_current" || id == "al_planning" || id == "al_completed")
    {
        if (page > 1) { out += "]}"; return true; }
        if (gql("query{Viewer{id}}", "{}", body, true) != 200) return false;
        cJSON *v = cJSON_Parse(body.c_str());
        const cJSON *uid = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(v, "data"), "Viewer"), "id");
        const int user = cJSON_IsNumber(uid) ? uid->valueint : 0;
        cJSON_Delete(v);
        if (!user) return false;
        const std::string status = id == "al_current" ? "CURRENT" : id == "al_planning" ? "PLANNING" : "COMPLETED";
        gql(std::string("query($u:Int,$s:MediaListStatus){MediaListCollection(userId:$u,type:ANIME,status:$s){lists{entries{media{") + kMedia + "}}}}}",
            "{\"u\":" + std::to_string(user) + ",\"s\":\"" + status + "\"}", body, true);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *lists = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "MediaListCollection"), "lists");
        for (int i = 0; cJSON_IsArray(lists) && i < cJSON_GetArraySize(lists); ++i)
            metas_from(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(lists, i), "entries"), true, type, out, n);
        cJSON_Delete(r);
    }
    else
    {
        std::string sort = id == "al_popular" ? "POPULARITY_DESC" : "TRENDING_DESC";
        std::string extra;
        if (id == "al_season")
        {
            const std::time_t now = std::time(nullptr);
            const std::tm *tm = std::gmtime(&now);
            const int mo = tm->tm_mon;
            const char *season = mo < 3 ? "WINTER" : mo < 6 ? "SPRING" : mo < 9 ? "SUMMER" : "FALL";
            extra = std::string(",season:") + season + ",seasonYear:" + std::to_string(tm->tm_year + 1900);
            sort = "POPULARITY_DESC";
        }
        gql("query($p:Int){Page(page:$p,perPage:50){media(type:ANIME,isAdult:false,sort:" + sort + extra + "){" + kMedia + "}}}",
            "{\"p\":" + std::to_string(page) + "}", body, false);
        cJSON *r = cJSON_Parse(body.c_str());
        metas_from(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "Page"), "media"), false, type, out, n);
        cJSON_Delete(r);
    }
    out += "]}";
    return true;
}
} // namespace anilist
} // namespace psplay
