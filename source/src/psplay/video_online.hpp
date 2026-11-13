// PS Play v10.02 - free video on the media-server framework, no account:
//   "video": Twitch (live channels by name, top live, saved channels; HLS through the public web player's access
//            token, as streamlink does - may break when Twitch changes it), PeerTube (SepiaSearch + trending on a few
//            big instances), Dailymotion (trending Italy, search; HLS from the player metadata), Internet Archive
//            (public-domain feature films, classic TV, cartoons).
//   "freetv": free and legal TV channels from the iptv-org lists (Italy, news, by category, by country): RaiPlay,
//            La7, Euronews, Sky TG24, NASA, Red Bull TV, Pluto TV channels and many more.
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/region.hpp"

#include <cctype>
#include <cstring>
#include <cstdio>
#include <sys/stat.h>
#include <cstdlib>
#include <ctime>
#include <initializer_list>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{

inline Item video_item(const std::string &id, const std::string &title, const std::string &sub, const std::string &image,
                       const std::string &play, const std::string &overview = "")
{
    Item it;
    it.id = id;
    it.title = title;
    it.sub = sub;
    it.image = image;
    it.play = play;
    it.overview = overview.substr(0, 900);
    it.type = "Video";
    return it;
}

// ================================================================== Twitch
static const char *kTwitchCid = "kimne78kx3ncx6brgo4mv6wki5h1ko"; // the public web player's client id
inline std::string tw_gql(const std::string &json, std::string &body)
{
    const int st = api_req("POST", "https://gql.twitch.tv/gql", std::string("Client-ID: ") + kTwitchCid + "\r\nContent-Type: application/json\r\n",
                           json, body, 4 << 20);
    return std::to_string(st);
}
inline std::string tw_esc(const std::string &s)
{
    std::string o;
    for (char c : s) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}
// "twitch:<login>" -> the channel's HLS master playlist
inline std::string tw_resolve(const std::string &login, std::string &err)
{
    std::string body;
    const std::string q = "{\"operationName\":\"PlaybackAccessToken_Template\",\"query\":\"query PlaybackAccessToken_Template($login: String!, "
                          "$isLive: Boolean!, $vodID: ID!, $isVod: Boolean!, $playerType: String!) { streamPlaybackAccessToken(channelName: $login, "
                          "params: {platform: \\\"web\\\", playerBackend: \\\"mediaplayer\\\", playerType: $playerType}) @include(if: $isLive) { value "
                          "signature __typename } videoPlaybackAccessToken(id: $vodID, params: {platform: \\\"web\\\", playerBackend: "
                          "\\\"mediaplayer\\\", playerType: $playerType}) @include(if: $isVod) { value signature __typename } }\","
                          "\"variables\":{\"isLive\":true,\"login\":\"" + tw_esc(login) + "\",\"isVod\":false,\"vodID\":\"\",\"playerType\":\"site\"}}";
    tw_gql(q, body);
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "streamPlaybackAccessToken");
    const std::string value = js(t, "value"), sig = js(t, "signature");
    cJSON_Delete(r);
    if (value.empty()) { err = L("channel not live or no token"); return ""; }
    char p[16];
    std::snprintf(p, sizeof p, "%d", std::rand() % 9000000 + 1000000);
    return "https://usher.ttvnw.net/api/channel/hls/" + tw_esc(login) + ".m3u8?allow_source=true&allow_audio_only=true&fast_bread=true&p=" + p +
           "&player_backend=mediaplayer&playlist_include_framerate=true&sig=" + sig + "&token=" + urlenc(value);
}
inline void tw_top(const std::string &lang, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const std::string filter = lang.empty() ? "" : ", options: {broadcasterLanguages: [" + lang + "]}";
    const std::string q = "{\"query\":\"query { streams(first: 100" + filter + ") { edges { node { title viewersCount "
                          "previewImageURL(width: 440, height: 248) broadcaster { login displayName } game { name } } } } }\"}";
    const std::string st = tw_gql(q, body);
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *edges = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "streams"), "edges");
    for (int i = 0; cJSON_IsArray(edges) && i < cJSON_GetArraySize(edges); ++i)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(edges, i), "node");
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(n, "broadcaster");
        const std::string login = js(b, "login");
        if (login.empty()) continue;
        Item it = video_item("tw:" + login, js(b, "displayName"), js(cJSON_GetObjectItemCaseSensitive(n, "game"), "name") + "  \xC2\xB7  " +
                                                                       js(n, "viewersCount") + L(" viewers"),
                             js(n, "previewImageURL"), "twitch:" + login, js(n, "title"));
        it.type = "Live";
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("channel list not available (HTTP ") + st + L("): open a channel by name");
}

