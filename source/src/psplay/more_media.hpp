// PS Play v10.02 - more sources on the media-server framework:
//   "ytmusic": YouTube Music - search (songs, albums, playlists), charts and moods as searches; albums/playlists open
//              their tracks; a song plays through the same stream extraction as the YouTube tile (yt_player).
//   in "video": Invidious (a YouTube front end without ads: trending, popular, search; streams proxied by the
//              instance - instance list from api.invidious.io, or one chosen by the user) and TED Talks (RSS).
#pragma once

#include <ctime>
#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/svc_icons.hpp"
#include "psplay/plog.hpp"
#include "psplay/region.hpp"

#include <cstdio>
#include <sys/stat.h>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{

// ================================================================== YouTube Music
inline std::string ytm_ctx()
{
    // v1.005 FIX: a hardcoded clientVersion goes stale and YouTube Music then rejects search / returns empty.
    // Build a fresh version from the current date (a few days back so it is an already-shipped version).
    std::time_t ytt = std::time(nullptr) - 3 * 24 * 3600;
    std::tm *ygm = std::gmtime(&ytt);
    char ycv[32];
    std::snprintf(ycv, sizeof ycv, "1.%04d%02d%02d.01.00", ygm ? ygm->tm_year + 1900 : 2026, ygm ? ygm->tm_mon + 1 : 1, ygm ? ygm->tm_mday : 1);
    return "{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"" + std::string(ycv) + "\",\"hl\":\"it\",\"gl\":\"" + yt_gl() + "\"}}";
}
inline std::string runs_text(const cJSON *runs)
{
    std::string s;
    for (int i = 0; cJSON_IsArray(runs) && i < cJSON_GetArraySize(runs); ++i) s += js(cJSON_GetArrayItem(runs, i), "text");
    return s;
}
// every musicResponsiveListItemRenderer / musicTwoRowItemRenderer under o
inline void ytm_walk(const cJSON *o, std::vector<Item> &out, int depth)
{
    if (!o || depth > 40) return;
    if (cJSON_IsObject(o))
    {
        if (const cJSON *r = cJSON_GetObjectItemCaseSensitive(o, "musicResponsiveListItemRenderer"))
        {
            const cJSON *cols = cJSON_GetObjectItemCaseSensitive(r, "flexColumns");
            const cJSON *c0 = cJSON_IsArray(cols) && cJSON_GetArraySize(cols) > 0 ? cJSON_GetArrayItem(cols, 0) : nullptr;
            const cJSON *t0 = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(c0, "musicResponsiveListItemFlexColumnRenderer"), "text"), "runs");
            Item it;
            it.title = runs_text(t0);
            std::string sub;
            for (int k = 1; cJSON_IsArray(cols) && k < cJSON_GetArraySize(cols); ++k)
            {
                const std::string t = runs_text(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(cols, k), "musicResponsiveListItemFlexColumnRenderer"), "text"), "runs"));
                if (!t.empty()) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + t;
            }
            it.sub = sub;
            const std::size_t dot = sub.find(" \xE2\x80\xA2 ");
            it.artist = dot == std::string::npos ? sub.substr(0, sub.find("  \xC2\xB7  ")) : sub.substr(0, dot);
            const cJSON *thumbs = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "thumbnail"), "musicThumbnailRenderer"), "thumbnail"), "thumbnails");
            if (cJSON_IsArray(thumbs) && cJSON_GetArraySize(thumbs) > 0) it.image = js(cJSON_GetArrayItem(thumbs, cJSON_GetArraySize(thumbs) - 1), "url");
            // a song: watchEndpoint.videoId (in the title run or the playlistItemData); else a browse target
            std::string vid = js(cJSON_GetObjectItemCaseSensitive(r, "playlistItemData"), "videoId");
            const cJSON *nav = cJSON_IsArray(t0) && cJSON_GetArraySize(t0) > 0 ? cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(t0, 0), "navigationEndpoint") : nullptr;
            if (vid.empty()) vid = js(cJSON_GetObjectItemCaseSensitive(nav, "watchEndpoint"), "videoId");
            const std::string browse = js(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "navigationEndpoint"), "browseEndpoint"), "browseId");
            if (!vid.empty()) { it.id = "yt:v:" + vid; it.play = "ytm:" + vid; it.type = "Audio"; out.push_back(std::move(it)); } // v10.02: plays in the YouTube UI
            else if (!browse.empty()) { it.id = "ytm:b:" + browse; it.folder = true; it.type = "Album"; out.push_back(std::move(it)); }
            return;
        }
        if (const cJSON *r = cJSON_GetObjectItemCaseSensitive(o, "musicTwoRowItemRenderer"))
        {
            Item it;
            it.title = runs_text(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "title"), "runs"));
            it.sub = runs_text(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "subtitle"), "runs"));
            const cJSON *thumbs = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "thumbnailRenderer"), "musicThumbnailRenderer"), "thumbnail"), "thumbnails");
            if (cJSON_IsArray(thumbs) && cJSON_GetArraySize(thumbs) > 0) it.image = js(cJSON_GetArrayItem(thumbs, cJSON_GetArraySize(thumbs) - 1), "url");
            const cJSON *nav = cJSON_GetObjectItemCaseSensitive(r, "navigationEndpoint");
            const std::string vid = js(cJSON_GetObjectItemCaseSensitive(nav, "watchEndpoint"), "videoId");
            const std::string browse = js(cJSON_GetObjectItemCaseSensitive(nav, "browseEndpoint"), "browseId");
            if (!vid.empty()) { it.id = "yt:v:" + vid; it.play = "ytm:" + vid; it.type = "Audio"; out.push_back(std::move(it)); } // v10.02: plays in the YouTube UI
            else if (!browse.empty()) { it.id = "ytm:b:" + browse; it.folder = true; it.type = "Album"; out.push_back(std::move(it)); }
            return;
        }
        for (const cJSON *c = o->child; c; c = c->next) ytm_walk(c, out, depth + 1);
    }
    else if (cJSON_IsArray(o))
        for (const cJSON *c = o->child; c; c = c->next) ytm_walk(c, out, depth + 1);
}
inline bool ytm_call(const char *ep, const std::string &extra_json, std::vector<Item> &out, std::string &err)
{
    std::string body;
    // v10.03: the YouTube sign-in only for YOUR library (liked songs, your playlists) - on every other request it made
    // YouTube Music answer HTTP 400 (log #66: nothing loaded any more); a 400 with it is tried again without it
    const bool mine = extra_json.find("FEmusic_liked") != std::string::npos || extra_json.find("FEmusic_library") != std::string::npos ||
                      extra_json.find("VLLM") != std::string::npos;   // b98: + the library's artists
    const std::string bearer = mine ? ytm_bearer() : std::string();
    auto call = [&](bool with_auth) {
        body.clear();
        return yt_post(std::string("https://music.youtube.com/youtubei/v1/") + ep + "?prettyPrint=false",
                       "{\"context\":" + ytm_ctx() + "," + extra_json + "}",
                       "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36", body,
                       "Origin: https://music.youtube.com\nReferer: https://music.youtube.com/" + (with_auth && !bearer.empty() ? "\n" + bearer : std::string()));
    };
    long st = call(true);
    if (st == 400 && !bearer.empty()) st = call(false);
    // v1.005 FIX: on 401/403 for your-library requests, refresh the token and retry once (expired/revoked token).
    if ((st == 401 || st == 403) && mine) {
        ytm_access_exp() = 0;
        if (!ytm_bearer().empty()) st = call(true);
    }
    if (st != 200) { err = "YouTube Music HTTP " + std::to_string(st); return false; }
    cJSON *j = cJSON_Parse(body.c_str());
    ytm_walk(j, out, 0);
    cJSON_Delete(j);
    if (out.empty()) err = L("no results");
    return !out.empty();
}

