// PS Play v10.02 - Plex (kind "plex") on the media-server framework.
// Sign-in with a PIN (plex.tv/link on the phone), then the user's servers (plex.tv resources); the first reachable
// connection of the chosen server is kept. Libraries, On Deck, Recently Added, search, seasons/episodes, direct play
// of the original file with the token, resume from viewOffset, timeline reports while playing (shows in the Plex
// apps and marks as watched at the end). Config: /data/ps_play/config/plex.cfg
#pragma once

#include "psplay/netname.hpp"
#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/plog.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{
namespace plex
{

inline std::string client_id()
{
    auto c = cfg_load("plex");
    if (c["client"].empty())
    {
        char b[40];
        std::srand(static_cast<unsigned>(std::time(nullptr)));
        std::snprintf(b, sizeof b, "psplay-%08x%08x", static_cast<unsigned>(std::rand()), static_cast<unsigned>(std::time(nullptr)));
        c["client"] = b;
        cfg_save("plex", c);
    }
    return c["client"];
}
inline std::string hdr(const std::string &token = "")
{
    std::string h = "Accept: application/json\r\nX-Plex-Product: PS Play\r\nX-Plex-Version: 10.02\r\nX-Plex-Platform: PlayStation\r\n"
                    "X-Plex-Device: PS5\r\nX-Plex-Device-Name: " + psplay::net_name() + "\r\nX-Plex-Client-Identifier: " + client_id() + "\r\n";   // b100
    if (!token.empty()) h += "X-Plex-Token: " + token + "\r\n";
    return h;
}
inline std::string qtok(const std::string &tok) { return "X-Plex-Token=" + urlenc(tok); }

inline const cJSON *mc(const cJSON *r) { return cJSON_GetObjectItemCaseSensitive(r, "MediaContainer"); }

inline void meta_items(const std::string &srv, const std::string &tok, const cJSON *arr, std::vector<Item> &out)
{
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const std::string type = js(x, "type"), rk = js(x, "ratingKey");
        Item it;
        it.title = js(x, "title");
        it.year = js(x, "year");
        it.overview = js(x, "summary");
        const cJSON *rt = cJSON_GetObjectItemCaseSensitive(x, "audienceRating");
        if (!cJSON_IsNumber(rt)) rt = cJSON_GetObjectItemCaseSensitive(x, "rating");
        if (cJSON_IsNumber(rt)) { char b[16]; std::snprintf(b, sizeof b, "%.1f", rt->valuedouble); it.rating = b; }
        const std::string thumb = js(x, type == "episode" ? "grandparentThumb" : "thumb");
        if (!thumb.empty()) it.image = srv + "/photo/:/transcode?width=300&height=450&minSize=1&url=" + urlenc(thumb) + "&" + qtok(tok);
        const std::string art = js(x, "art");
        if (!art.empty()) it.backdrop = srv + "/photo/:/transcode?width=960&height=540&minSize=1&url=" + urlenc(art) + "&" + qtok(tok);
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(x, "Genre");
        for (int k = 0; cJSON_IsArray(g) && k < cJSON_GetArraySize(g) && k < 3; ++k)
            it.genres += (it.genres.empty() ? "" : ", ") + js(cJSON_GetArrayItem(g, k), "tag");
        const cJSON *du = cJSON_GetObjectItemCaseSensitive(x, "duration"), *vo = cJSON_GetObjectItemCaseSensitive(x, "viewOffset");
        if (cJSON_IsNumber(du)) it.runtime_s = du->valuedouble / 1000.0;
        if (cJSON_IsNumber(vo)) it.resume_s = vo->valuedouble / 1000.0;
        it.played = std::atoi(js(x, "viewCount").c_str()) > 0;
        if (type == "show" || type == "season" || type == "artist" || type == "album" || type == "collection")
        {
            it.folder = true;
            it.type = type == "show" ? "Series" : type == "season" ? "Season" : "Folder";
            it.id = "plex:ch:" + rk;
            if (type == "season") it.sub = js(x, "parentTitle");
            else it.sub = it.year;
            const std::string leaves = js(x, "leafCount"), seen = js(x, "viewedLeafCount");
            if (!leaves.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + seen + "/" + leaves + L(" watched");
            out.push_back(std::move(it));
            continue;
        }
        if (type == "episode")
        {
            it.sub = js(x, "grandparentTitle") + "  \xC2\xB7  S" + js(x, "parentIndex") + " E" + js(x, "index");
            it.type = "Episode";
        }
        else if (type == "track")
        {
            it.type = "Audio";
            it.artist = js(x, "grandparentTitle");
            it.album = js(x, "parentTitle");
            it.sub = it.artist + "  \xC2\xB7  " + it.album;
        }
        else
        {
            it.type = "Movie";
            it.sub = it.year;
        }
        if (it.resume_s > 30.0 && !it.played)
        {
            char b[32];
            const int m = static_cast<int>(it.resume_s) / 60;
            std::snprintf(b, sizeof b, "  \xC2\xB7  \xE2\x96\xB6 %d:%02d", m / 60, m % 60);
            it.sub += b;
        }
        else if (it.played)
            it.sub += "  \xC2\xB7  \xE2\x9C\x93";
        const cJSON *media = cJSON_GetObjectItemCaseSensitive(x, "Media");
        const cJSON *m0 = cJSON_IsArray(media) && cJSON_GetArraySize(media) > 0 ? cJSON_GetArrayItem(media, 0) : nullptr;
        const cJSON *parts = cJSON_GetObjectItemCaseSensitive(m0, "Part");
        const std::string pkey = cJSON_IsArray(parts) && cJSON_GetArraySize(parts) > 0 ? js(cJSON_GetArrayItem(parts, 0), "key") : "";
        if (pkey.empty()) continue;
        const std::string res = js(m0, "videoResolution");
        if (!res.empty()) it.genres += (it.genres.empty() ? "" : "  \xC2\xB7  ") + res + (res == "4k" ? "" : "p");
        it.play = srv + pkey + "?" + qtok(tok);
        it.id = rk; // reports use the ratingKey
        out.push_back(std::move(it));
    }
}

inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("plex");
    std::string body;
    // ---------------- sign-in with a PIN
    if (c["token"].empty() || node == "plex:link")
    {
        if (node == "plex:check" && !c["pin_id"].empty())
        {
            api_req("GET", "https://plex.tv/api/v2/pins/" + c["pin_id"], hdr(), "", body);
            cJSON *r = cJSON_Parse(body.c_str());
            const std::string tok = js(r, "authToken");
            cJSON_Delete(r);
            if (tok.empty()) { err = L("code not confirmed yet on plex.tv/link: try again in a few seconds"); return false; }
            c["token"] = tok;
            c.erase("pin_id");
            cfg_save("plex", c);
            return list("plex:servers", out, err);
        }
        if (api_req("POST", "https://plex.tv/api/v2/pins", hdr(), "", body) != 201 && body.empty()) { err = L("plex.tv not reachable"); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string id = js(r, "id"), code = js(r, "code");
        cJSON_Delete(r);
        if (code.empty()) { err = L("plex.tv: could not get a code"); return false; }
        c["pin_id"] = id;
        cfg_save("plex", c);
        out.push_back(auth_link(L("Code: ") + code, "https://plex.tv/link", L("Open plex.tv/link (or scan the QR) and enter the code ") + code));
        out.push_back(act_item("plex:check", L("I entered the code: continue")));
        return true;
    }
    const std::string tok = c["token"];
    // ---------------- servers
    if (node == "plex:servers" || (node.empty() && c["server"].empty()) || node.rfind("plex:use:", 0) == 0)
    {
        if (node.rfind("plex:use:", 0) == 0) // "plex:use:<uri>|<server token>"
        {
            const std::string v = node.substr(9);
            const std::size_t bar = v.find('|');
            c["server"] = v.substr(0, bar);
            c["stoken"] = bar == std::string::npos ? tok : v.substr(bar + 1);
            cfg_save("plex", c);
            return list("", out, err);
        }
        if (api_req("GET", "https://plex.tv/api/v2/resources?includeHttps=1&includeRelay=1", hdr(tok), "", body, 4 << 20) != 200)
        { err = L("could not get the servers (token expired?)"); return false; }
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *s = cJSON_GetArrayItem(arr, i);
            if (js(s, "provides").find("server") == std::string::npos) continue;
            const std::string stok = js(s, "accessToken");
            const cJSON *cons = cJSON_GetObjectItemCaseSensitive(s, "connections");
            // a local connection that answers first, then the others (remote, relay)
            std::string chosen;
            for (int pass = 0; pass < 2 && chosen.empty(); ++pass)
                for (int k = 0; cJSON_IsArray(cons) && k < cJSON_GetArraySize(cons) && chosen.empty(); ++k)
                {
                    const cJSON *cn = cJSON_GetArrayItem(cons, k);
                    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cn, "local")) != (pass == 0)) continue;
                    const std::string uri = js(cn, "uri");
                    std::string t;
                    if (api_req("GET", uri + "/identity", hdr(stok.empty() ? tok : stok), "", t, 64 << 10) == 200) chosen = uri;
                }
            Item it = act_item(chosen.empty() ? "" : "plex:use:" + chosen + "|" + (stok.empty() ? tok : stok), js(s, "name"),
                               chosen.empty() ? L("not reachable") : dav_origin(chosen));
            it.type = "Server";
            out.push_back(std::move(it));
        }
        cJSON_Delete(arr);
        if (out.empty()) err = L("no Plex server in the account");
        return !out.empty();
    }
    const std::string srv = c["server"], stok = c["stoken"].empty() ? tok : c["stoken"];
    auto get = [&](const std::string &p) {
        const int st = api_req("GET", srv + p + (p.find('?') == std::string::npos ? "?" : "&") + qtok(stok), hdr(stok), "", body, 32 << 20);
        if (st != 200) err = st == 401 ? L("access to the server denied") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return st == 200;
    };
    if (node.empty())
    {
        { Item se; se.id = "plex:search"; se.title = L("Search"); se.folder = true; se.type = "Virtual"; se.section = L("Search"); out.push_back(std::move(se)); }
        auto shelf = [&](const std::string &p, const char *sec) { // v10.02: content shelves as Stremio sections
            if (!get(p)) return;
            cJSON *r = cJSON_Parse(body.c_str());
            const std::size_t before = out.size();
            meta_items(srv, stok, cJSON_GetObjectItemCaseSensitive(mc(r), "Metadata"), out);
            for (std::size_t i = before; i < out.size(); ++i) out[i].section = L(sec);
            cJSON_Delete(r);
        };
        shelf("/library/onDeck", "Continue watching");
        shelf("/library/recentlyAdded?X-Plex-Container-Start=0&X-Plex-Container-Size=40", "Recently added");
        if (!get("/library/sections")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(mc(r), "Directory");
        for (int i = 0; cJSON_IsArray(d) && i < cJSON_GetArraySize(d); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(d, i);
            const std::string t = js(x, "type");
            { Item lib = act_item("plex:sec:" + js(x, "key"), js(x, "title"), t == "movie" ? L("Movies") : t == "show" ? L("TV series") : t == "artist" ? L("Music") : L("Library"));
              lib.folder = true; lib.section = js(x, "title"); out.push_back(std::move(lib)); } // v10.02: each library a section
        }
        cJSON_Delete(r);
        out.push_back(act_item("plex:servers", L("Change server")));
        return true;
    }
    std::string path;
    if (node == "plex:ondeck") path = "/library/onDeck";
    else if (node == "plex:recent") path = "/library/recentlyAdded?X-Plex-Container-Start=0&X-Plex-Container-Size=80";
    else if (node.rfind("plex:sec:", 0) == 0) path = "/library/sections/" + node.substr(9) + "/all";
    else if (node.rfind("plex:ch:", 0) == 0) path = "/library/metadata/" + node.substr(8) + "/children";
    else if (node.rfind("plex:q:", 0) == 0) path = "/search?query=" + urlenc(node.substr(7));
    else { err = "unknown node"; return false; }
    if (!get(path)) return false;
    cJSON *r = cJSON_Parse(body.c_str());
    meta_items(srv, stok, cJSON_GetObjectItemCaseSensitive(mc(r), "Metadata"), out);
    cJSON_Delete(r);
    if (out.empty()) err = L("nothing here");
    return !out.empty();
}

// timeline while playing (ev 0 start / 1 progress / 2 stopped); at the end the server marks it as watched
inline void report(const std::string &rating_key, int ev, double pos_s)
{
    auto c = cfg_load("plex");
    if (c["server"].empty() || rating_key.empty()) return;
    const std::string stok = c["stoken"].empty() ? c["token"] : c["stoken"];
    char q[256];
    std::snprintf(q, sizeof q, "/:/timeline?ratingKey=%s&key=%%2Flibrary%%2Fmetadata%%2F%s&state=%s&time=%lld", rating_key.c_str(), rating_key.c_str(),
                  ev == 2 ? "stopped" : "playing", static_cast<long long>(pos_s * 1000.0));
    std::string body;
    api_req("GET", c["server"] + q + std::string("&") + qtok(stok), hdr(stok), "", body, 64 << 10);
}

} // namespace plex
} // namespace ms
} // namespace psplay