// ---- v10.02: Twitch categories, channel pages (live, past broadcasts, clips), VOD and clip playback (queries as twispero)
inline std::string tw_jstr(const std::string &v)
{
    std::string o = "\"";
    for (char c : v) { if (c == '"' || c == '\\') o += '\\'; if (static_cast<unsigned char>(c) >= 0x20) o += c; }
    return o + "\"";
}
inline cJSON *tw_q(const std::string &query, const std::string &vars_json, std::string &st)
{
    std::string q;
    for (char c : query) { if (c == '"' || c == '\\') q += '\\'; q += c; }
    std::string body;
    st = tw_gql("{\"query\":\"" + q + "\",\"variables\":" + (vars_json.empty() ? "{}" : vars_json) + "}", body);
    return cJSON_Parse(body.c_str());
}
inline const cJSON *tw_path(const cJSON *o, std::initializer_list<const char *> keys)
{
    for (const char *k : keys) o = cJSON_GetObjectItemCaseSensitive(o, k);
    return o;
}
inline std::string tw_dur(int s) { char b[32]; if (s >= 3600) std::snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60); return b; }
inline void tw_games(std::vector<Item> &out, const char *section)
{
    std::string st;
    cJSON *r = tw_q("query { games(first: 40) { edges { node { name displayName viewersCount boxArtURL(width: 285, height: 380) } } } }", "", st);
    const cJSON *e = tw_path(r, {"data", "games", "edges"});
    for (int i = 0; cJSON_IsArray(e) && i < cJSON_GetArraySize(e); ++i)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(e, i), "node");
        const std::string name = js(n, "name");
        if (name.empty()) continue;
        Item it;
        it.id = "vo:tw:game:" + name;
        it.title = js(n, "displayName").empty() ? name : js(n, "displayName");
        it.sub = js(n, "viewersCount") + L(" viewers");
        it.image = js(n, "boxArtURL");
        it.type = "Movie"; // poster card
        it.folder = true;
        it.section = L(section);
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
}
inline void tw_clips(const cJSON *edges, std::vector<Item> &out, const char *section)
{
    for (int i = 0; cJSON_IsArray(edges) && i < cJSON_GetArraySize(edges); ++i)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(edges, i), "node");
        const std::string slug = js(n, "slug");
        if (slug.empty()) continue;
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(n, "durationSeconds");
        Item it = video_item("twc:" + slug, js(n, "title"),
                             js(tw_path(n, {"broadcaster"}), "displayName") + "  \xC2\xB7  " + js(n, "viewCount") + L(" views") + "  \xC2\xB7  " +
                                 tw_dur(cJSON_IsNumber(d) ? static_cast<int>(d->valuedouble) : 0),
                             js(n, "thumbnailURL"), "twclip:" + slug);
        it.section = L(section);
        out.push_back(std::move(it));
    }
}
inline bool tw_game_page(const std::string &game, std::vector<Item> &out, std::string &err)
{
    std::string st;
    cJSON *r = tw_q("query($n: String!) { game(name: $n) { streams(first: 60) { edges { node { title viewersCount previewImageURL(width: 440, height: 248) "
                    "broadcaster { login displayName } } } } clips(first: 30, criteria: {period: LAST_WEEK}) { edges { node { slug title viewCount "
                    "durationSeconds thumbnailURL broadcaster { login displayName } } } } } }", "{\"n\":" + tw_jstr(game) + "}", st);
    const cJSON *g = tw_path(r, {"data", "game"});
    const cJSON *e = tw_path(g, {"streams", "edges"});
    for (int i = 0; cJSON_IsArray(e) && i < cJSON_GetArraySize(e); ++i)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(e, i), "node");
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(n, "broadcaster");
        const std::string login = js(b, "login");
        if (login.empty()) continue;
        Item it = video_item("tw:" + login, js(b, "displayName"), js(n, "viewersCount") + L(" viewers"), js(n, "previewImageURL"), "twitch:" + login, js(n, "title"));
        it.type = "Live";
        it.section = L("Live");
        out.push_back(std::move(it));
    }
    tw_clips(tw_path(g, {"clips", "edges"}), out, "Clips of the week");
    cJSON_Delete(r);
    if (out.empty()) err = "Twitch HTTP " + st;
    return !out.empty();
}
inline bool tw_channel_page(const std::string &login, std::vector<Item> &out, std::string &err)
{
    std::string st;
    cJSON *r = tw_q("query($l: String!) { user(login: $l) { displayName stream { title viewersCount previewImageURL(width: 440, height: 248) } "
                    "videos(first: 30, type: ARCHIVE, sort: TIME) { edges { node { id title lengthSeconds viewCount previewThumbnailURL(width: 440, height: 248) publishedAt } } } "
                    "clips(first: 30, criteria: {period: LAST_MONTH}) { edges { node { slug title viewCount durationSeconds thumbnailURL broadcaster { displayName } } } } } }",
                    "{\"l\":" + tw_jstr(login) + "}", st);
    const cJSON *u = tw_path(r, {"data", "user"});
    if (!u || cJSON_IsNull(u)) { cJSON_Delete(r); err = L("channel not found"); return false; }
    const cJSON *live = cJSON_GetObjectItemCaseSensitive(u, "stream");
    if (live && !cJSON_IsNull(live))
    {
        Item it = video_item("tw:" + login, L("LIVE NOW: ") + js(u, "displayName"), js(live, "viewersCount") + L(" viewers"), js(live, "previewImageURL"),
                             "twitch:" + login, js(live, "title"));
        it.type = "Live";
        it.section = L("Live");
        out.push_back(std::move(it));
    }
    const cJSON *v = tw_path(u, {"videos", "edges"});
    for (int i = 0; cJSON_IsArray(v) && i < cJSON_GetArraySize(v); ++i)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(v, i), "node");
        const std::string id = js(n, "id");
        if (id.empty()) continue;
        const cJSON *ls = cJSON_GetObjectItemCaseSensitive(n, "lengthSeconds");
        Item it = video_item("twv:" + id, js(n, "title"), js(n, "publishedAt").substr(0, 10) + "  \xC2\xB7  " + tw_dur(cJSON_IsNumber(ls) ? static_cast<int>(ls->valuedouble) : 0),
                             js(n, "previewThumbnailURL"), "twvod:" + id);
        it.section = L("Past broadcasts");
        out.push_back(std::move(it));
    }
    tw_clips(tw_path(u, {"clips", "edges"}), out, "Clips");
    cJSON_Delete(r);
    if (out.empty()) err = L("no live, videos or clips");
    return !out.empty();
}
inline std::string tw_vod_resolve(const std::string &id, std::string &err)
{
    std::string st;
    cJSON *r = tw_q("query($id: ID!) { videoPlaybackAccessToken(id: $id, params: {platform: \"web\", playerBackend: \"mediaplayer\", playerType: \"site\"}) { value signature } }",
                    "{\"id\":" + tw_jstr(id) + "}", st);
    const cJSON *t = tw_path(r, {"data", "videoPlaybackAccessToken"});
    const std::string value = js(t, "value"), sig = js(t, "signature");
    cJSON_Delete(r);
    if (value.empty()) { err = L("video not available (subscribers only?)"); return ""; }
    return "https://usher.ttvnw.net/vod/" + tw_esc(id) + ".m3u8?allow_audio_only=true&allow_source=true&supported_codecs=avc1&sig=" + sig + "&token=" + urlenc(value);
}
inline std::string tw_clip_resolve(const std::string &slug, std::string &err)
{
    std::string st;
    cJSON *r = tw_q("query($s: ID!) { clip(slug: $s) { videoQualities { quality sourceURL } playbackAccessToken(params: {platform: \"web\", playerBackend: \"mediaplayer\", playerType: \"site\"}) { value signature } } }",
                    "{\"s\":" + tw_jstr(slug) + "}", st);
    const cJSON *c = tw_path(r, {"data", "clip"});
    const cJSON *q = cJSON_GetObjectItemCaseSensitive(c, "videoQualities");
    std::string src;
    for (int i = 0; cJSON_IsArray(q) && i < cJSON_GetArraySize(q) && src.empty(); ++i) src = js(cJSON_GetArrayItem(q, i), "sourceURL"); // the best first
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(c, "playbackAccessToken");
    const std::string value = js(t, "value"), sig = js(t, "signature");
    cJSON_Delete(r);
    if (src.empty() || value.empty()) { err = L("clip not available"); return ""; }
    return src + "?sig=" + sig + "&token=" + urlenc(value);
}
inline std::string tw_saved_path() { return std::string(dp("/data/ps_play/config")) + "/twitch_channels.txt"; }