// v10.03 (log #67: "Liked songs" -> "no results"): YouTube Music's own pages ignore the TV sign-in token, the YouTube Data
// API accepts it - your liked videos (playlist LL), your playlists (mine=true) and their tracks, played as YouTube Music
inline bool ytm_data_api(const std::string &path, std::vector<Item> &out, std::string &err, bool playlists, const std::string &more_node = "")
{
    // b101: Google answers "accessNotConfigured" when the Data API is not enabled for the sign-in's client (log 11/11: on
    // every library page, after a token refresh and a retry): it will not change during the session - stop asking, so
    // the callers go straight to the TV client instead of waiting for two refused requests each time.
    static std::atomic<bool> data_api_off{false};
    if (data_api_off.load()) { err = L("YouTube Data API not available for this sign-in"); return false; }
    std::string bearer = ytm_bearer();
    if (bearer.empty()) { err = L("sign in to YouTube (YouTube tile) to see your library"); return false; }
    std::string body;
    int st = api_req("GET", "https://www.googleapis.com/youtube/v3/" + path, bearer + "\r\n", "", body, 4 << 20);
    // v1.005 FIX: a 401/403 on the library means the access token expired or was rejected even though ytm_bearer()
    // believed it still valid (clock skew, or Google revoked it). Invalidate the cache, refresh from the saved
    // refresh_token, and retry once. If it still fails, tell the user to sign in again (clear 401/403 message).
    if (st == 401 || st == 403) {
        ytm_access_exp() = 0;
        const std::string b2 = ytm_bearer();
        if (!b2.empty() && b2 != bearer) {
            body.clear();
            st = api_req("GET", "https://www.googleapis.com/youtube/v3/" + path, b2 + "\r\n", "", body, 4 << 20);
        }
    }
    if (st != 200)
    {   // b98: Google's own reason (a 403 is often quotaExceeded or a permission, not an expired sign-in)
        std::string why;
        if (cJSON *ej = cJSON_Parse(body.c_str()))
        {
            const cJSON *eo = cJSON_GetObjectItemCaseSensitive(ej, "error");
            const cJSON *es = eo ? cJSON_GetObjectItemCaseSensitive(eo, "errors") : nullptr;
            if (cJSON_IsArray(es) && cJSON_GetArraySize(es) > 0) why = js(cJSON_GetArrayItem(es, 0), "reason");
            if (why.empty() && eo) why = js(eo, "status");
            cJSON_Delete(ej);
        }
        PPL_W("services", "youtube data api %s: HTTP %d %s | %.200s", path.substr(0, 40).c_str(), st, why.c_str(), body.c_str());
        if (why == "accessNotConfigured" || why == "SERVICE_DISABLED") data_api_off.store(true);   // b101
        if (st == 401) err = L("YouTube sign-in expired: sign in again (YouTube Music, the Account row)");
        else if (st == 403) err = std::string(L("YouTube refused the request: ")) + (why.empty() ? "HTTP 403" : why);
        else err = "YouTube API HTTP " + std::to_string(st) + (why.empty() ? "" : " " + why);
        return false;
    }
    cJSON *j = cJSON_Parse(body.c_str());
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(j, "items");
    for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i)
    {
        const cJSON *e = cJSON_GetArrayItem(items, i);
        const cJSON *sn = cJSON_GetObjectItemCaseSensitive(e, "snippet");
        const cJSON *th = cJSON_GetObjectItemCaseSensitive(sn, "thumbnails");
        std::string img;
        for (const char *q : {"maxres", "high", "medium", "default"}) { img = js(cJSON_GetObjectItemCaseSensitive(th, q), "url"); if (!img.empty()) break; }
        Item it;
        it.title = js(sn, "title");
        it.image = img;
        if (playlists)
        {
            it.id = "ytm:dpl:" + js(e, "id");
            it.sub = L("Your playlist");
            it.folder = true;
            it.type = "Album";
        }
        else
        {
            const std::string vid = js(cJSON_GetObjectItemCaseSensitive(sn, "resourceId"), "videoId");
            if (vid.empty() || it.title == "Deleted video" || it.title == "Private video") continue;
            it.id = "yt:v:" + vid;
            it.play = "ytm:" + vid;
            it.type = "Audio";
            it.sub = js(sn, "videoOwnerChannelTitle");
            const std::size_t t = it.sub.rfind(" - Topic");
            if (t != std::string::npos) it.sub.erase(t);
        }
        out.push_back(std::move(it));
    }
    // v1.005 b39: the next 50 (nextPageToken) as an endless-list item - playlists and liked songs stopped at 50
    const std::string tok = cJSON_IsString(cJSON_GetObjectItemCaseSensitive(j, "nextPageToken")) ? cJSON_GetObjectItemCaseSensitive(j, "nextPageToken")->valuestring : "";
    cJSON_Delete(j);
    if (!tok.empty() && !more_node.empty() && !out.empty())
    {
        Item m; m.id = "more:" + more_node + "|t=" + tok; m.title = L("More results"); m.folder = true;
        out.push_back(std::move(m));
    }
    if (out.empty()) err = L("empty");
    return !out.empty();
}
inline bool ytm_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    // b101: a song opened as a page (an item without its "ytm:" play link) came here as "yt:v:<id>" and got "unknown
    // node" - nothing played (log 11/11 20:17). The YouTube player page plays it, as for the YouTube tile.
    if (node.rfind("yt:v:", 0) == 0) return yt_player(node.substr(5), out, err);
    static const char *kSongs = "EgWKAQIIAWoKEAkQBRAKEAMQBA%3D%3D", *kAlbums = "EgWKAQIYAWoKEAkQAxAEEAoQBQ%3D%3D", *kPlaylists = "EgeKAQQoAEABagoQCRAEEAMQBRAK";
    if (node.empty())
    {
        // v10.03: search first, then YOUR library (signed in to YouTube: liked songs and your playlists), then the suggestions
        {   // b98: an Account row always - signed out: the sign-in; signed in: sign in again (a sign-in Google stopped
            // accepting hid the row and left a library that only answered "expired")
            Item it;
            it.id = "ytm:login";
            it.title = ytm_bearer().empty() ? L("Sign in with QR: your library and saved songs") : L("Google account: sign in again (QR)");
            it.sub = L("YouTube Music has its own account, apart from YouTube");
            it.section = L("Account");
            out.push_back(std::move(it));
            if (!ytm_bearer().empty()) { Item lo = act_item("ytm:logout", L("Sign out of YouTube Music")); lo.section = L("Account"); out.push_back(std::move(lo)); }
        }
        for (const auto &a : {std::make_pair("ytms:search", L("Search tracks")), std::make_pair("ytma:search", L("Search albums")),
                              std::make_pair("ytmp:search", L("Search playlists"))})
        {
            Item it = act_item(a.first, a.second);
            it.section = L("Search");
            out.push_back(std::move(it));
        }
        { // v1.005: always listed (it was hidden when not signed in, so "liked songs" seemed to be missing)
            Item liked = act_item("ytm:b:VLLM", L("Liked songs"), ytm_bearer().empty() ? L("Sign in to YouTube first") : L("Your library"));
            liked.section = L("Your library");
            out.push_back(std::move(liked));
        }
        if (!ytm_bearer().empty())
        {   // b98: YouTube Music's library - the songs saved in it are not the liked ones
            for (const auto &a : {std::make_pair("ytm:b:FEmusic_liked_videos", L("Songs in your library")), std::make_pair("ytm:b:FEmusic_liked_albums", L("Albums in your library")),
                                  std::make_pair("ytm:b:FEmusic_library_corpus_artists", L("Artists in your library"))})
            {
                Item it = act_item(a.first, a.second);
                it.folder = true;
                it.section = L("Your library");
                out.push_back(std::move(it));
            }
            std::vector<Item> lib;
            std::string e2;
            if (!ytm_call("browse", "\"browseId\":\"FEmusic_liked_playlists\"", lib, e2)) // v10.03: else the Data API
            {
                lib.clear();
                ytm_data_api("playlists?part=snippet&mine=true&maxResults=50", lib, e2, true);
            }
            for (Item &it : lib) { it.section = L("Your library"); out.push_back(std::move(it)); }
        }
        // (not signed in: the QR sign-in is the first row - b98)
        for (const char *q : {L("Top 50"), L("Today's hits"), L("Italian rap"), L("80s hits"), L("Lofi"), L("Classical music")})
        {
            Item it = act_item(std::string("ytmp:q:") + q, q, "Playlist");
            it.section = L("Recommended");
            out.push_back(std::move(it));
        }
        err.clear();
        return true;
    }
    auto search = [&](const std::string &q, const char *params) {
        std::string e;
        for (char ch : q) { if (ch == '"' || ch == '\\') e += '\\'; e += ch; }
        return ytm_call("search", "\"query\":\"" + e + "\",\"params\":\"" + std::string(params) + "\"", out, err);
    };
    if (node == "ytm:home") // v10.02: YouTube's Music section = YouTube Music
    {
        Item h;
        h.id = "yt:shelf";
        h.title = "YouTube Music";
        out.push_back(h);
        out.push_back(act_item("ytms:search", L("Search tracks")));
        out.push_back(act_item("ytma:search", L("Search albums")));
        out.push_back(act_item("ytmp:search", L("Search playlists")));
        for (const char *q : {L("Top 50"), L("Today's hits"), L("Italian rap"), L("80s"), L("Lofi"), L("Classical music")})
            out.push_back(act_item(std::string("ytmp:q:") + q, q, "Playlist"));
        Item h2;
        h2.id = "yt:shelf";
        h2.title = L("Top 50");
        out.push_back(h2);
        search(L("Top 50"), kSongs); // the shortcuts stay even if this shelf fails
        err.clear();
        return true;
    }
    if (node.rfind("ytms:q:", 0) == 0) return search(node.substr(7), kSongs);
    if (node.rfind("ytma:q:", 0) == 0) return search(node.substr(7), kAlbums);
    if (node.rfind("ytmp:q:", 0) == 0) return search(node.substr(7), kPlaylists);
    if (node == "ytm:b:FEmusic_liked_videos") // b98: the songs saved in the library - else the liked ones (Data API)
    {
        if (ytm_bearer().empty()) { err = L("Sign in with QR first (the first row of YouTube Music)"); return false; }
        if (ytm_call("browse", "\"browseId\":\"FEmusic_liked_videos\"", out, err) && !out.empty()) return true;
        out.clear();
        return ytm_data_api("playlistItems?part=snippet&maxResults=50&playlistId=LL", out, err, false, "ytm:dpl:LL");
    }
    if (node == "ytm:b:VLLM" && !ytm_bearer().empty())   // b99: the web client refuses the TV sign-in: the TV client reads "LM"
    {
        if (ytm_call("browse", "\"browseId\":\"VLLM\"", out, err) && !out.empty()) return true;
        out.clear();
        std::string e2;
        if (yt_browse_tv("VLLM", out, e2, ytm_bearer()) && !out.empty()) { err.clear(); return true; }
        out.clear();
        PPL_W("services", "ytmusic liked: web %s, tv %s - the Data API next", err.c_str(), e2.c_str());
    }
    if (node == "ytm:b:VLLM") // v10.03: liked songs - YouTube Music, then the Data API (liked videos)
    {
        if (ytm_bearer().empty()) { err = L("Sign in to YouTube first: Settings > Accounts & keys > YouTube"); return false; }
        if (ytm_call("browse", "\"browseId\":\"VLLM\"", out, err)) return true;
        out.clear();
        return ytm_data_api("playlistItems?part=snippet&maxResults=50&playlistId=LL", out, err, false, "ytm:dpl:LL");
    }
    if (node.rfind("ytm:dpl:", 0) == 0) // v10.03: one of your playlists (Data API); b39: "|t=<token>" = the next page
    {
        std::string id = node.substr(8), tok;
        const std::size_t bar = id.find("|t=");
        if (bar != std::string::npos) { tok = id.substr(bar + 3); id.resize(bar); }
        return ytm_data_api("playlistItems?part=snippet&maxResults=50&playlistId=" + id + (tok.empty() ? "" : "&pageToken=" + tok), out, err, false,
                            "ytm:dpl:" + id);
    }
    if (node.rfind("ytm:b:", 0) == 0) return ytm_call("browse", "\"browseId\":\"" + node.substr(6) + "\"", out, err);
    err = "unknown node";
    return false;
}
// "ytm:<videoId>" -> the audio stream, through the YouTube tile's extraction
inline std::string ytm_resolve(const std::string &vid, std::string &err)
{
    std::vector<Item> streams;
    if (!yt_player(vid, streams, err)) return "";
    for (const Item &s : streams) // v10.02: audio only (log #61: a 1800x1080 video decoded just to hear a song -> lag)
        if (s.title == "Audio" && !s.play.empty()) return s.play;
    for (const Item &s : streams)
        if (!s.play.empty()) return s.play;
    err = L("no stream");
    return "";
}

