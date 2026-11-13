// PS Play v10.02 - Tvheadend (kind "tvh") on the media-server framework: live TV from the user's DVB tuners.
// Channels with the programme on now and next (EPG), the next 24 h of a channel, finished recordings. Requests use
// HTTP Basic auth: in Tvheadend set Configuration > General > Base > "Authentication type" to "Both plain and
// digest" (the default digest-only is not supported). Streams: /stream/channel/<uuid>?profile=pass with the
// credentials in the URL (FFmpeg handles them).
#pragma once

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

inline std::string tvh_hdr(const Account &a) { return a.user.empty() ? "" : "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n"; }
inline std::string tvh_media(const Account &a, const std::string &path) // URL for the player, credentials inside
{
    if (a.user.empty()) return a.url + path;
    const std::size_t s = a.url.find("://");
    return a.url.substr(0, s + 3) + urlenc(a.user) + ":" + urlenc(a.pass) + "@" + a.url.substr(s + 3) + path;
}
inline bool tvh_login(Account &a, std::string &err)
{
    std::string body;
    const int st = api_req("GET", a.url + "/api/serverinfo", tvh_hdr(a), "", body);
    if (st != 200)
    {
        err = st == 401 ? L("credentials rejected (Tvheadend needs \"plain\" authentication)") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return false;
    }
    a.token = "-";
    return true;
}
inline std::string hhmm(long t)
{
    const std::time_t tt = static_cast<std::time_t>(t);
    char b[16];
    std::strftime(b, sizeof b, "%H:%M", std::localtime(&tt));
    return b;
}
inline bool tvh_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    auto get = [&](const std::string &p) {
        const int st = api_req("GET", a.url + p, tvh_hdr(a), "", body, 16 << 20);
        if (st != 200) err = st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return st == 200;
    };
    if (node.empty())
    {
        out.push_back(act_item("tvh:channels", L("Channels"), L("With what is on now")));
        out.push_back(act_item("tvh:guide", L("TV guide"), L("The next shows of every channel")));
        out.push_back(act_item("tvh:rec", L("Recordings")));
        return true;
    }
    if (node == "tvh:channels" || node == "tvh:guide")
    {
        const bool guide = node == "tvh:guide";
        // what is on now on every channel, in one call
        std::map<std::string, std::pair<std::string, std::string>> now; // channel uuid -> (title + time, description)
        if (get("/api/epg/events/grid?mode=now&limit=3000"))
        {
            cJSON *r = cJSON_Parse(body.c_str());
            const cJSON *ev = cJSON_GetObjectItemCaseSensitive(r, "entries");
            for (int i = 0; cJSON_IsArray(ev) && i < cJSON_GetArraySize(ev); ++i)
            {
                const cJSON *e = cJSON_GetArrayItem(ev, i);
                const long s = std::atol(js(e, "start").c_str()), t = std::atol(js(e, "stop").c_str());
                now[js(e, "channelUuid")] = {js(e, "title") + "  (" + hhmm(s) + "-" + hhmm(t) + ")", js(e, "description")};
            }
            cJSON_Delete(r);
        }
        if (!get("/api/channel/grid?limit=3000&sort=number&dir=ASC")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *ch = cJSON_GetObjectItemCaseSensitive(r, "entries");
        for (int i = 0; cJSON_IsArray(ch) && i < cJSON_GetArraySize(ch); ++i)
        {
            const cJSON *c = cJSON_GetArrayItem(ch, i);
            if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(c, "enabled"))) continue;
            const std::string uuid = js(c, "uuid");
            Item it;
            it.title = js(c, "number") + "  " + js(c, "name");
            const auto n = now.find(uuid);
            if (n != now.end()) { it.sub = n->second.first; it.overview = n->second.second; }
            const std::string icon = js(c, "icon_public_url");
            if (!icon.empty()) it.image = icon.rfind("http", 0) == 0 ? icon : a.url + "/" + icon;
            if (guide)
            {
                it.id = "tvh:epg:" + uuid;
                it.folder = true;
                it.type = "Folder";
            }
            else
            {
                it.type = "Live";
                it.id = "tvh:ch:" + uuid;
                it.play = tvh_media(a, "/stream/channel/" + uuid + "?profile=pass");
            }
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no channels");
        return !out.empty();
    }
    if (node.rfind("tvh:epg:", 0) == 0)
    {
        if (!get("/api/epg/events/grid?limit=40&channel=" + urlenc(node.substr(8)))) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *ev = cJSON_GetObjectItemCaseSensitive(r, "entries");
        for (int i = 0; cJSON_IsArray(ev) && i < cJSON_GetArraySize(ev); ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(ev, i);
            const long s = std::atol(js(e, "start").c_str()), t = std::atol(js(e, "stop").c_str());
            Item it = act_item("", hhmm(s) + "-" + hhmm(t) + "  " + js(e, "title"), js(e, "subtitle"));
            it.overview = js(e, "description");
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no guide for this channel");
        return !out.empty();
    }
    if (node == "tvh:rec")
    {
        if (!get("/api/dvr/entry/grid_finished?limit=500&sort=start&dir=DESC")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *ev = cJSON_GetObjectItemCaseSensitive(r, "entries");
        for (int i = 0; cJSON_IsArray(ev) && i < cJSON_GetArraySize(ev); ++i)
        {
            const cJSON *e = cJSON_GetArrayItem(ev, i);
            const std::string uuid = js(e, "uuid");
            Item it;
            it.title = js(e, "disp_title");
            const std::time_t st = static_cast<std::time_t>(std::atol(js(e, "start").c_str()));
            char d[32];
            std::strftime(d, sizeof d, "%Y-%m-%d %H:%M", std::localtime(&st));
            it.sub = std::string(d) + "  \xC2\xB7  " + js(e, "channelname");
            it.overview = js(e, "disp_description");
            it.type = "Video";
            it.id = "tvh:rec:" + uuid;
            it.play = tvh_media(a, "/dvrfile/" + uuid);
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no recordings");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}

} // namespace ms
} // namespace psplay