// ================================================================== PeerTube
// v1.005 b39: endless lists. video_list sets these for a paged node ("|p=N" = page N); the service functions add their page
// parameter and, after a full page, a "more:" item that the grid fetches by itself near the end (see ms_update)
namespace vpage { inline thread_local std::string node; inline thread_local int page = 1; }
inline void vpage_more(std::vector<Item> &out, std::size_t added, std::size_t full)
{
    if (vpage::node.empty() || added < full) return;
    Item m; m.id = "more:" + vpage::node + "|p=" + std::to_string(vpage::page + 1); m.title = L("More results"); m.folder = true;
    out.push_back(std::move(m));
}
inline void pt_videos(const std::string &url_in, bool sepia, std::vector<Item> &out, std::string &err)
{
    // v1.005 b39: page N = start (N-1)*count
    const std::size_t cpos = url_in.find("count=");
    const int vcount = cpos == std::string::npos ? 40 : std::max(1, std::atoi(url_in.c_str() + cpos + 6));
    const std::string url = vpage::page > 1 ? url_in + "&start=" + std::to_string((vpage::page - 1) * vcount) : url_in;
    const std::size_t vb_ = out.size();
    std::string body;
    const int st = api_req("GET", url, "", "", body, 8 << 20);
    if (st != 200) { err = "PeerTube HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "data");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const std::string uuid = js(x, "uuid");
        std::string host = js(cJSON_GetObjectItemCaseSensitive(x, "account"), "host");
        if (host.empty()) host = js(cJSON_GetObjectItemCaseSensitive(x, "channel"), "host");
        std::string thumb = js(x, "thumbnailUrl");
        if (thumb.empty() && !js(x, "thumbnailPath").empty()) thumb = "https://" + host + js(x, "thumbnailPath");
        const int d = std::atoi(js(x, "duration").c_str());
        char du[16];
        std::snprintf(du, sizeof du, "%d:%02d", d / 60, d % 60);
        out.push_back(video_item("pt:" + host + ":" + uuid, js(x, "name"), js(cJSON_GetObjectItemCaseSensitive(x, "channel"), "displayName") +
                                                                               "  \xC2\xB7  " + du + "  \xC2\xB7  " + host,
                                 thumb, "peertube:" + host + "/" + uuid, js(x, "description")));
    }
    (void)sepia;
    cJSON_Delete(r);
    if (out.empty()) err = L("no videos");
    vpage_more(out, out.size() - vb_, static_cast<std::size_t>(vcount));
}
inline std::string pt_resolve(const std::string &host_uuid, std::string &err)
{
    std::string body;
    const std::size_t sl = host_uuid.find('/');
    const std::string host = host_uuid.substr(0, sl), uuid = host_uuid.substr(sl + 1);
    if (api_req("GET", "https://" + host + "/api/v1/videos/" + uuid, "", "", body, 4 << 20) != 200) { err = L("video not available"); return ""; }
    cJSON *r = cJSON_Parse(body.c_str());
    std::string url;
    const cJSON *sp = cJSON_GetObjectItemCaseSensitive(r, "streamingPlaylists");
    if (cJSON_IsArray(sp) && cJSON_GetArraySize(sp) > 0) url = js(cJSON_GetArrayItem(sp, 0), "playlistUrl");
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(r, "files");
    if (url.empty() && cJSON_IsArray(files) && cJSON_GetArraySize(files) > 0) url = js(cJSON_GetArrayItem(files, 0), "fileUrl");
    cJSON_Delete(r);
    if (url.empty()) err = L("no stream in the video");
    return url;
}