// ================================================================== Invidious
inline std::string inv_instance()
{
    std::string inst;
    if (FILE *f = std::fopen(dp("/data/ps_play/config/invidious.txt"), "rb")) { char ln[200] = {0}; if (std::fgets(ln, sizeof ln, f)) inst = ln; std::fclose(f); }
    while (!inst.empty() && (inst.back() == '\n' || inst.back() == '\r' || inst.back() == '/' || inst.back() == ' ')) inst.pop_back();
    if (!inst.empty()) return inst.rfind("http", 0) == 0 ? inst : "https://" + inst;
    static std::string cached; // the healthiest public instance with the API on
    if (!cached.empty()) return cached;
    std::string body;
    if (api_req("GET", "https://api.invidious.io/instances.json?sort_by=health", "", "", body, 4 << 20) == 200)
    {
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && cached.empty(); ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(cJSON_GetArrayItem(arr, i), 1);
            if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "api")) && js(e, "type") == "https") cached = js(e, "uri");
        }
        cJSON_Delete(arr);
    }
    if (cached.empty()) cached = "https://inv.nadeko.net";
    return cached;
}
inline void inv_videos(const std::string &path, std::vector<Item> &out, std::string &err)
{
    const std::string inst = inv_instance();
    std::string body;
    const int st = api_req("GET", inst + path, "", "", body, 8 << 20);
    if (st != 200) { err = L("instance ") + dav_origin(inst) + L(" not available (HTTP ") + std::to_string(st) + "): sceglierne un'altra"; return; }
    cJSON *arr = cJSON_Parse(body.c_str());
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        if (!js(x, "type").empty() && js(x, "type") != "video") continue;
        const std::string id = js(x, "videoId");
        const cJSON *th = cJSON_GetObjectItemCaseSensitive(x, "videoThumbnails");
        std::string thumb = cJSON_IsArray(th) && cJSON_GetArraySize(th) > 0 ? js(cJSON_GetArrayItem(th, 0), "url") : "";
        if (!thumb.empty() && thumb.rfind("http", 0) != 0) thumb = inst + thumb;
        const int d = std::atoi(js(x, "lengthSeconds").c_str());
        char du[16];
        std::snprintf(du, sizeof du, "%d:%02d", d / 60, d % 60);
        out.push_back(video_item("inv:" + id, js(x, "title"), js(x, "author") + "  \xC2\xB7  " + du, thumb,
                                 inst + "/latest_version?id=" + id + "&itag=22&local=true", js(x, "description")));
    }
    cJSON_Delete(arr);
    if (out.empty() && err.empty()) err = L("no videos");
}