// ================================================================== Dailymotion
inline void dm_videos(const std::string &query, std::vector<Item> &out, std::string &err)
{
    const std::size_t vb_ = out.size();   // v1.005 b39
    std::string body;
    const int st = api_req("GET", "https://api.dailymotion.com/videos?fields=id,title,thumbnail_360_url,duration,owner.screenname,description"
                                  "&limit=60" + query + (vpage::page > 1 ? "&page=" + std::to_string(vpage::page) : std::string()), "", "", body, 8 << 20);
    if (st != 200) { err = "Dailymotion HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "list");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const int d = std::atoi(js(x, "duration").c_str());
        char du[16];
        std::snprintf(du, sizeof du, "%d:%02d", d / 60, d % 60);
        out.push_back(video_item("dm:" + js(x, "id"), js(x, "title"), js(x, "owner.screenname") + "  \xC2\xB7  " + du, js(x, "thumbnail_360_url"),
                                 "dailymotion:" + js(x, "id"), js(x, "description")));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no videos");
    vpage_more(out, out.size() - vb_, 60);
}
inline std::string dm_resolve(const std::string &id, std::string &err)
{
    std::string body;
    if (api_req("GET", "https://www.dailymotion.com/player/metadata/video/" + id, "", "", body, 4 << 20) != 200) { err = L("video not available"); return ""; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *auto_q = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "qualities"), "auto");
    const std::string url = cJSON_IsArray(auto_q) && cJSON_GetArraySize(auto_q) > 0 ? js(cJSON_GetArrayItem(auto_q, 0), "url") : "";
    const std::string e = js(cJSON_GetObjectItemCaseSensitive(r, "error"), "title");
    cJSON_Delete(r);
    if (url.empty()) { err = e.empty() ? L("stream not available") : e; return url; }
    // v10.02: cdndirector answers with a redirect to a master playlist the player could not open (log: "Input/output
    // error"). Follow it here and hand the player the best variant playlist directly (absolute URL).
    std::string master, final_url;
    if (http_get(url, master, 1 << 20, &final_url) == 200 && master.find("#EXTM3U") != std::string::npos)
    {
        const std::string base = final_url.empty() ? url : final_url;
        const std::string dir = base.substr(0, base.find('?')).substr(0, base.substr(0, base.find('?')).rfind('/') + 1);
        long best_bw = -1;
        std::string best;
        std::size_t p = 0;
        while ((p = master.find("#EXT-X-STREAM-INF:", p)) != std::string::npos)
        {
            const std::size_t eol = master.find('\n', p);
            if (eol == std::string::npos) break;
            const std::string info = master.substr(p, eol - p);
            std::size_t ln = eol + 1, le = master.find('\n', ln);
            std::string uri = master.substr(ln, le == std::string::npos ? std::string::npos : le - ln);
            while (!uri.empty() && (uri.back() == '\r' || uri.back() == ' ')) uri.pop_back();
            long bw = 0;
            if (const std::size_t b = info.find("BANDWIDTH="); b != std::string::npos) bw = std::atol(info.c_str() + b + 10);
            if (!uri.empty() && uri[0] != '#' && bw <= 6500000 && bw > best_bw) // up to ~1080p
            {
                best_bw = bw;
                best = uri.rfind("http", 0) == 0 ? uri : dir + uri;
            }
            p = eol + 1;
        }
        if (!best.empty()) return best;
        if (!final_url.empty()) return final_url;
    }
    return url;
}

// ================================================================== Internet Archive films
inline void ia_films(const std::string &q, std::vector<Item> &out, std::string &err)
{
    const std::size_t vb_ = out.size();   // v1.005 b39
    std::string body;
    const int st = api_req("GET", "https://archive.org/advancedsearch.php?q=" + urlenc(q + " AND mediatype:movies") +
                                      "&fl[]=identifier&fl[]=title&fl[]=year&fl[]=description&sort[]=downloads+desc&rows=120&output=json" +
                                      (vpage::page > 1 ? "&page=" + std::to_string(vpage::page) : std::string()),
                           "", "", body, 8 << 20);
    if (st != 200) { err = "Internet Archive HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "response"), "docs");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *d = cJSON_GetArrayItem(arr, i);
        const std::string id = js(d, "identifier");
        Item it = folder_item("iav:" + id, js(d, "title"), js(d, "year"), "https://archive.org/services/img/" + id, "Movie");
        it.overview = strip_tags(js(d, "description")).substr(0, 700);
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no titles");
    vpage_more(out, out.size() - vb_, 120);
}
inline void ia_video_files(const std::string &id, std::vector<Item> &out, std::string &err)
{
    std::string body;
    if (api_req("GET", "https://archive.org/metadata/" + urlenc(id), "", "", body, 8 << 20) != 200) { err = L("title not available"); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *md = cJSON_GetObjectItemCaseSensitive(r, "metadata");
    const std::string title = js(md, "title"), desc = strip_tags(js(md, "description"));
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(r, "files");
    for (int pass = 0; pass < 2 && out.empty(); ++pass) // h.264 MP4 first, then any MPEG4
        for (int i = 0; cJSON_IsArray(files) && i < cJSON_GetArraySize(files); ++i)
        {
            const cJSON *f = cJSON_GetArrayItem(files, i);
            const std::string fmt = js(f, "format"), name = js(f, "name");
            if (pass == 0 ? (fmt != "h.264" && fmt != "h.264 IA" && fmt != "MPEG4") : name.find(".mp4") == std::string::npos) continue;
            out.push_back(video_item("ia:" + id + "/" + name, js(f, "title").empty() ? title : js(f, "title"), name,
                                     "https://archive.org/services/img/" + id,
                                     "https://archive.org/download/" + urlenc(id) + "/" + urlenc(name), desc));
        }
    cJSON_Delete(r);
    if (out.empty()) err = L("no playable video file");
}


// ================================================================== Vimeo (a link or id), Odysee (search), Kick (channel by name)
inline std::string vimeo_resolve(const std::string &id, std::string &err)
{
    std::string body;
    if (api_req("GET", "https://player.vimeo.com/video/" + id + "/config", "Referer: https://vimeo.com/\r\n", "", body, 4 << 20) != 200)
    { err = L("Vimeo video not available (private or not embeddable?)"); return ""; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *hls = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "request"), "files"), "hls");
    const std::string def = js(hls, "default_cdn");
    const cJSON *cdns = cJSON_GetObjectItemCaseSensitive(hls, "cdns");
    std::string url = js(cJSON_GetObjectItemCaseSensitive(cdns, def.c_str()), "url");
    if (url.empty() && cdns && cdns->child) url = js(cdns->child, "url");
    cJSON_Delete(r);
    if (url.empty()) err = L("Vimeo stream not found");
    return url;
}
inline std::string vimeo_id(const std::string &link)
{
    std::string id;
    for (std::size_t i = link.size(); i > 0; --i) // the last run of digits
    {
        const char c = link[i - 1];
        if (c >= '0' && c <= '9') id.insert(id.begin(), c);
        else if (!id.empty()) break;
    }
    return id;
}
inline void odysee_search(const std::string &q, std::vector<Item> &out, std::string &err)
{
    const std::size_t vb_ = out.size();   // v1.005 b39
    std::string body;
    if (api_req("GET", "https://lighthouse.odysee.tv/search?size=50&mediaType=video&s=" + urlenc(q) + (vpage::page > 1 ? "&from=" + std::to_string((vpage::page - 1) * 50) : std::string()), "", "", body, 4 << 20) != 200) { err = L("Odysee search failed"); return; }
    cJSON *arr = cJSON_Parse(body.c_str());
    std::string urls;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        urls += std::string(urls.empty() ? "" : ",") + "\"lbry://" + js(x, "name") + "#" + js(x, "claimId") + "\"";
    }
    cJSON_Delete(arr);
    if (urls.empty()) { err = L("no results"); return; }
    if (api_req("POST", "https://api.na-backend.odysee.com/api/v1/proxy?m=resolve", "Content-Type: application/json\r\n",
                "{\"jsonrpc\":\"2.0\",\"method\":\"resolve\",\"params\":{\"urls\":[" + urls + "]}}", body, 8 << 20) != 200)
    { err = L("Odysee not reachable"); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    for (const cJSON *c = res ? res->child : nullptr; c; c = c->next)
    {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(c, "value");
        const std::string sd = js(cJSON_GetObjectItemCaseSensitive(v, "source"), "sd_hash"), name = js(c, "name"), cid = js(c, "claim_id");
        if (sd.size() < 6 || name.empty()) continue;
        const int d = std::atoi(js(cJSON_GetObjectItemCaseSensitive(v, "video"), "duration").c_str());
        char du[16];
        std::snprintf(du, sizeof du, "%d:%02d", d / 60, d % 60);
        out.push_back(video_item("od:" + cid, js(v, "title"), js(cJSON_GetObjectItemCaseSensitive(c, "signing_channel"), "name") + "  \xC2\xB7  " + du,
                                 js(cJSON_GetObjectItemCaseSensitive(v, "thumbnail"), "url"),
                                 "https://player.odycdn.com/api/v3/streams/free/" + urlenc(name) + "/" + cid + "/" + sd.substr(0, 6),
                                 js(v, "description")));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no playable video");
    vpage_more(out, out.size() - vb_, 40);
}
inline std::string kick_resolve(const std::string &slug, std::string &err)
{
    std::string body;
    std::string sl;
    for (char c : slug) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') sl += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const int st = api_req("GET", "https://kick.com/api/v2/channels/" + sl,
                           "Accept: application/json\r\nUser-Agent: Mozilla/5.0 (PlayStation 5) AppleWebKit/605.1.15\r\n", "", body, 4 << 20);
    if (st == 403) { err = L("Kick blocks requests that are not from a browser (Cloudflare)"); return ""; }
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string url = js(r, "playback_url");
    const bool live = cJSON_GetObjectItemCaseSensitive(r, "livestream") && !cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(r, "livestream"));
    cJSON_Delete(r);
    if (url.empty() || !live) { err = st == 200 ? L("the channel is not live") : L("Kick channel not found (HTTP ") + std::to_string(st) + ")"; return ""; }
    return url;
}