// ================================================================== TED Talks (official RSS, MP4 enclosures)
inline bool ted_list(std::vector<Item> &out, std::string &err)
{
    for (const char *f : {"https://pa.tedcdn.com/feeds/talks.rss", "https://feeds.feedburner.com/TEDTalks_video"})
    {
        out.clear();
        if (pod_feed(f, out, err) && out.size() > 1)
        {
            out.erase(out.begin()); // the "subscribe" row
            for (Item &it : out) it.type = "Video";
            return true;
        }
    }
    if (err.empty()) err = L("TED feed not reachable");
    return false;
}

inline bool more_video_list(const std::string &node, std::vector<Item> &out, std::string &err, bool &handled)
{
    handled = true;
    if (node == "vo:invidious")
    {
        out.push_back(act_item("vo:inv:trending", L("Trending")));
        out.push_back(act_item("vo:inv:popular", L("Popular")));
        out.push_back(act_item("inv:search", L("Search")));
        out.push_back(act_item("invinst:search", L("Choose the instance"), L("Now: ") + dav_origin(inv_instance())));
        return true;
    }
    if (node == "vo:inv:trending") { inv_videos("/api/v1/trending?region=" + region::country(), out, err); return !out.empty(); }
    if (node == "vo:inv:popular") { inv_videos("/api/v1/popular", out, err); return !out.empty(); }
    if (node.rfind("inv:q:", 0) == 0) { inv_videos("/api/v1/search?type=video&q=" + urlenc(node.substr(6)), out, err); return !out.empty(); }
    if (node.rfind("invinst:q:", 0) == 0)
    {
        ::mkdir(dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(dp("/data/ps_play/config/invidious.txt"), "wb")) { std::fprintf(f, "%s\n", node.substr(10).c_str()); std::fclose(f); }
        return more_video_list("vo:invidious", out, err, handled);
    }
    if (node == "vo:ted") // v10.02: TED as a grid (latest talks)
    {
        const bool ok = ted_list(out, err);
        for (auto &it : out) if (!it.play.empty()) it.section = L("Latest talks");
        return ok;
    }
    handled = false;
    return false;
}