inline bool video_list(const std::string &node_in, std::vector<Item> &out, std::string &err)
{
    // v1.005 b39: "|p=N" (the endless lists' "more:" item) = page N of the same node
    std::string node = node_in;
    vpage::page = 1;
    { const std::size_t bar = node.rfind("|p="); if (bar != std::string::npos) { vpage::page = std::max(1, std::atoi(node.c_str() + bar + 3)); node.resize(bar); } }
    vpage::node.clear();
    for (const char *pfx : {"vo:dm:", "dmv:q:", "vo:ia:", "iav:q:", "ody:q:", "vo:pt:", "ptv:q:"})
        if (node.rfind(pfx, 0) == 0) { vpage::node = node; break; }
    if (node.empty())
    {
        out.push_back(act_item("vo:twitch", "Twitch", L("Live")));
        out.push_back(act_item("vo:peertube", "PeerTube", L("Free federated video")));
        out.push_back(act_item("vo:dailymotion", "Dailymotion"));
        out.push_back(act_item("vo:archive", "Internet Archive", L("Public-domain films and TV")));
        out.push_back(act_item("vo:ted", "TED Talks", L("The latest talks")));
        out.push_back(act_item("ody:search", "Odysee", L("Search videos")));
        out.push_back(act_item("vim:search", "Vimeo", L("Open a video from a link or number")));
        out.push_back(act_item("kick:search", "Kick", L("Open a channel by name (may be blocked)")));
        return true;
    }
    if (node == "vo:odysee") // v10.02: start nodes of the MediaHub cards
    {
        out.push_back(act_item("ody:search", L("Search Odysee")));
        std::string e; // v10.02: content shown at once, one grid section per topic (L1/R1)
        for (const char *q : {"technology", "news", "gaming", "documentaries", "music"})
        {
            const std::size_t b = out.size();
            odysee_search(q, out, e);
            for (std::size_t i = b; i < out.size(); ++i) out[i].section = L(q);
        }
        return true;
    }
    if (node == "vo:vimeo")
    {
        out.push_back(act_item("vim:search", L("Open a Vimeo video"), L("Paste the link or the video number")));
        return true;
    }
    if (node == "vo:kick")
    {
        out.push_back(act_item("kick:search", L("Open a Kick channel by name"), L("Kick may block apps with Cloudflare")));
        // v10.02: Kick's live directory is behind Cloudflare - a built-in list of the most followed channels instead
        // (StreamsCharts / Dexerto rankings 2026). A channel that is offline says so when opened.
        static const char *kTop[] = {
            "westcol", "adinross", "absi", "spreen", "sxb", "elzeein", "lonche", "elraenn", "mrstiventc", "atro",
            "davooxeneize", "lacobraaa", "robleis", "xqc", "roshtein", "mellstroy", "syztmz", "trainwreckstv", "amouranth",
            "iceposeidon", "n3on", "sneako", "hstikkytokky", "cuffem", "suspendas", "classybeef", "deuceace", "jynxzi",
            "ibai", "thegrefg", "illojuan", "casimiro", "coscu", "momo", "brunenger", "goncho", "juansguarnizo", "rivers_gg",
            "aminematue", "zackrawrr", "hasanabi", "kaicenat", "nickmercs", "summit1g", "shroud", "tfue", "timthetatman",
            "drdisrespect", "destiny", "asmongold", "loltyler1", "sodapoppin", "mizkif", "esfandtv", "pokimane", "valkyrae",
            "jidion", "duke_dennis", "fanum", "agent00", "sketch", "tylil", "cinna", "emiru", "jasontheween", "stableronaldo",
            "lacy", "plaqueboymax", "ninja", "nadia", "bradleyjames", "evelone", "buster", "mazellovvv", "papich",
            "gaules", "loud_coringa", "casimiromiguel", "elspreen", "auronplay", "rubius", "elmariana", "quackity", "biyin",
            "zeling", "mrkeroro10", "ricoy", "aquino", "carreraaa", "rivers", "nimu", "lit_killah", "duki", "nicodeptoo",
            "brunocalvo", "tanizen", "kingteka", "ampeterby7", "knekro"};
        for (const char *c : kTop)
        {
            Item it = video_item(std::string("kick:") + c, c, L("Kick live channel"), "", std::string("kick:") + c);
            it.type = "Live";
            it.section = L("Popular channels");
            out.push_back(std::move(it));
        }
        return true;
    }
    if (node.rfind("ody:q:", 0) == 0) { odysee_search(node.substr(6), out, err); return !out.empty(); }
    if (node.rfind("vim:q:", 0) == 0)
    {
        const std::string id = vimeo_id(node.substr(6));
        if (id.empty()) { err = L("invalid Vimeo link"); return false; }
        out.push_back(video_item("vim:" + id, L("Vimeo video ") + id, L("Cross to watch"), "", "vimeo:" + id));
        return true;
    }
    if (node.rfind("kick:q:", 0) == 0)
    {
        std::string slug;
        for (char c : node.substr(7)) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') slug += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        Item it = video_item("kick:" + slug, slug, L("Cross to watch live"), "", "kick:" + slug);
        it.type = "Live";
        out.push_back(std::move(it));
        return true;
    }
    // --- Twitch
    if (node == "vo:twitch")
    {
        out.push_back(act_item("twch:search", L("Open a channel by name")));
        out.push_back(act_item("vo:tw:top:lang", L("Live in your language")));
        out.push_back(act_item("vo:tw:top", L("Most watched live")));
        if (FILE *f0 = std::fopen(tw_saved_path().c_str(), "rb"))
        {
            char ln[128];
            while (std::fgets(ln, sizeof ln, f0))
            {
                std::string s = ln;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                if (s.empty()) continue;
                Item it = video_item("tw:" + s, s, L("Saved channel"), "https://static-cdn.jtvnw.net/previews-ttv/live_user_" + s + "-440x248.jpg", "twitch:" + s);
                it.type = "Live";
                out.push_back(std::move(it));
            }
            std::fclose(f0);
        }
        {
            std::string e, lang = region::lang();
            for (char &c : lang) c = (char)std::toupper((unsigned char)c);
            const std::size_t before = out.size();
            tw_top(lang, out, e); // v10.02: recommended live, no search needed
            for (std::size_t i = before; i < out.size(); ++i) out[i].section = L("Live in your language");
            const std::size_t b2 = out.size();
            tw_top("", out, e); // the 100 most watched live channels in the world
            for (std::size_t i = b2; i < out.size(); ++i) out[i].section = L("Most watched live");
        }
        tw_games(out, "Categories"); // v10.02: browse by game, as twispero
        { // v10.02: the 100 most followed channels (as Kick), always there - also when the live list is not available
            static const char *kTop[] = {
                "kaicenat", "ninja", "ibai", "auronplay", "rubius", "xqc", "tfue", "shroud", "pokimane", "thegrefg",
                "elmariana", "tommyinnit", "juansguarnizo", "summit1g", "timthetatman", "riotgames", "elspreen", "sodapoppin",
                "jynxzi", "caseoh_", "illojuan", "dream", "nickmercs", "fortnite", "loltyler1", "asmongold", "quackity",
                "georgenotfound", "ishowspeed", "valkyrae", "lirik", "moistcr1tikal", "mizkif", "hasanabi", "esl_csgo",
                "zackrawrr", "gaules", "casimito", "loud_coringa", "tarik", "sypherpk", "clix", "bugha", "nickeh30",
                "drlupo", "cohhcarnage", "amouranth", "fps_shaka", "kato_junichi0817", "rivers_gg", "knekro", "aminematue",
                "elded", "zerator", "squeezie", "gotaga", "kamet0", "domingo", "trymacs", "montanablack88", "papaplatte",
                "handofblood", "gronkh", "eliasn97", "maxim", "buster", "evelone192", "dota2ti", "playhearthstone",
                "lck", "lec", "pgl", "blast", "eslcs", "valorant", "overwatchleague", "rocketleague", "chess",
                "gmhikaru", "botezlive", "xchocobars", "ludwig", "jacksepticeye", "markiplier", "disguisedtoast",
                "sykkuno", "corpse_husband", "fuslie", "emiru", "jasontheween", "stableronaldo", "lacy", "plaqueboymax",
                "agent00", "duke_dennis", "fanum", "kaysan", "adinross"};
            for (const char *c : kTop)
            {
                Item it = video_item(std::string("tw:") + c, c, L("Twitch channel"),
                                     std::string("https://static-cdn.jtvnw.net/previews-ttv/live_user_") + c + "-440x248.jpg",
                                     std::string("twitch:") + c);
                it.type = "Live";
                it.section = L("Popular channels");
                it.id = std::string("vo:tw:ch:") + c; // v10.02: their page - live if on air, past broadcasts, clips
                it.folder = true;
                it.play.clear();
                out.push_back(std::move(it));
            }
        }
        return true;
    }
    if (node.rfind("vo:tw:game:", 0) == 0) return tw_game_page(node.substr(11), out, err); // v10.02: a category
    if (node.rfind("vo:tw:ch:", 0) == 0) return tw_channel_page(node.substr(9), out, err);   // v10.02: a channel
    if (node == "vo:tw:top") { tw_top("", out, err); return !out.empty(); }
    if (node == "vo:tw:top:lang") { std::string l = region::lang(); for (char &c : l) c = (char)std::toupper((unsigned char)c); tw_top(l, out, err); return !out.empty(); }
    if (node.rfind("twch:q:", 0) == 0) // a channel by name: saved for next time, then shown
    {
        const std::string login = tw_esc(node.substr(7));
        if (login.empty()) { err = L("invalid name"); return false; }
        ::mkdir(dp("/data/ps_play/config"), 0777);
        bool have = false;
        if (FILE *f = std::fopen(tw_saved_path().c_str(), "rb")) { char ln[128]; while (std::fgets(ln, sizeof ln, f)) have |= std::string(ln).rfind(login + "\n", 0) == 0; std::fclose(f); }
        if (!have) if (FILE *f = std::fopen(tw_saved_path().c_str(), "ab")) { std::fprintf(f, "%s\n", login.c_str()); std::fclose(f); }
        Item it = video_item("tw:" + login, login, L("Cross to watch live"), "https://static-cdn.jtvnw.net/previews-ttv/live_user_" + login + "-440x248.jpg",
                             "twitch:" + login);
        it.type = "Live";
        out.push_back(std::move(it));
        return true;
    }
    // --- PeerTube
    if (node == "vo:peertube")
    {
        out.push_back(act_item("ptv:search", L("Search all of PeerTube"), "SepiaSearch"));
        for (const char *h : {"framatube.org", "tilvids.com", "peertube.tv", "video.blender.org"})
            out.push_back(act_item(std::string("vo:pt:") + h, std::string(L("Trending on ")) + h));
        { std::string e; const std::size_t before = out.size();
          pt_videos("https://sepiasearch.org/api/v1/search/videos?count=40&sort=-trending&nsfw=false", true, out, e);
          for (std::size_t i = before; i < out.size(); ++i) out[i].section = L("Trending"); } // v10.02
        return true;
    }
    if (node.rfind("vo:pt:", 0) == 0)
    {
        pt_videos("https://" + node.substr(6) + "/api/v1/videos?sort=-trending&count=60&nsfw=false", false, out, err);
        return !out.empty();
    }
    if (node.rfind("ptv:q:", 0) == 0)
    {
        pt_videos("https://sepiasearch.org/api/v1/search/videos?count=60&nsfw=false&search=" + urlenc(node.substr(6)), true, out, err);
        return !out.empty();
    }
    // --- Dailymotion
    if (node == "vo:dailymotion")
    {
        out.push_back(act_item("dmv:search", L("Search")));
        std::string cc = region::country(), e; for (char &c : cc) c = (char)std::tolower((unsigned char)c);
        auto shelf = [&](const std::string &q, const char *sec) { const std::size_t b = out.size(); dm_videos(q, out, e); for (std::size_t i = b; i < out.size(); ++i) out[i].section = L(sec); };
        shelf("&sort=trending&country=" + cc, "Trending");
        shelf("&sort=trending&channel=news&country=" + cc, "News");
        shelf("&sort=trending&channel=sport&country=" + cc, "Sport");
        shelf("&sort=trending&channel=music&country=" + cc, "Music");
        return true;
    }
    if (node == "vo:dm:trend") { std::string cc = region::country(); for (char &c : cc) c = (char)std::tolower((unsigned char)c); dm_videos("&sort=trending&country=" + cc, out, err); return !out.empty(); }
    if (node == "vo:dm:news") { std::string cc = region::country(); for (char &c : cc) c = (char)std::tolower((unsigned char)c); dm_videos("&sort=trending&channel=news&country=" + cc, out, err); return !out.empty(); }
    if (node == "vo:dm:sport") { std::string cc = region::country(); for (char &c : cc) c = (char)std::tolower((unsigned char)c); dm_videos("&sort=trending&channel=sport&country=" + cc, out, err); return !out.empty(); }
    if (node.rfind("dmv:q:", 0) == 0) { dm_videos("&sort=relevance&search=" + urlenc(node.substr(6)), out, err); return !out.empty(); }
    // --- Internet Archive
    if (node == "vo:archive")
    {
        out.push_back(act_item("iav:search", L("Search a movie")));
        std::string e;
        auto shelf = [&](const char *coll, const char *sec) { const std::size_t b = out.size(); ia_films(std::string("collection:") + coll, out, e); for (std::size_t i = b; i < out.size(); ++i) out[i].section = L(sec); };
        shelf("feature_films", "Movies");
        shelf("classic_tv", "Classic TV");
        shelf("animationandcartoons", "Animation");
        shelf("sci-fi_horror", "Sci-fi & horror");
        return true;
    }
    if (node.rfind("vo:ia:", 0) == 0) { ia_films("collection:" + node.substr(6), out, err); return !out.empty(); }
    if (node.rfind("iav:q:", 0) == 0) { ia_films("title:(" + node.substr(6) + ")", out, err); return !out.empty(); }
    if (node.rfind("iav:", 0) == 0) { ia_video_files(node.substr(4), out, err); return !out.empty(); }
    err = "unknown node";
    return false;
}