// ================================================================== v10.02: Cloud gaming page (kind "cloudgaming")
// Moonlight is PS Play's own native client (Sunshine / GeForce Experience on your PC). Xbox Cloud Gaming, GeForce NOW,
// Amazon Luna and Boosteroid have closed streaming protocols and hand their stream tokens only to their own apps, so
// no third-party native client can play them; their rows explain this and keep an optional browser launch.
inline Item cg_sec(const char *id, const char *name, const char *icon, const std::string &sub);
inline Item cg_tile(const char *id, const char *name, const char *icon, const std::string &sub)
{
    Item it;
    it.id = id;
    it.title = name;
    it.image = svc_icon_url(icon); // shipped asset or a web URL, cached by the CoverCache
    it.sub = sub;
    it.type = "Virtual";
    it.folder = true;
    return it;
}
inline Item cg_sec(const char *id, const char *name, const char *icon, const std::string &sub)
{
    Item it = cg_tile(id, name, icon, sub);
    it.section = "Cloud gaming";
    return it;
}
inline bool cg_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        // each service a tile with its own cached icon
        out.push_back(cg_sec("cg:moonlight", "Moonlight", "moonlight",
                              L("Native client: stream the games of your own PC (Sunshine or GeForce Experience)")));
        out.push_back(cg_sec("cg:xcloud", "Xbox Cloud Gaming", "xcloud",
                              L("PS Play's native client: sign in, your games, play in the cloud with the DualSense")));
        // v1.005: Steam removed; Remote Desktop (VNC) added to cloud gaming.
        out.push_back(cg_sec("cg:vnc", "Remote Desktop", "remotedesktop",
                              L("Control a remote PC's screen over VNC (server, port, password)")));
        out.push_back(cg_sec("cg:gfn", "GeForce NOW", "geforcenow", std::string(L("Your PC games streamed by NVIDIA")) + "  \xC2\xB7  " + L("in development")));
        return true;
    }
    if (node == "cg:gfn") // GeForce NOW - what we have today, with the state made clear
    {
        Item h;
        h.title = "GeForce NOW  \xC2\xB7  " + std::string(L("IN DEVELOPMENT"));
        h.sub = L("The native client is being built. What works so far:");
        h.folder = true;
        h.type = "Virtual";
        out.push_back(h);
        auto row = [&](const char *t, const char *sub = "") { Item r; r.title = L(t); r.sub = sub[0] ? L(sub) : ""; r.folder = true; r.type = "Virtual"; out.push_back(r); };
        row("\xE2\x9C\x93 Transport ready", "The WebRTC stack built for Xbox Cloud (ICE, DTLS-SRTP, H.264, Opus) also fits GeForce NOW.");
        row("\xE2\x97\x8B Sign-in and session", "NVIDIA's sign-in, zone choice and CloudMatch session request still have to be added.");
        row("\xE2\x97\x8B Signalling format", "The SDP/ICE exchange format is being worked out from network captures.");
        Item w;
        w.id = "cgweb:https://play.geforcenow.com";
        w.title = L("Open play.geforcenow.com in the PS5 browser for now");
        w.sub = L("Controller and video depend on the PS5 browser's support");
        w.folder = true;
        w.type = "Virtual";
        out.push_back(w);
        return true;
    }
    if (node.rfind("cg:info:", 0) == 0)
    {
        const std::string id = node.substr(8);
        const char *name = id == "luna" ? "Amazon Luna" : "Boosteroid";
        const char *url = id == "luna" ? "https://luna.amazon.com" : "https://cloud.boosteroid.com";
        Item h;
        h.title = std::string(name) + "  \xC2\xB7  " + L("IN DEVELOPMENT");
        h.folder = true;
        h.type = "Virtual";
        out.push_back(h);
        auto row = [&](const char *t, const char *sub = "") { Item r; r.title = L(t); r.sub = sub[0] ? L(sub) : ""; r.folder = true; r.type = "Virtual"; out.push_back(r); };
        row("It uses WebRTC, like the others", "The transport stack is ready; this service's own sign-in and session are not reverse-engineered yet.");
        row("The alternative that works today", "Moonlight: play the games installed on your PC, streamed to the PS5.");
        Item w;
        w.id = std::string("cgweb:") + url;
        w.title = L("Open the website in the PS5 browser for now");
        w.sub = L("Controller and video depend on the PS5 browser's support");
        w.folder = true;
        w.type = "Virtual";
        out.push_back(w);
        return true;
    }
    err = "unknown node";
    return false;
}

} // namespace ms
} // namespace psplay