// ================================================================== Free TV (iptv-org)
inline void m3u_items(const std::string &m3u, std::vector<Item> &out)
{
    std::size_t p = 0;
    std::string name, logo, group, tvg;
    while (p < m3u.size())
    {
        std::size_t e = m3u.find('\n', p);
        if (e == std::string::npos) e = m3u.size();
        std::string ln = m3u.substr(p, e - p);
        p = e + 1;
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
        if (ln.rfind("#EXTINF", 0) == 0)
        {
            auto attr = [&](const char *k) {
                const std::string key = std::string(k) + "=\"";
                const std::size_t a = ln.find(key);
                if (a == std::string::npos) return std::string();
                const std::size_t b = ln.find('"', a + key.size());
                return ln.substr(a + key.size(), b - a - key.size());
            };
            logo = attr("tvg-logo");
            group = attr("group-title");
            tvg = attr("tvg-id");
            const std::size_t comma = ln.rfind(',');
            name = comma == std::string::npos ? "" : ln.substr(comma + 1);
        }
        else if (!ln.empty() && ln[0] != '#' && !name.empty())
        {
            Item it = video_item(ln, name, group, logo, ln);
            it.type = "Live";
            it.album = tvg; // v10.02: the channel's id in the TV guide (XMLTV)
            out.push_back(std::move(it));
            name.clear();
        }
    }
}
inline bool freetv_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    static const char *kBase = "https://iptv-org.github.io/iptv";
    if (node.empty())
    {
        out.push_back(act_item("ftv:/countries/it.m3u", "Italia", "Rai, La7, Mediaset dove disponibili, locali"));
        out.push_back(act_item("ftv:/categories/news.m3u", L("World news")));
        out.push_back(act_item("ftv:/categories/sports.m3u", "Sport"));
        out.push_back(act_item("ftv:/categories/movies.m3u", L("Movies")));
        out.push_back(act_item("ftv:/categories/kids.m3u", "Bambini"));
        out.push_back(act_item("ftv:/categories/music.m3u", L("Music")));
        out.push_back(act_item("ftv:/categories/documentary.m3u", "Documentari"));
        out.push_back(act_item("ftv:/categories/science.m3u", L("Science (NASA and more)")));
        for (const char *c : {"us", "gb", "fr", "de", "es", "ch", "sm"})
            out.push_back(act_item(std::string("ftv:/countries/") + c + ".m3u", std::string("Paese: ") + c));
        out.push_back(act_item("ftvq:search", L("Search a channel")));
        out.push_back(act_item("ftvepg:on", L("Turn on the TV guide (EPG)"), L("What is on now and next, in the channel panel")));
        return true;
    }
    std::string body;
    if (node.rfind("ftvq:q:", 0) == 0)
    {
        std::string q;
        for (char c : node.substr(7)) q += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::vector<Item> all;
        for (const char *src : {"/countries/it.m3u", "/categories/news.m3u"})
            if (api_req("GET", std::string(kBase) + src, "", "", body, 16 << 20) == 200) m3u_items(body, all);
        for (auto &it : all)
        {
            std::string t;
            for (char c : it.title) t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (t.find(q) != std::string::npos) out.push_back(std::move(it));
        }
        if (out.empty()) err = L("no channels found");
        return !out.empty();
    }
    if (node.rfind("ftv:", 0) != 0) { err = "unknown node"; return false; }
    const int st = api_req("GET", std::string(kBase) + node.substr(4), "", "", body, 16 << 20);
    if (st != 200) { err = L("iptv-org list not reachable (HTTP ") + std::to_string(st) + ")"; return false; }
    { // v10.02: the guide the list declares (x-tvg-url / url-tvg in #EXTM3U), for L("Turn on the TV guide")
        const std::size_t h = body.find('\n');
        const std::string head = body.substr(0, h);
        for (const char *k : {"x-tvg-url=\"", "url-tvg=\""})
        {
            const std::size_t a = head.find(k);
            if (a == std::string::npos) continue;
            const std::size_t b = head.find('"', a + std::strlen(k));
            std::string u = head.substr(a + std::strlen(k), b - a - std::strlen(k));
            u = u.substr(0, u.find(','));
            ::mkdir(dp("/data/ps_play/config"), 0777);
            if (FILE *f = std::fopen(dp("/data/ps_play/config/freetv_epg.txt"), "wb")) { std::fprintf(f, "%s\n", u.c_str()); std::fclose(f); }
            break;
        }
    }
    m3u_items(body, out);
    if (out.empty()) err = L("no channels");
    return !out.empty();
}

// links resolved when opened
inline std::string video_resolve(const std::string &play, std::string &err, bool &handled)
{
    handled = true;
    if (play.rfind("twitch:", 0) == 0) return tw_resolve(play.substr(7), err);
    if (play.rfind("twvod:", 0) == 0) return tw_vod_resolve(play.substr(6), err);   // v10.02
    if (play.rfind("twclip:", 0) == 0) return tw_clip_resolve(play.substr(7), err); // v10.02
    if (play.rfind("peertube:", 0) == 0) return pt_resolve(play.substr(9), err);
    if (play.rfind("dailymotion:", 0) == 0) return dm_resolve(play.substr(12), err);
    if (play.rfind("vimeo:", 0) == 0) return vimeo_resolve(play.substr(6), err);
    if (play.rfind("kick:", 0) == 0) return kick_resolve(play.substr(5), err);
    handled = false;
    return play;
}

} // namespace ms
} // namespace psplay
