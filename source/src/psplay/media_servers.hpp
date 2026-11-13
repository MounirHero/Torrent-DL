// PS Play Native GL v7.30 - client dei media server: Jellyfin, Emby, Xtream Codes, Kodi.
// Tutto il lavoro di rete gira in un thread di background: l'interfaccia chiede "login" o
// "elenca questo nodo" e riceve i risultati senza mai attendere.
// Ogni servizio espone un albero uniforme di cartelle (librerie, categorie, serie, stagioni)
// e voci riproducibili (URL diretto per il player).
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/secret.hpp" // v10.03: passwords and tokens encrypted on disk
#include "psplay/net.hpp"
#include "psplay/plog.hpp"
#include "psplay/i18n.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{

struct Account
{
    std::string kind, url, user, pass, token, uid;
};

struct Item
{
    std::string id, title, sub, image, play;
    bool folder = false;
    // v10.02: Jellyfin/Emby details (empty for the other services)
    std::string type, overview, year, rating, genres, backdrop;
    double runtime_s = 0.0, resume_s = 0.0;
    bool played = false;
    std::string artist, album; // v10.02: music tracks, used for the synced lyrics (LRCLIB)
    double lat = 0.0, lon = 0.0; // v10.02: radio stations on the globe
    std::string section;       // v10.02: Stremio-style grid - the shelf this content item belongs to (switch with L1/R1)
};

struct Result
{
    int kind = 0; // 1 login, 2 elenco
    int gen = 0;
    bool ok = false;
    std::string err, node;
    Account acct;
    std::vector<Item> items;
};

// ------------------------------------------------------------------ utilita'
inline std::string norm_url(std::string u)
{
    while (!u.empty() && (u.back() == '/' || u.back() == ' '))
        u.pop_back();
    while (!u.empty() && u.front() == ' ')
        u.erase(u.begin());
    if (!u.empty() && u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0)
        u = "http://" + u;
    return u;
}

inline std::string urlenc(const std::string &s)
{
    static const char *kHex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            o += static_cast<char>(c);
        else
        {
            o += '%';
            o += kHex[c >> 4];
            o += kHex[c & 15];
        }
    }
    return o;
}

inline std::string b64(const std::string &in)
{
    static const char *k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    std::size_t i = 0;
    while (i + 2 < in.size())
    {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                           static_cast<unsigned char>(in[i + 2]);
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += k[(v >> 6) & 63];
        o += k[v & 63];
        i += 3;
    }
    if (i + 1 == in.size())
    {
        const unsigned v = static_cast<unsigned char>(in[i]) << 16;
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += "==";
    }
    else if (i + 2 == in.size())
    {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += k[(v >> 6) & 63];
        o += '=';
    }
    return o;
}

// stringa o numero di un campo JSON
inline std::string js(const cJSON *o, const char *key)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, key) : nullptr;
    if (cJSON_IsString(v) && v->valuestring)
        return v->valuestring;
    if (cJSON_IsNumber(v))
    {
        char b[32];
        std::snprintf(b, sizeof(b), "%.0f", v->valuedouble);
        return b;
    }
    return "";
}

// ------------------------------------------------------------------ account salvati
inline std::string acct_dir()
{
    return std::string(dp("/data/ps_play")) + "/services";
}
inline std::string acct_path(const std::string &kind)
{
    return acct_dir() + "/" + kind + ".cfg";
}
inline bool load_account(const std::string &kind, Account &a)
{
    a = Account{};
    a.kind = kind;
    FILE *f = std::fopen(acct_path(kind).c_str(), "rb");
    if (!f)
        return false;
    char line[2048];
    while (std::fgets(line, sizeof(line), f))
    {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        const std::size_t eq = s.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = s.substr(0, eq), v = s.substr(eq + 1);
        if (k == "url")
            a.url = v;
        else if (k == "user")
            a.user = v;
        else if (k == "pass")
            a.pass = secret::open(v);
        else if (k == "token")
            a.token = secret::open(v);
        else if (k == "uid")
            a.uid = v;
    }
    std::fclose(f);
    return !a.url.empty();
}
inline bool save_account(const Account &a)
{
    ::mkdir(acct_dir().c_str(), 0755);
    FILE *f = std::fopen(acct_path(a.kind).c_str(), "wb");
    if (!f)
        return false;
    std::fprintf(f, "url=%s\nuser=%s\npass=%s\ntoken=%s\nuid=%s\n", a.url.c_str(), a.user.c_str(), secret::seal(a.pass).c_str(),
                 a.token == "-" ? "-" : secret::seal(a.token).c_str(), a.uid.c_str()); // v10.03: encrypted
    std::fclose(f);
    return true;
}
inline void forget_account(const std::string &kind)
{
    ::unlink(acct_path(kind).c_str());
}

// ------------------------------------------------------------------ Jellyfin / Emby
inline const char *emby_auth()
{
    return "X-Emby-Authorization: MediaBrowser Client=\"PS Play\", Device=\"PS5\", "
           "DeviceId=\"psplay-ppsa01475\", Version=\"7.30\"\r\nContent-Type: application/json\r\n";
}

inline bool emby_login(Account &a, std::string &err)
{
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "Username", a.user.c_str());
    cJSON_AddStringToObject(req, "Pw", a.pass.c_str());
    char *pl = cJSON_PrintUnformatted(req);
    const std::string payload = pl ? pl : "{}";
    std::free(pl);
    cJSON_Delete(req);
    std::string body;
    int st = http_post(a.url + "/Users/AuthenticateByName", emby_auth(), payload, body, 1 << 20);
    if (st == 404 && a.kind == "emby") // alcuni server Emby rispondono solo sotto /emby
    {
        st = http_post(a.url + "/emby/Users/AuthenticateByName", emby_auth(), payload, body, 1 << 20);
        if (st == 200)
            a.url += "/emby";
    }
    if (st != 200)
    {
        err = st == 401 ? "credenziali rifiutate" : st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    a.token = js(root, "AccessToken");
    a.uid = js(cJSON_GetObjectItemCaseSensitive(root, "User"), "Id");
    cJSON_Delete(root);
    if (a.token.empty() || a.uid.empty())
    {
        err = "invalid login answer";
        return false;
    }
    return true;
}

// v10.02: one Jellyfin/Emby item (shared by every listing: libraries, resume, next up, latest, search)
inline void emby_parse_item(const Account &a, const cJSON *x, std::vector<Item> &out)
{
    const std::string key = "api_key=" + a.token;
    Item it;
    it.id = js(x, "Id");
    it.title = js(x, "Name");
    it.type = js(x, "Type");
    static const char *kPlay[] = {"Movie", "Episode", "Video", "MusicVideo", "Audio", "Trailer", "TvChannel"};
    bool play = false;
    for (const char *p : kPlay)
        play |= it.type == p;
    it.folder = !play;
    it.year = js(x, "ProductionYear");
    it.overview = js(x, "Overview");
    const cJSON *cr = cJSON_GetObjectItemCaseSensitive(x, "CommunityRating");
    if (cJSON_IsNumber(cr) && cr->valuedouble > 0.0)
    {
        char rb[16];
        std::snprintf(rb, sizeof rb, "%.1f", cr->valuedouble);
        it.rating = rb;
    }
    const cJSON *gen = cJSON_GetObjectItemCaseSensitive(x, "Genres");
    for (int g = 0; cJSON_IsArray(gen) && g < cJSON_GetArraySize(gen) && g < 3; ++g)
    {
        const cJSON *gv = cJSON_GetArrayItem(gen, g);
        if (cJSON_IsString(gv))
            it.genres += (it.genres.empty() ? "" : ", ") + std::string(gv->valuestring);
    }
    const std::string rt = js(x, "RunTimeTicks");
    if (!rt.empty())
        it.runtime_s = std::atof(rt.c_str()) / 1e7;
    if (const cJSON *ud = cJSON_GetObjectItemCaseSensitive(x, "UserData"))
    {
        const std::string pt = js(ud, "PlaybackPositionTicks");
        if (!pt.empty())
            it.resume_s = std::atof(pt.c_str()) / 1e7;
        it.played = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(ud, "Played"));
    }
    if (it.type == "Episode")
    {
        const std::string sn = js(x, "ParentIndexNumber"), e = js(x, "IndexNumber"), series = js(x, "SeriesName");
        if (!e.empty())
            it.sub = "S" + (sn.empty() ? std::string("?") : sn) + " E" + e;
        if (!series.empty())
            it.sub = series + (it.sub.empty() ? "" : "  \xC2\xB7  " + it.sub);
    }
    else
        it.sub = it.year;
    if (it.resume_s > 30.0 && !it.played)
    {
        char b[32];
        const int m = static_cast<int>(it.resume_s) / 60;
        std::snprintf(b, sizeof b, "%d:%02d", m / 60, m % 60);
        it.sub += std::string(it.sub.empty() ? "" : "  \xC2\xB7  ") + "\xE2\x96\xB6 " + b;
    }
    else if (it.played)
        it.sub += std::string(it.sub.empty() ? "" : "  \xC2\xB7  ") + "\xE2\x9C\x93";
    // images: the episode falls back to its series poster
    const cJSON *tags = cJSON_GetObjectItemCaseSensitive(x, "ImageTags");
    if (tags && cJSON_GetObjectItemCaseSensitive(tags, "Primary"))
        it.image = a.url + "/Items/" + it.id + "/Images/Primary?maxHeight=360&quality=80&" + key;
    else if (!js(x, "SeriesId").empty())
        it.image = a.url + "/Items/" + js(x, "SeriesId") + "/Images/Primary?maxHeight=360&quality=80&" + key;
    const cJSON *bd = cJSON_GetObjectItemCaseSensitive(x, "BackdropImageTags");
    if (cJSON_IsArray(bd) && cJSON_GetArraySize(bd) > 0)
        it.backdrop = a.url + "/Items/" + it.id + "/Images/Backdrop/0?maxWidth=960&quality=70&" + key;
    else if (!js(x, "ParentBackdropItemId").empty())
        it.backdrop = a.url + "/Items/" + js(x, "ParentBackdropItemId") + "/Images/Backdrop/0?maxWidth=960&quality=70&" + key;
    if (it.type == "Audio") // v10.02: for the lyrics
    {
        it.artist = js(x, "AlbumArtist");
        it.album = js(x, "Album");
    }
    if (play)
        it.play = it.type == "Audio" ? a.url + "/Audio/" + it.id + "/stream?static=true&" + key
                                     : a.url + "/Videos/" + it.id + "/stream?static=true&MediaSourceId=" + it.id + "&" + key;
    if (!it.id.empty())
        out.push_back(std::move(it));
}

// v10.02: Jellyfin/Emby tree. Root = Continue watching / Next up / Recently added / Search + the libraries.
// Virtual nodes: "jf:resume", "jf:nextup", "jf:latest", "jf:search" (opens the keyboard), "jf:q:<text>".
inline bool emby_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const std::string key = "api_key=" + a.token;
    static const char *kFields = "&Fields=Overview,ProductionYear,CommunityRating,Genres,RunTimeTicks,"
                                 "ParentBackdropItemId,SeriesId,SeriesName&EnableUserData=true&";
    std::string url;
    bool bare_array = false;
    if (node.empty())
        url = a.url + "/Users/" + a.uid + "/Views?" + key;
    else if (node == "jf:resume")
        url = a.url + "/Users/" + a.uid + "/Items/Resume?Limit=60&MediaTypes=Video" + kFields + key;
    else if (node == "jf:nextup")
        url = a.url + "/Shows/NextUp?UserId=" + a.uid + "&Limit=60" + kFields + key;
    else if (node == "jf:latest")
    {
        url = a.url + "/Users/" + a.uid + "/Items/Latest?Limit=60&GroupItems=true" + kFields + key;
        bare_array = true; // this endpoint answers with a plain array
    }
    else if (node.rfind("jf:q:", 0) == 0)
        url = a.url + "/Users/" + a.uid + "/Items?Recursive=true&Limit=150&searchTerm=" + urlenc(node.substr(5)) +
              "&IncludeItemTypes=Movie,Series,Episode,Audio,MusicAlbum,MusicArtist,Video" + kFields + key;
    else
        url = a.url + "/Users/" + a.uid + "/Items?ParentId=" + urlenc(node) +
              "&SortBy=ParentIndexNumber,IndexNumber,SortName&SortOrder=Ascending&Limit=600" + kFields + key;
    std::string body;
    const int st = http_get(url, body, 16 << 20);
    if (st != 200)
    {
        err = st == 401 ? "session expired: sign in again" : st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st);
        return false;
    }
    if (node.empty()) // v10.02: Stremio-style grid - Continue watching / Next up / Recently added as sections
    {
        { Item se; se.id = "jf:search"; se.title = L("Search"); se.folder = true; se.type = "Virtual"; se.section = L("Search"); out.push_back(std::move(se)); }
        auto shelf = [&](const std::string &path, const char *sec, bool arr) {
            std::string b;
            if (http_get(a.url + path + key, b, 16 << 20) != 200) return;
            cJSON *r = cJSON_Parse(b.c_str());
            const cJSON *items = arr ? r : cJSON_GetObjectItemCaseSensitive(r, "Items");
            for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i)
            {
                const std::size_t before = out.size();
                emby_parse_item(a, cJSON_GetArrayItem(items, i), out);
                if (out.size() > before) out.back().section = L(sec);
            }
            cJSON_Delete(r);
        };
        shelf("/Users/" + a.uid + "/Items/Resume?Limit=30&MediaTypes=Video" + kFields, "Continue watching", false);
        shelf("/Shows/NextUp?UserId=" + a.uid + "&Limit=30" + kFields, "Next up", false);
        shelf("/Users/" + a.uid + "/Items/Latest?Limit=30&GroupItems=true" + kFields, "Recently added", true);
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = bare_array ? root : cJSON_GetObjectItemCaseSensitive(root, "Items");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const std::size_t before = out.size();
        emby_parse_item(a, cJSON_GetArrayItem(arr, i), out);
        if (node.empty() && out.size() > before) out.back().section = out.back().title; // v10.02: each library a section
    }
    cJSON_Delete(root);
    return true;
}

// v10.02: playback reporting, so the server keeps "Continue watching", watched marks and the other clients in sync.
// ev: 0 = started, 1 = progress, 2 = stopped
inline void emby_report(const Account &a, const std::string &item_id, int ev, double pos_s, bool paused)
{
    if (a.token.empty() || item_id.empty())
        return;
    char pl[256];
    std::snprintf(pl, sizeof pl,
                  "{\"ItemId\":\"%s\",\"MediaSourceId\":\"%s\",\"PositionTicks\":%lld,\"IsPaused\":%s,"
                  "\"PlayMethod\":\"DirectStream\",\"CanSeek\":true}",
                  item_id.c_str(), item_id.c_str(), static_cast<long long>(pos_s * 1e7), paused ? "true" : "false");
    const char *path = ev == 0 ? "/Sessions/Playing" : ev == 1 ? "/Sessions/Playing/Progress" : "/Sessions/Playing/Stopped";
    std::string body;
    http_post(a.url + path, std::string(emby_auth()) + "X-Emby-Token: " + a.token + "\r\n", pl, body, 64 << 10);
}

// ------------------------------------------------------------------ Xtream Codes
inline std::string xt_q(const Account &a)
{
    return a.url + "/player_api.php?username=" + urlenc(a.user) + "&password=" + urlenc(a.pass);
}

inline bool xt_login(Account &a, std::string &err)
{
    std::string body;
    const int st = http_get(xt_q(a), body, 1 << 20);
    if (st != 200)
    {
        err = st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const std::string auth = js(cJSON_GetObjectItemCaseSensitive(root, "user_info"), "auth");
    const std::string status = js(cJSON_GetObjectItemCaseSensitive(root, "user_info"), "status");
    cJSON_Delete(root);
    if (auth != "1")
    {
        err = "credenziali rifiutate";
        return false;
    }
    a.token = status.empty() ? "ok" : status;
    return true;
}

// v10.02: base64 (Xtream EPG titles and descriptions)
inline std::string b64dec(const std::string &in)
{
    std::string o;
    int val = 0, bits = -8;
    for (unsigned char c : in)
    {
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
        if (d < 0) continue;
        val = (val << 6) + d;
        bits += 6;
        if (bits >= 0) { o += static_cast<char>((val >> bits) & 0xFF); bits -= 8; }
    }
    return o;
}

inline bool xt_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.rfind("xtepg:", 0) == 0) // v10.02: the next programmes of one channel
    {
        std::string body;
        if (http_get(xt_q(a) + "&action=get_short_epg&limit=24&stream_id=" + urlenc(node.substr(6)), body, 4 << 20) != 200) { err = L("TV guide not available"); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "epg_listings");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            std::string start = js(x, "start"), end = js(x, "end");
            if (start.size() >= 16) start = start.substr(11, 5);
            if (end.size() >= 16) end = end.substr(11, 5);
            Item it;
            it.title = start + "-" + end + "  " + b64dec(js(x, "title"));
            it.overview = b64dec(js(x, "description"));
            it.folder = true; // an information row
            it.type = "Virtual";
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("No TV guide for this channel");
        return !out.empty();
    }
    if (node.empty())
    {
        out.push_back({"live", "Live TV", "", "", "", true});
        out.push_back({"guide", "TV guide / Guida TV", "", "", "", true}); // v10.02
        out.push_back({"vod", "Movies", "", "", "", true});
        out.push_back({"series", "Series", "", "", "", true});
        return true;
    }
    std::string action, prefix;
    const std::size_t colon = node.find(':');
    const std::string type = node.substr(0, colon), arg = colon == std::string::npos ? "" : node.substr(colon + 1);
    if (type == "live")
        action = "get_live_categories", prefix = "livecat:";
    else if (type == "guide") // v10.02
        action = "get_live_categories", prefix = "guidecat:";
    else if (type == "guidecat")
        action = "get_live_streams&category_id=" + urlenc(arg);
    else if (type == "vod")
        action = "get_vod_categories", prefix = "vodcat:";
    else if (type == "series")
        action = "get_series_categories", prefix = "sercat:";
    else if (type == "livecat")
        action = "get_live_streams&category_id=" + urlenc(arg);
    else if (type == "vodcat")
        action = "get_vod_streams&category_id=" + urlenc(arg);
    else if (type == "sercat")
        action = "get_series&category_id=" + urlenc(arg);
    else if (type == "ser")
        action = "get_series_info&series_id=" + urlenc(arg);
    std::string body;
    const int st = http_get(xt_q(a) + "&action=" + action, body, 32 << 20);
    if (st != 200)
    {
        err = st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const std::string u = urlenc(a.user), p = urlenc(a.pass);
    if (!prefix.empty())
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            out.push_back({prefix + js(x, "category_id"), js(x, "category_name"), "", "", "", true});
        }
    }
    else if (type == "guidecat") // v10.02: channels as folders of their guide
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root) && out.size() < 3000; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            out.push_back({"xtepg:" + js(x, "stream_id"), js(x, "name"), "", js(x, "stream_icon"), "", true});
        }
    }
    else if (type == "livecat" || type == "vodcat")
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root) && out.size() < 3000; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            Item it;
            it.id = js(x, "stream_id");
            it.title = js(x, "name");
            it.image = js(x, "stream_icon");
            if (type == "livecat")
                it.play = a.url + "/live/" + u + "/" + p + "/" + it.id + ".ts";
            else
            {
                std::string ext = js(x, "container_extension");
                it.play = a.url + "/movie/" + u + "/" + p + "/" + it.id + "." + (ext.empty() ? "mp4" : ext);
                it.sub = js(x, "year");
            }
            out.push_back(std::move(it));
        }
    }
    else if (type == "sercat")
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root) && out.size() < 3000; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            out.push_back({"ser:" + js(x, "series_id"), js(x, "name"), js(x, "releaseDate").substr(0, 4),
                           js(x, "cover"), "", true});
        }
    }
    else if (type == "ser")
    {
        const std::string img = js(cJSON_GetObjectItemCaseSensitive(root, "info"), "cover");
        const cJSON *eps = cJSON_GetObjectItemCaseSensitive(root, "episodes");
        for (const cJSON *season = eps ? eps->child : nullptr; season; season = season->next)
            for (int i = 0; cJSON_IsArray(season) && i < cJSON_GetArraySize(season); ++i)
            {
                const cJSON *x = cJSON_GetArrayItem(season, i);
                Item it;
                it.id = js(x, "id");
                it.title = js(x, "title");
                it.sub = "S" + std::string(season->string ? season->string : "?") + " E" + js(x, "episode_num");
                std::string ext = js(x, "container_extension");
                it.play = a.url + "/series/" + u + "/" + p + "/" + it.id + "." + (ext.empty() ? "mp4" : ext);
                it.image = js(cJSON_GetObjectItemCaseSensitive(x, "info"), "movie_image");
                if (it.image.empty())
                    it.image = img;
                out.push_back(std::move(it));
            }
    }
    cJSON_Delete(root);
    return true;
}

// ------------------------------------------------------------------ Kodi (JSON-RPC)
inline int kodi_rpc(const Account &a, const std::string &method, const std::string &params, std::string &body)
{
    std::string hdr = "Content-Type: application/json\r\n";
    if (!a.user.empty())
        hdr += "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n";
    const std::string req = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"" + method + "\",\"params\":" + params + "}";
    return http_post(a.url + "/jsonrpc", hdr, req, body, 16 << 20);
}

// URL del server web di Kodi con le credenziali (per il player, che le passa a FFmpeg)
inline std::string kodi_auth_base(const Account &a)
{
    if (a.user.empty())
        return a.url;
    const std::size_t s = a.url.find("://");
    return a.url.substr(0, s + 3) + urlenc(a.user) + ":" + urlenc(a.pass) + "@" + a.url.substr(s + 3);
}

inline bool kodi_login(Account &a, std::string &err)
{
    std::string body;
    const int st = kodi_rpc(a, "JSONRPC.Ping", "{}", body);
    if (st == 200 && body.find("pong") != std::string::npos)
    {
        a.token = "ok";
        return true;
    }
    err = st == 401 ? "credenziali rifiutate" : st <= 0 ? "Kodi not reachable (is its web server on?)" : "HTTP " + std::to_string(st);
    return false;
}

inline bool kodi_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        out.push_back({"movies", "Movies", "", "", "", true});
        out.push_back({"tv", "TV Shows", "", "", "", true});
        return true;
    }
    std::string method, params, key;
    if (node == "movies")
        method = "VideoLibrary.GetMovies", key = "movies",
        params = "{\"properties\":[\"title\",\"year\",\"thumbnail\",\"file\"],\"sort\":{\"method\":\"title\"}}";
    else if (node == "tv")
        method = "VideoLibrary.GetTVShows", key = "tvshows",
        params = "{\"properties\":[\"title\",\"year\",\"thumbnail\"],\"sort\":{\"method\":\"title\"}}";
    else if (node.rfind("tv:", 0) == 0)
        method = "VideoLibrary.GetEpisodes", key = "episodes",
        params = "{\"tvshowid\":" + std::to_string(std::atoi(node.c_str() + 3)) +
                 ",\"properties\":[\"title\",\"season\",\"episode\",\"file\",\"thumbnail\"]}";
    else
        return true;
    std::string body;
    const int st = kodi_rpc(a, method, params, body);
    if (st != 200)
    {
        err = st <= 0 ? "Kodi not reachable" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "result"), key.c_str());
    const std::string base = kodi_auth_base(a);
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        it.title = js(x, "title");
        const std::string thumb = js(x, "thumbnail");
        if (!thumb.empty())
            it.image = a.url + "/image/" + urlenc(thumb);
        if (key == "tvshows")
        {
            it.id = "tv:" + js(x, "tvshowid");
            it.folder = true;
            it.sub = js(x, "year");
        }
        else
        {
            const std::string file = js(x, "file");
            it.id = file;
            it.play = base + "/vfs/" + urlenc(file);
            it.sub = key == "episodes" ? "S" + js(x, "season") + " E" + js(x, "episode") : js(x, "year");
        }
        out.push_back(std::move(it));
    }
    cJSON_Delete(root);
    return true;
}

// ------------------------------------------------------------------ worker

// ------------------------------------------------------------------ v9.50: YouTube (InnerTube, YouTube's own API)
// v9.49 used public Invidious instances: in the console log every one failed (403/401/502/HTML challenge). Now PS Play
// talks to www.youtube.com/youtubei/v1 like the official apps: "search" with the WEB client (videoRenderer items,
// continuation token for more results), "player" with the ANDROID_VR client (direct stream URLs without signature
// decoding: muxed formats, HLS for live) and the IOS client as a second try (HLS manifest = all qualities).
// Tree: root -> Search / Trending / Music / Gaming / News / Movies (topic searches); "yt:q:<text>" and
// "yt:c:<token>|<text>" (more results); a video is a folder "yt:v:<id>" listing its playable streams.
} // namespace ms
} // namespace psplay
#include <curl/curl.h>
namespace psplay
{
namespace ms
{
inline std::string &yt_visitor() { static std::string v; return v; } /* v9.51: responseContext.visitorData */
inline size_t yt_wr(char *p, size_t s, size_t n, void *u)
{
    std::string *b = static_cast<std::string *>(u);
    if (b->size() + s * n > (8u << 20)) return 0;
    b->append(p, s * n);
    return s * n;
}
inline long yt_post(const std::string &url, const std::string &json, const std::string &ua, std::string &body,
                    const std::string &extra = std::string())
{
    CURL *c = curl_easy_init();
    if (!c) return -1;
    struct curl_slist *h = nullptr;
    h = curl_slist_append(h, "Content-Type: application/json");
    h = curl_slist_append(h, "Accept-Language: en-US,en;q=0.9");
    if (!yt_visitor().empty()) h = curl_slist_append(h, ("X-Goog-Visitor-Id: " + yt_visitor()).c_str());
    for (std::size_t a = 0; a < extra.size();) /* v9.57: X-YouTube-Client-Name/Version, Origin */
    {
        std::size_t e = extra.find('\n', a);
        if (e == std::string::npos) e = extra.size();
        if (e > a) h = curl_slist_append(h, extra.substr(a, e - a).c_str());
        a = e + 1;
    }
    body.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, json.c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(json.size()));
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, yt_wr);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    long st = -1;
    if (curl_easy_perform(c) == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    return st;
}
inline std::string yt_esc(const std::string &s)
{
    std::string o;
    for (unsigned char ch : s)
    {
        if (ch == '"' || ch == '\\') { o += '\\'; o += static_cast<char>(ch); }
        else if (ch < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", ch); o += b; }
        else o += static_cast<char>(ch);
    }
    return o;
}
/* v9.72: YouTube area (Settings > Area): two-letter region code, default IT */
inline std::string yt_gl()
{
    std::string v;
    if (FILE *f = std::fopen("/data/ps_play/yt_area.txt", "rb")) { char b[16]; if (std::fgets(b, sizeof b, f)) v = b; std::fclose(f); }
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
    return v.size() == 2 ? v : std::string("IT");
}
inline std::string yt_vd()
{
    return yt_visitor().empty() ? std::string() : ",\"visitorData\":\"" + yt_visitor() + "\"";
}
inline std::string yt_web_ctx()
{
    return "{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"2.20250925.01.00\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"" + yt_vd() + "}}";
}
/* text of {"simpleText":..} or {"runs":[{"text":..}..]} */
inline std::string yt_text(const cJSON *o)
{
    if (!o) return "";
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(o, "simpleText");
    if (cJSON_IsString(st)) return st->valuestring;
    std::string r;
    const cJSON *runs = cJSON_GetObjectItemCaseSensitive(o, "runs"), *x;
    cJSON_ArrayForEach(x, runs) r += js(x, "text");
    return r;
}
/* v9.71: first value stored under `key` anywhere below o */
inline const cJSON *yt_find_key(const cJSON *o, const char *key, int depth)
{
    if (!o || depth > 10) return nullptr;
    const cJSON *c;
    cJSON_ArrayForEach(c, o)
    {
        if (c->string && std::strcmp(c->string, key) == 0) return c;
        if (cJSON_IsObject(c) || cJSON_IsArray(c))
        {
            const cJSON *r = yt_find_key(c, key, depth + 1);
            if (r) return r;
        }
    }
    return nullptr;
}
/* every videoRenderer anywhere in the answer, plus the first continuation token */
inline void yt_walk(const cJSON *o, std::vector<Item> &out, std::string &cont, int depth)
{
    if (!o || depth > 40) return;
    if (cJSON_IsObject(o))
    {
        const cJSON *vr = cJSON_GetObjectItemCaseSensitive(o, "videoRenderer");
        if (!vr) vr = cJSON_GetObjectItemCaseSensitive(o, "compactVideoRenderer"); /* v9.85: "next" answers (recommended) */
        if (vr)
        {
            const std::string id = js(vr, "videoId");
            if (!id.empty())
            {
                Item it;
                it.id = "yt:v:" + id;
                it.title = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "title"));
                std::string sub = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "ownerText"));
                if (sub.empty()) sub = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "longBylineText"));
                const std::string len = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "lengthText"));
                const std::string views = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "shortViewCountText"));
                const std::string when = yt_text(cJSON_GetObjectItemCaseSensitive(vr, "publishedTimeText")); // PYMS: the upload date (4th field)
                it.sub = sub + "\t" + (len.empty() ? std::string("LIVE") : len) + "\t" + views + (when.empty() ? std::string() : "\t" + when); /* v9.51: grid fields */
                it.image = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg" /* v10.01: hqdefault always present; maxres/mqdefault 404d 28 times in log #51 */;
                it.folder = true;
                out.push_back(std::move(it));
            }
            return;
        }
        /* v9.90: the new web shape ("next" recommendations, home): lockupViewModel - contentId, a title, metadata rows
           (channel; views, age) and a duration badge on the thumbnail. */
        const cJSON *lk = cJSON_GetObjectItemCaseSensitive(o, "lockupViewModel");
        if (lk)
        {
            const std::string id = js(lk, "contentId"), type = js(lk, "contentType");
            if (!id.empty() && (type.empty() || type.find("VIDEO") != std::string::npos))
            {
                auto get = [](const cJSON *x, std::initializer_list<const char *> path) {
                    for (const char *k : path) { if (!x) return x; x = cJSON_GetObjectItemCaseSensitive(x, k); }
                    return x;
                };
                const cJSON *meta = get(lk, {"metadata", "lockupMetadataViewModel"});
                Item it;
                it.id = "yt:v:" + id;
                it.title = js(get(meta, {"title"}), "content");
                std::string channel, views, len;
                if (const cJSON *rows = get(meta, {"metadata", "contentMetadataViewModel", "metadataRows"}); cJSON_IsArray(rows))
                {
                    int r = 0;
                    for (const cJSON *row = rows->child; row; row = row->next, ++r)
                    {
                        const cJSON *parts = cJSON_GetObjectItemCaseSensitive(row, "metadataParts");
                        if (!cJSON_IsArray(parts) || !parts->child) continue;
                        const std::string first = js(cJSON_GetObjectItemCaseSensitive(parts->child, "text"), "content");
                        if (r == 0) channel = first; else if (views.empty()) views = first;
                    }
                }
                if (const cJSON *ov = get(lk, {"contentImage", "thumbnailViewModel", "overlays"}); cJSON_IsArray(ov))
                    for (const cJSON *o2 = ov->child; o2 && len.empty(); o2 = o2->next)
                        if (const cJSON *bs = get(o2, {"thumbnailOverlayBadgeViewModel", "thumbnailBadges"}); cJSON_IsArray(bs) && bs->child)
                            len = js(get(bs->child, {"thumbnailBadgeViewModel"}), "text");
                if (!it.title.empty())
                {
                    it.sub = channel + "\t" + (len.empty() ? std::string("LIVE") : len) + "\t" + views;
                    it.image = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg" /* v10.01: hqdefault always present; maxres/mqdefault 404d 28 times in log #51 */;
                    it.folder = true;
                    out.push_back(std::move(it));
                }
            }
            return;
        }
        const cJSON *shelf = cJSON_GetObjectItemCaseSensitive(o, "shelfRenderer"); /* v9.71: TV shelves keep their titles */
        if (shelf)
        {
            const std::string st = yt_text(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(
                                       cJSON_GetObjectItemCaseSensitive(shelf, "headerRenderer"), "shelfHeaderRenderer"), "title"));
            if (!st.empty())
            {
                Item h;
                h.id = "yt:shelf";
                h.title = st;
                out.push_back(std::move(h));
            }
        }
        const cJSON *tr = cJSON_GetObjectItemCaseSensitive(o, "tileRenderer"); /* v9.60: TV client answers */
        if (tr)
        {
            const std::string ct = js(tr, "contentType");
            const std::string id = js(tr, "contentId");
            if (!id.empty() && (ct.empty() || ct == "TILE_CONTENT_TYPE_VIDEO"))
            {
                const cJSON *md = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(tr, "metadata"), "tileMetadataRenderer");
                Item it;
                it.id = "yt:v:" + id;
                it.title = yt_text(cJSON_GetObjectItemCaseSensitive(md, "title"));
                std::string owner, info;
                const cJSON *lines = cJSON_GetObjectItemCaseSensitive(md, "lines"), *ln;
                int li = 0;
                cJSON_ArrayForEach(ln, lines)
                {
                    const cJSON *items = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ln, "lineRenderer"), "items"), *x;
                    std::string t;
                    cJSON_ArrayForEach(x, items) t += yt_text(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "lineItemRenderer"), "text"));
                    (li++ == 0 ? owner : info) += t;
                }
                std::string dur;
                {
                    const cJSON *ov = yt_find_key(tr, "thumbnailOverlayTimeStatusRenderer", 0);
                    if (ov) dur = yt_text(cJSON_GetObjectItemCaseSensitive(ov, "text"));
                }
                it.sub = owner + "\t" + dur + "\t" + info;
                it.image = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg" /* v10.01: hqdefault always present; maxres/mqdefault 404d 28 times in log #51 */;
                it.folder = true;
                out.push_back(std::move(it));
            }
            return;
        }
        const cJSON *cc = cJSON_GetObjectItemCaseSensitive(o, "continuationCommand");
        if (cc && cont.empty()) cont = js(cc, "token");
        // v1.005 b39: the TV client's feeds carry it as nextContinuationData.continuation - the signed-in home stopped at
        // 16 videos with no "More" (log #76: "browse default: 16 videos" and never "+ more")
        if (cont.empty())
            if (const cJSON *nc = cJSON_GetObjectItemCaseSensitive(o, "nextContinuationData")) cont = js(nc, "continuation");
    }
    const cJSON *ch;
    cJSON_ArrayForEach(ch, o) yt_walk(ch, out, cont, depth + 1);
}
/* v9.85: the videos YouTube recommends next to one (the player's cards) - the WEB "next" request, as the search */
inline bool yt_related(const std::string &video_id, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const std::string json = std::string("{\"context\":") + yt_web_ctx() + ",\"videoId\":\"" + yt_esc(video_id) + "\"}";
    const long st = yt_post("https://www.youtube.com/youtubei/v1/next?prettyPrint=false", json,
                            "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36",
                            body);
    if (st != 200) { err = "YouTube next: HTTP " + std::to_string(st); PPL_W("services", "youtube next %s -> %ld", video_id.c_str(), st); return false; }
    cJSON *j = cJSON_Parse(body.c_str());
    if (!j) { err = "YouTube next: bad answer"; return false; }
    std::string cont;
    yt_walk(j, out, cont, 0);
    cJSON_Delete(j);
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Item &i) { return i.id == "yt:v:" + video_id || i.id.rfind("yt:v:", 0) != 0; }), out.end());
    if (out.size() > 24) out.resize(24);
    PPL_I("services", "youtube next %s: %zu recommended", video_id.c_str(), out.size());
    if (out.empty()) // a shape the parser does not know yet
    {
        const std::size_t k = body.find("ViewModel\"");
        PPL_W("services", "youtube next: nothing recognised; near: %.160s", k == std::string::npos ? body.c_str() : body.c_str() + (k > 60 ? k - 60 : 0));
    }
    return true;
}
inline bool yt_search(const std::string &q, const std::string &token, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const std::string json = token.empty()
        ? std::string("{\"context\":") + yt_web_ctx() + ",\"query\":\"" + yt_esc(q) + "\"}"
        : std::string("{\"context\":") + yt_web_ctx() + ",\"continuation\":\"" + yt_esc(token) + "\"}";
    const long st = yt_post("https://www.youtube.com/youtubei/v1/search?prettyPrint=false", json,
                            "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/129.0 Safari/537.36",
                            body);
    if (st != 200) { err = "YouTube search: HTTP " + std::to_string(st); PPL_W("services", "youtube search -> %ld", st); return false; }
    cJSON *j = cJSON_Parse(body.c_str());
    if (!j) { err = "YouTube search: bad answer"; return false; }
    {
        const std::string vd = js(cJSON_GetObjectItemCaseSensitive(j, "responseContext"), "visitorData");
        if (!vd.empty()) yt_visitor() = vd;
    }
    std::string cont;
    yt_walk(j, out, cont, 0);
    cJSON_Delete(j);
    if (!cont.empty() && !out.empty())
    {
        Item more;
        more.id = "yt:c:" + cont + "|" + q;
        more.title = "More results";
        more.folder = true;
        out.push_back(std::move(more));
    }
    return true;
}
} // namespace ms
} // namespace psplay
#include <algorithm>
#include <atomic>
#include <ctime>
#include <unistd.h>
#include "psplay/yt_jsc.hpp" // v9.57: signature / n challenges (yt-dlp EJS in QuickJS)
namespace psplay
{
namespace ms
{

// ---------------- v9.58: YouTube sign-in (TV device flow, as the YouTube TV app and SmartTube) ----------------
inline const char *yt_cid() { return "861556708454-d6dlm3lh05idd8npek18k6be8ba3oc68.apps.googleusercontent.com"; }
inline const char *yt_csec() { return "SboVhoG9s0rNafixCSGGKXAT"; }
inline std::atomic<bool> &yt_login_cancel() { static std::atomic<bool> c{false}; return c; }
inline std::string &yt_access() { static std::string t; return t; }
inline long &yt_access_exp() { static long e = 0; return e; }
inline std::string yt_auth_file() { return dp("/data/ps_play/yt_auth.json"); } // PYMS: dp() keeps its account in /data/pyms
inline bool yt_token_call(const std::string &json, cJSON **out)
{
    std::string body;
    const long st = yt_post("https://www.youtube.com/o/oauth2/token", json, "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version", body);
    *out = cJSON_Parse(body.c_str());
    return st == 200 && *out;
}
/* "Authorization: Bearer ..." when signed in (refreshed when needed), else "" - b99: for either account (file, cache) */
inline std::string yt_bearer_from(const std::string &file, std::string &access, long &access_exp)
{
    const long now = static_cast<long>(std::time(nullptr));
    if (!access.empty() && now < access_exp - 60) return "Authorization: Bearer " + access;
    std::string f;
    if (FILE *fp = std::fopen(file.c_str(), "rb")) { char b[4096]; size_t n = std::fread(b, 1, sizeof b, fp); f.assign(b, n); std::fclose(fp); }
    cJSON *j = cJSON_Parse(f.c_str());
    const std::string rt = j ? js(j, "refresh_token") : "";
    if (j) cJSON_Delete(j);
    if (rt.empty()) return "";
    cJSON *r = nullptr;
    if (yt_token_call(std::string("{\"client_id\":\"") + yt_cid() + "\",\"client_secret\":\"" + yt_csec() + "\",\"refresh_token\":\"" + yt_esc(rt) +
                      "\",\"grant_type\":\"refresh_token\"}", &r))
    {
        access = js(r, "access_token");
        const cJSON *e = cJSON_GetObjectItemCaseSensitive(r, "expires_in");
        access_exp = now + (cJSON_IsNumber(e) ? static_cast<long>(e->valuedouble) : 3000);
    }
    else
        PPL_W("services", "youtube: token refresh failed");
    if (r) cJSON_Delete(r);
    return access.empty() ? "" : "Authorization: Bearer " + access;
}
inline std::string yt_bearer() { return yt_bearer_from(yt_auth_file(), yt_access(), yt_access_exp()); }
// b99: YouTube Music's own Google account (signed in apart from YouTube: another account, or the same one), its own file
inline std::string &ytm_access() { static std::string t; return t; }
inline long &ytm_access_exp() { static long e = 0; return e; }
inline std::string ytm_auth_file() { return dp("/data/ps_play/ytm_auth.json"); } // PYMS: dp() keeps its account in /data/pyms
inline std::string ytm_bearer() { return yt_bearer_from(ytm_auth_file(), ytm_access(), ytm_access_exp()); }
inline void ytm_sign_out() { ::unlink(ytm_auth_file().c_str()); ytm_access().clear(); ytm_access_exp() = 0; }
/* device flow: show(code, url) is called once the code is known; returns when signed in, expired or cancelled */
template <class Show> inline bool yt_device_login(Show show, std::string &err, bool music = false)   // b99: music = YouTube Music's account
{
    yt_login_cancel() = false;
    std::string body;
    char dev[40];
    std::snprintf(dev, sizeof(dev), "%08lx-psplay-%ld", static_cast<unsigned long>(std::rand()), static_cast<long>(std::time(nullptr)));
    const long st = yt_post("https://www.youtube.com/o/oauth2/device/code",
                            std::string("{\"client_id\":\"") + yt_cid() + "\",\"scope\":\"http://gdata.youtube.com https://www.googleapis.com/auth/youtube-paid-content\","
                            "\"device_id\":\"" + dev + "\",\"device_model\":\"ytlr::\"}", "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version", body);
    cJSON *j = cJSON_Parse(body.c_str());
    if (st != 200 || !j)
    {   // b100: Google's answer in the log (b99: "restricted_client" for the youtube.readonly scope, now removed)
        err = "device code: HTTP " + std::to_string(st) + (j && !js(j, "error").empty() ? " " + js(j, "error") : std::string());
        if (j) cJSON_Delete(j);
        PPL_W("services", "youtube login: %s | %.160s", err.c_str(), body.c_str());
        return false;
    }
    const std::string device = js(j, "device_code"), code = js(j, "user_code");
    std::string url = js(j, "verification_url");
    if (url.empty()) url = "https://www.google.com/device";
    const cJSON *iv = cJSON_GetObjectItemCaseSensitive(j, "interval"), *ex = cJSON_GetObjectItemCaseSensitive(j, "expires_in");
    const int interval = cJSON_IsNumber(iv) ? std::max(2, iv->valueint) : 5;
    const long until = static_cast<long>(std::time(nullptr)) + (cJSON_IsNumber(ex) ? ex->valueint : 1800);
    cJSON_Delete(j);
    show(code, url);
    PPL_I("services", "youtube login: code %s at %s", code.c_str(), url.c_str());
    while (!yt_login_cancel() && static_cast<long>(std::time(nullptr)) < until)
    {
        for (int i = 0; i < interval * 10 && !yt_login_cancel(); ++i) ::usleep(100000);
        cJSON *r = nullptr;
        const bool ok = yt_token_call(std::string("{\"client_id\":\"") + yt_cid() + "\",\"client_secret\":\"" + yt_csec() + "\",\"code\":\"" + yt_esc(device) +
                                      "\",\"grant_type\":\"http://oauth.net/grant_type/device/1.0\"}", &r);
        const std::string e = r ? js(r, "error") : "";
        if (r && !js(r, "refresh_token").empty())
        {
            const std::string out = std::string("{\"refresh_token\":\"") + yt_esc(js(r, "refresh_token")) + "\"}";
            if (FILE *fp = std::fopen((music ? ytm_auth_file() : yt_auth_file()).c_str(), "wb")) { std::fputs(out.c_str(), fp); std::fclose(fp); }
            (music ? ytm_access() : yt_access()) = js(r, "access_token");
            const cJSON *ei = cJSON_GetObjectItemCaseSensitive(r, "expires_in");
            (music ? ytm_access_exp() : yt_access_exp()) = static_cast<long>(std::time(nullptr)) + (cJSON_IsNumber(ei) ? static_cast<long>(ei->valuedouble) : 3000);
            cJSON_Delete(r);
            PPL_I("services", "%s login: signed in", music ? "youtube music" : "youtube");
            return true;
        }
        if (r) cJSON_Delete(r);
        if (!ok && !e.empty() && e != "authorization_pending" && e != "slow_down") { err = e; PPL_W("services", "youtube login: %s", e.c_str()); return false; }
        (void)ok;
    }
    err = yt_login_cancel() ? "cancelled" : "code expired";
    return false;
}
// v9.62: preferred quality (Quality chip) and the chosen account profile (brand account page id)
inline std::string yt_pref(const char *name)
{
    std::string v;
    if (FILE *f = std::fopen((std::string("/data/ps_play/") + name).c_str(), "rb")) { char b[256]; if (std::fgets(b, sizeof b, f)) v = b; std::fclose(f); }
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
    return v;
}
inline int yt_max_height() { const int q = std::atoi(yt_pref("yt_quality.txt").c_str()); return q > 0 ? q : 1080; }
inline std::string yt_user_ctx()
{
    const std::string pid = yt_pref("yt_profile.txt");
    return pid.empty() ? std::string() : ",\"user\":{\"onBehalfOfUser\":\"" + pid + "\"}";
}
/* profiles of the signed-in Google account: (name, pageId); the main one has an empty pageId */
/* v9.72: first/second keep the old pair interface (name, brand-account page id); photo = account picture */
struct YtProfile
{
    std::string first, second, photo;
    bool selected = false;
};
inline void yt_accounts_walk(const cJSON *o, std::vector<YtProfile> &out, int d)
{
    if (!o || d > 40) return;
    if (cJSON_IsObject(o))
    {
        const cJSON *ai = cJSON_GetObjectItemCaseSensitive(o, "accountItem");
        if (ai)
        {
            std::string name = yt_text(cJSON_GetObjectItemCaseSensitive(ai, "accountName")), pid;
            const cJSON *toks = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ai, "serviceEndpoint"),
                                "selectActiveIdentityEndpoint"), "supportedTokens"), *t;
            cJSON_ArrayForEach(t, toks)
            {
                const cJSON *pt = cJSON_GetObjectItemCaseSensitive(t, "pageIdToken");
                if (pt) pid = js(pt, "pageId");
            }
            if (!name.empty())
            {
                YtProfile pr;
                pr.first = name;
                pr.second = pid;
                const cJSON *th = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ai, "accountPhoto"), "thumbnails");
                if (cJSON_IsArray(th))
                {
                    const cJSON *t0 = cJSON_GetArrayItem(th, 0);
                    if (t0) pr.photo = js(t0, "url");
                }
                if (pr.photo.rfind("//", 0) == 0) pr.photo = "https:" + pr.photo;
                pr.selected = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(ai, "isSelected"));
                out.push_back(pr);
            }
            return;
        }
    }
    const cJSON *c;
    cJSON_ArrayForEach(c, o) yt_accounts_walk(c, out, d + 1);
}
inline std::vector<YtProfile> yt_accounts()
{
    std::vector<YtProfile> out;
    const std::string bearer = yt_bearer();
    if (bearer.empty()) return out;
    std::string body;
    const long st = yt_post("https://www.youtube.com/youtubei/v1/account/accounts_list?prettyPrint=false",
                            "{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"5.20260707\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"}}}",
                            "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 TV Safari/538.1", body,
                            "X-YouTube-Client-Name: 7\nX-YouTube-Client-Version: 5.20260707\n" + bearer);
    cJSON *j = cJSON_Parse(body.c_str());
    if (j) { yt_accounts_walk(j, out, 0); cJSON_Delete(j); }
    PPL_I("services", "youtube accounts: HTTP %ld, %zu profiles", st, out.size());
    return out;
}
inline void yt_save_profile(const YtProfile &p)
{
    auto wr = [](const char *path, const std::string &v) { if (FILE *f = std::fopen(path, "wb")) { std::fputs(v.c_str(), f); std::fclose(f); } };
    wr("/data/ps_play/yt_profile_name.txt", p.first);
    wr("/data/ps_play/yt_profile_photo.txt", p.photo);
}
/* after sign-in: remember the name and picture of the account YouTube says is selected (else the first) */
inline void yt_pick_current(const std::vector<YtProfile> &v)
{
    for (const auto &p : v)
        if (p.selected) { yt_save_profile(p); return; }
    if (!v.empty()) yt_save_profile(v[0]);
}
inline void yt_sign_out()
{
    yt_access().clear();
    yt_access_exp() = 0;
    yt_visitor().clear();
}
inline bool yt_player(const std::string &id, std::vector<Item> &out, std::string &err)
{
    Item audio_only; // v10.03: the audio-only rendition, for YouTube Music
    /* v9.51: v9.50 got LOGIN_REQUIRED ("not a bot") from ANDROID_VR and no plain URL from IOS. Order now: WEB with a
     * Safari user agent (HLS manifest, no PO token), TVHTML5, ANDROID_VR, IOS - all with the visitorData of a search. */
    if (yt_visitor().empty()) { std::vector<Item> tmp; std::string e2; yt_search("music", "", tmp, e2); }
    const std::string vd = yt_vd();
    /* v9.57: clients as yt-dlp 2026.07 (defaults tv_samsung, visionos, web): VISIONOS needs no JS player; TVHTML5
     * (Samsung) needs the signature timestamp and the n/sig challenges solved (yt_jsc.hpp); then ANDROID_VR, IOS */
    int sts = 0;
    {
        std::string pid, code, e2;
        yt_player_js(pid, code, sts, e2);
    }
    const std::string pbc = sts ? ",\"playbackContext\":{\"contentPlaybackContext\":{\"signatureTimestamp\":" + std::to_string(sts) + "}}" : std::string();
    const std::string ctx_vision = "{\"client\":{\"clientName\":\"VISIONOS\",\"clientVersion\":\"1.02\",\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\","
                                   "\"osName\":\"visionOS\",\"osVersion\":\"26.5.23O471\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"" + vd + "}}";
    const std::string ctx_tv = "{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"5.20260707\",\"deviceMake\":\"Samsung\",\"deviceModel\":\"UKS9800\","
                               "\"osName\":\"Tizen\",\"osVersion\":\"2.4.0\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"" + vd + "}" + yt_user_ctx() + "}";
    const std::string ctx_vr = "{\"client\":{\"clientName\":\"ANDROID_VR\",\"clientVersion\":\"1.65.10\",\"deviceMake\":\"Oculus\",\"deviceModel\":"
                               "\"Quest 3\",\"androidSdkVersion\":32,\"osName\":\"Android\",\"osVersion\":\"12L\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"" + vd + "}}";
    const std::string ctx_ios = "{\"client\":{\"clientName\":\"IOS\",\"clientVersion\":\"20.10.4\",\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\","
                                "\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\",\"hl\":\"en\",\"gl\":\"" + yt_gl() + "\"" + vd + "}}";
    const struct { std::string ctx; const char *ua; const char *cid; const char *cver; bool js; } clients[] = {
        { ctx_vision, "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15", "101", "1.02", false },
        { ctx_tv, "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 TV Safari/538.1", "7", "5.20260707", true },
        { ctx_vr, "com.google.android.apps.youtube.vr.oculus/1.65.10 (Linux; U; Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip", "28", "1.65.10", false },
        { ctx_ios, "com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)", "5", "20.10.4", false } };
    const std::string thumb = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg" /* v10.01: hqdefault always present; maxres/mqdefault 404d 28 times in log #51 */;
    std::string why;
    for (const auto &cl : clients)
    {
        std::string body;
        const std::string json = std::string("{\"context\":") + cl.ctx + (cl.js ? pbc : std::string()) + ",\"videoId\":\"" + yt_esc(id) +
                                 "\",\"contentCheckOk\":true,\"racyCheckOk\":true}";
        const long st = yt_post("https://www.youtube.com/youtubei/v1/player?prettyPrint=false", json, cl.ua, body,
                                std::string("X-YouTube-Client-Name: ") + cl.cid + "\nX-YouTube-Client-Version: " + cl.cver +
                                    "\nOrigin: https://www.youtube.com" + (cl.js ? [] { const std::string b = yt_bearer(); return b.empty() ? b : "\n" + b; }() : std::string()));
        if (st != 200) { why = "HTTP " + std::to_string(st); continue; }
        cJSON *j = cJSON_Parse(body.c_str());
        if (!j) { why = "bad answer"; continue; }
        const cJSON *ps = cJSON_GetObjectItemCaseSensitive(j, "playabilityStatus");
        const std::string status = js(ps, "status");
        const std::string title = js(cJSON_GetObjectItemCaseSensitive(j, "videoDetails"), "title");
        const cJSON *sd = cJSON_GetObjectItemCaseSensitive(j, "streamingData");
        if (status != "OK" || !sd)
        {
            why = status + " " + js(ps, "reason");
            PPL_W("services", "youtube player %s: %s", id.c_str(), why.c_str());
            cJSON_Delete(j);
            continue;
        }
        if (cl.js) yt_resolve_formats(const_cast<cJSON *>(sd), why); // v9.57: signatureCipher + n challenges
        { // v9.68: subtitles - Italian, then English, then the first track (manual before automatic), as SRT sidecars
            const cJSON *tr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "captions"),
                              "playerCaptionsTracklistRenderer"), "captionTracks"), *t;
            std::string best;
            int score = -1;
            // v1.005: the subtitle language follows the user's preference (yt_sub_pref.txt, written from Settings >
            // Subtitle language) instead of a fixed Italian-first order; manual tracks still beat auto-captions.
            const std::string sub_s = yt_pref("yt_sub_pref.txt").empty() ? std::string("en") : yt_pref("yt_sub_pref.txt");
            std::vector<std::string> subprefs;
            for (std::size_t a2 = 0; a2 <= sub_s.size();)
            {
                std::size_t e2 = sub_s.find(',', a2);
                if (e2 == std::string::npos) e2 = sub_s.size();
                if (e2 > a2) subprefs.push_back(sub_s.substr(a2, e2 - a2));
                a2 = e2 + 1;
            }
            cJSON_ArrayForEach(t, tr)
            {
                const std::string lang = js(t, "languageCode"), kind = js(t, "kind");
                int langsc = 1;
                for (std::size_t k = 0; k < subprefs.size(); ++k)
                    if (lang.rfind(subprefs[k], 0) == 0) { langsc = 30 - 5 * static_cast<int>(k); break; }
                const int sc = langsc + (kind == "asr" ? 0 : 5); // manual (not asr) preferred
                if (sc > score && !js(t, "baseUrl").empty()) { score = sc; best = js(t, "baseUrl"); }
            }
            std::string vtt;
            if (!best.empty() && yt_get_url(best + "&fmt=vtt", vtt) == 200 && vtt.rfind("WEBVTT", 0) == 0)
            {
                std::string srt;
                int n = 0;
                std::size_t at = 0;
                bool in_cue = false;
                while (at < vtt.size())
                {
                    std::size_t e = vtt.find('\n', at);
                    std::string l = vtt.substr(at, e == std::string::npos ? std::string::npos : e - at);
                    at = e == std::string::npos ? vtt.size() : e + 1;
                    while (!l.empty() && l.back() == '\r') l.pop_back();
                    const std::size_t arrow = l.find(" --> ");
                    if (arrow != std::string::npos)
                    {
                        std::string a1 = l.substr(0, arrow), a2 = l.substr(arrow + 5);
                        a2 = a2.substr(0, a2.find(' '));
                        for (std::string *x : { &a1, &a2 })
                        {
                            if (std::count(x->begin(), x->end(), ':') == 1) *x = "00:" + *x;
                            std::replace(x->begin(), x->end(), '.', ',');
                        }
                        srt += std::to_string(++n) + "\n" + a1 + " --> " + a2 + "\n";
                        in_cue = true;
                    }
                    else if (l.empty()) { if (in_cue) srt += "\n"; in_cue = false; }
                    else if (in_cue)
                    {
                        std::string c;
                        bool tag = false;
                        for (char ch : l) { if (ch == '<') tag = true; else if (ch == '>') tag = false; else if (!tag) c += ch; }
                        srt += c + "\n";
                    }
                }
                if (n > 0)
                {
                    const std::string base = std::string(yt_cache_dir()) + "/" + id;
                    yt_save(base + ".srt", srt);
                    yt_save(base + "_hls.srt", srt);
                    PPL_I("services", "youtube %s: subtitles %d cues", id.c_str(), n);
                }
            }
        }
        std::string hls = js(sd, "hlsManifestUrl");
        if (!hls.empty())
        {
            /* v9.62: the v9.61 console log shows the HLS master opening in 25-35 s and FFmpeg picking a VP9 variant
             * (software decoding: slow, black picture). Keep ONE H.264 variant (<= the Quality chip) + the audio
             * renditions in a local master playlist. */
            std::string master;
            if (yt_get_url(hls, master) == 200 && master.rfind("#EXTM3U", 0) == 0)
            {
                std::string head = "#EXTM3U\n", best_inf, best_url;
                std::vector<std::string> media_lines; // v9.70: audio renditions, only one is kept
                long best_bw = -1, best_score = -1;
                const int maxh = yt_max_height();
                std::size_t at = 0;
                std::string pending;
                while (at < master.size())
                {
                    std::size_t e = master.find('\n', at);
                    std::string l = master.substr(at, e == std::string::npos ? std::string::npos : e - at);
                    at = e == std::string::npos ? master.size() : e + 1;
                    while (!l.empty() && l.back() == '\r') l.pop_back();
                    if (l.rfind("#EXT-X-MEDIA:", 0) == 0) media_lines.push_back(l);
                    else if (l.rfind("#EXT-X-INDEPENDENT", 0) == 0) head += l + "\n";
                    else if (l.rfind("#EXT-X-STREAM-INF:", 0) == 0) pending = l;
                    else if (!pending.empty() && !l.empty() && l[0] != '#')
                    {
                        const bool avc = pending.find("avc1") != std::string::npos;
                        const bool vp9 = pending.find("vp09") != std::string::npos; /* v9.72: only above 1080p (no H.264 there) */
                        int hgt = 0;
                        const std::size_t r = pending.find("RESOLUTION=");
                        if (r != std::string::npos) { const std::size_t x = pending.find('x', r); if (x != std::string::npos) hgt = std::atoi(pending.c_str() + x + 1); }
                        const std::size_t b = pending.find("BANDWIDTH=");
                        const long bw = b == std::string::npos ? 0 : std::atol(pending.c_str() + b + 10);
                        double fps = 0.0;
                        const std::size_t fr = pending.find("FRAME-RATE=");
                        if (fr != std::string::npos) fps = std::atof(pending.c_str() + fr + 11);
                        /* v9.71: any <= 30 fps variant beats any 60 fps one (1080p60 showed ~25 of 58 frames/s in the log) */
                        const long score = bw + ((fps > 30.5 && yt_pref("yt_fps.txt") != "60") ? 0L : 100000000L);
                        if ((avc || (vp9 && maxh > 1080 && hgt > 1080)) && hgt <= maxh && score > best_score) { best_score = score; best_bw = bw; best_inf = pending; best_url = l; }
                        pending.clear();
                    }
                }
                if (!best_url.empty() && best_inf.find("mp4a") != std::string::npos && best_inf.find("AUDIO=") == std::string::npos)
                {
                    hls = best_url; // v9.69: muxed variant (video + audio): no local master needed
                    PPL_I("services", "youtube %s: H.264 muxed variant %ld bps, played directly", id.c_str(), best_bw);
                }
                else if (!best_url.empty())
                {
                    const std::string path = std::string(yt_cache_dir()) + "/" + id + "_hls.m3u8";
                    /* v9.70: videos with auto-dubbing list 40+ audio languages: FFmpeg's HLS demuxer opens and downloads
                     * EVERY rendition (v9.68/v9.69 logs: 46-77 s to open "(42 tracce)", then frozen on the first frame).
                     * Keep one: the DEFAULT (original language) of the group the chosen variant uses. */
                    std::string gid;
                    {
                        const std::size_t g = best_inf.find("AUDIO=\"");
                        if (g != std::string::npos)
                        {
                            const std::size_t e = best_inf.find('"', g + 7);
                            if (e != std::string::npos) gid = best_inf.substr(g + 7, e - g - 7);
                        }
                    }
                    /* v9.71: up to 3 audio languages, the best first and DEFAULT: "original" (name), DEFAULT=YES, then the
                     * user's languages (yt_audio_pref.txt, written from Settings > Audio languages; default en,it). v9.70 kept
                     * the first listed rendition when none was DEFAULT: alphabetical order = Arabic. */
                    std::string first_audio, chosen;
                    std::vector<std::pair<int, std::string>> cand;
                    const std::string prefs_s = yt_pref("yt_audio_pref.txt").empty() ? std::string("en,it") : yt_pref("yt_audio_pref.txt");
                    std::vector<std::string> prefs;
                    for (std::size_t a2 = 0; a2 <= prefs_s.size();)
                    {
                        std::size_t e2 = prefs_s.find(',', a2);
                        if (e2 == std::string::npos) e2 = prefs_s.size();
                        if (e2 > a2) prefs.push_back(prefs_s.substr(a2, e2 - a2));
                        a2 = e2 + 1;
                    }
                    auto attr = [](const std::string &l, const char *key) {
                        const std::string k = std::string(key) + "=\"";
                        const std::size_t p = l.find(k);
                        if (p == std::string::npos) return std::string();
                        const std::size_t e = l.find('"', p + k.size());
                        return e == std::string::npos ? std::string() : l.substr(p + k.size(), e - p - k.size());
                    };
                    for (const std::string &m : media_lines)
                    {
                        if (m.find("TYPE=AUDIO") == std::string::npos) continue;
                        if (first_audio.empty()) first_audio = m;
                        if (!gid.empty() && m.find("GROUP-ID=\"" + gid + "\"") == std::string::npos) continue;
                        std::string low = m;
                        for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        int sc = 0;
                        // v1.005 (user: YouTube was picking the Italian dub instead of the default/original). The
                        // ORIGINAL/DEFAULT track must win over a preferred-language dub; a language preference only
                        // breaks ties between non-original tracks. So originality is weighted far above language.
                        if (low.find("original") != std::string::npos) sc += 5000;
                        if (m.find("DEFAULT=YES") != std::string::npos) sc += 3000;
                        const std::string lang = attr(low, "language");
                        for (std::size_t k = 0; k < prefs.size(); ++k)
                            if (!lang.empty() && lang.rfind(prefs[k], 0) == 0) { sc += 200 - 40 * static_cast<int>(k); break; }
                        cand.push_back({sc, m});
                    }
                    std::stable_sort(cand.begin(), cand.end(),
                                     [](const std::pair<int, std::string> &x, const std::pair<int, std::string> &y) { return x.first > y.first; });
                    if (cand.empty() && !first_audio.empty()) cand.push_back({0, first_audio});
                    for (std::size_t k = 0; k < cand.size() && k < 3; ++k)
                    {
                        std::string line = cand[k].second;
                        const std::size_t y1 = line.find("DEFAULT=YES"), n1 = line.find("DEFAULT=NO");
                        if (k == 0 && y1 == std::string::npos && n1 != std::string::npos) line.replace(n1, 10, "DEFAULT=YES");
                        if (k > 0 && y1 != std::string::npos) line.replace(y1, 11, "DEFAULT=NO");
                        chosen += line + "\n";
                    }
                    PPL_I("services", "youtube %s: %zu audio renditions in the master, %zu kept (best: %.80s)", id.c_str(), media_lines.size(),
                          std::min<std::size_t>(3, cand.size()), cand.empty() ? "-" : cand[0].second.c_str());
                    if (!cand.empty()) // v10.02: the best audio rendition on its own - YouTube Music plays it, no 1080p video
                    {
                        const std::size_t u0 = cand[0].second.find("URI=\"");
                        if (u0 != std::string::npos)
                        {
                            const std::size_t u1 = cand[0].second.find('"', u0 + 5);
                            Item a;
                            a.id = id; a.title = "Audio"; a.sub = title; a.image = thumb;
                            a.play = cand[0].second.substr(u0 + 5, u1 == std::string::npos ? std::string::npos : u1 - u0 - 5);
                            audio_only = std::move(a); // v10.03: kept aside - added LAST, so YouTube keeps its video
                        }
                    }
                    yt_save(path, head + chosen + best_inf + "\n" + best_url + "\n");
                    hls = path;
                    PPL_I("services", "youtube %s: HLS H.264 variant %ld bps", id.c_str(), best_bw);
                }
            }
            Item it;
            it.id = id; it.title = "Auto"; it.sub = title; it.image = thumb; it.play = hls;
            out.push_back(std::move(it));
            if (!audio_only.play.empty()) out.push_back(std::move(audio_only)); // only YouTube Music asks for it by name
        }
        const cJSON *fs = cJSON_GetObjectItemCaseSensitive(sd, "formats"), *f;
        std::vector<Item> q;
        cJSON_ArrayForEach(f, fs)
        {
            const std::string url = js(f, "url");
            if (url.empty()) continue; /* signatureCipher: not decoded */
            Item it;
            it.id = id;
            it.title = js(f, "qualityLabel");
            if (it.title.empty()) it.title = js(f, "quality");
            it.sub = title;
            it.image = thumb;
            it.play = url;
            q.push_back(std::move(it));
        }
        for (std::size_t i = q.size(); i-- > 0;) out.push_back(std::move(q[i]));
        /* v9.52: only separate video and audio files (adaptiveFormats) with plain URLs - the iOS answer in the v9.51
         * log - are joined by a local HLS master playlist: video as the main stream, audio as an alternate rendition */
        if (out.empty())
        {
            const cJSON *af = cJSON_GetObjectItemCaseSensitive(sd, "adaptiveFormats"), *f2;
            std::string vurl, aurl, vq;
            long long vlen = 0, alen = 0; // v9.60: contentLength -> byte-range segments
            int vh = 0, abr = 0;
            double dur = 0;
            cJSON_ArrayForEach(f2, af)
            {
                const std::string url = js(f2, "url"), mime = js(f2, "mimeType");
                if (url.empty()) continue;
                const cJSON *h = cJSON_GetObjectItemCaseSensitive(f2, "height"), *br = cJSON_GetObjectItemCaseSensitive(f2, "bitrate");
                const cJSON *ad = cJSON_GetObjectItemCaseSensitive(f2, "approxDurationMs");
                if (cJSON_IsString(ad)) dur = std::atof(ad->valuestring) / 1000.0;
                const long long clen = std::atoll(js(f2, "contentLength").c_str());
                if (mime.rfind("video/mp4", 0) == 0 && mime.find("avc1") != std::string::npos && cJSON_IsNumber(h) &&
                    h->valueint <= yt_max_height() && h->valueint > vh)
                { vh = h->valueint; vurl = url; vq = js(f2, "qualityLabel"); vlen = clen; }
                if (mime.rfind("audio/mp4", 0) == 0 && cJSON_IsNumber(br) && br->valueint > abr)
                { abr = br->valueint; aurl = url; alen = clen; }
            }
            if (!vurl.empty() && !aurl.empty())
            {
                ::mkdir("/data/ps_play/cache", 0777);
                ::mkdir("/data/ps_play/cache/yt", 0777);
                const std::string base = "/data/ps_play/cache/yt/" + id;
                char d[32];
                std::snprintf(d, sizeof(d), "%.3f", dur > 0 ? dur : 36000.0);
                auto wr = [](const std::string &path, const std::string &text) {
                    FILE *fp = std::fopen(path.c_str(), "wb");
                    if (!fp) return false;
                    std::fwrite(text.data(), 1, text.size(), fp);
                    std::fclose(fp);
                    return true;
                };
                const std::string media = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-TARGETDURATION:" +
                                          std::to_string(static_cast<long>(dur > 0 ? dur + 1 : 36001)) + "\n#EXTINF:" + d + ",\n";
                /* v9.60: 8 MB byte ranges (EXT-X-BYTERANGE) - v9.52 asked for whole files and googlevideo refused the big
                 * video file: YouTube played audio only */
                auto ranged = [&](const std::string &u, long long len) {
                    if (len <= 0) return media + u + "\n#EXT-X-ENDLIST\n";
                    const long long ch = 8LL << 20;
                    const double total = dur > 0 ? dur : 3600.0;
                    std::string m = "#EXTM3U\n#EXT-X-VERSION:4\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-TARGETDURATION:" +
                                    std::to_string(static_cast<long>(total * ch / len) + 2) + "\n";
                    for (long long off = 0; off < len; off += ch)
                    {
                        const long long n = std::min(ch, len - off);
                        char ln[96];
                        std::snprintf(ln, sizeof(ln), "#EXTINF:%.3f,\n#EXT-X-BYTERANGE:%lld@%lld\n", total * static_cast<double>(n) / static_cast<double>(len), n, off);
                        m += ln + u + "\n";
                    }
                    return m + "#EXT-X-ENDLIST\n";
                };
                const bool ok = wr(base + "_v.m3u8", ranged(vurl, vlen)) &&
                                wr(base + "_a.m3u8", ranged(aurl, alen)) &&
                                wr(base + ".m3u8", "#EXTM3U\n#EXT-X-VERSION:3\n"
                                   "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"audio\",DEFAULT=YES,AUTOSELECT=YES,URI=\"" + id + "_a.m3u8\"\n"
                                   "#EXT-X-STREAM-INF:BANDWIDTH=4000000,AUDIO=\"aud\"\n" + id + "_v.m3u8\n");
                if (ok)
                {
                    Item it;
                    it.id = id; it.title = vq.empty() ? "Best quality" : vq + " (video + audio)"; it.sub = title;
                    it.image = thumb; it.play = base + ".m3u8";
                    out.push_back(std::move(it));
                    PPL_I("services", "youtube %s: adaptive %dp + audio %d bps -> %s.m3u8", id.c_str(), vh, abr, base.c_str());
                }
            }
        }
        cJSON_Delete(j);
        if (!out.empty()) return true;
        why = "no direct stream";
        PPL_W("services", "youtube player %s: OK but no plain URL / HLS (client %.40s)", id.c_str(), cl.ctx.c_str() + 26);
    }
    err = "YouTube player: " + why;
    return false;
}

/* v9.60: signed-in pages through the TV client (home feed FEwhat_to_watch, FEsubscriptions, FEhistory...) */
inline bool yt_browse_tv(const std::string &browse_id, std::vector<Item> &out, std::string &err, const std::string &bearer_in = std::string())
{   // b99: bearer_in = another account's token (YouTube Music), without the YouTube profile (brand account)
    const std::string bearer = bearer_in.empty() ? yt_bearer() : bearer_in;
    if (bearer.empty()) { err = "sign in first (Sign in (QR))"; return false; }
    // v9.84: TVHTML5 5.x is refused (HTTP 400 in the user's logs for every signed-in page): current 7.x versions are
    // tried in turn and the one that answers is kept; the account's own page if a brand-account request is refused.
    static const char *const kTv[] = {"7.20250923.13.00", "7.20250219.14.00", "7.20240724.13.00", "5.20260707"};
    static int good = 0;
    std::string body;
    long st = 0;
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const int v = (good + attempt % 4) % 4;
        const bool brand = attempt < 4 && bearer_in.empty();
        const std::string ver = kTv[v];
        const bool is_cont = browse_id.rfind("cont:", 0) == 0; // v1.005: the next page of a feed
        const std::string json = "{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"" + ver + "\",\"hl\":\"en\",\"gl\":\"" + yt_gl() +
                                 "\"}" + (brand ? yt_user_ctx() : std::string()) + "}," +
                                 (is_cont ? "\"continuation\":\"" + yt_esc(browse_id.substr(5)) + "\"}" : "\"browseId\":\"" + browse_id + "\"}");
        body.clear();
        st = yt_post("https://www.youtube.com/youtubei/v1/browse?prettyPrint=false", json,
                     "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/25.lts.30.1034943-gold (unlike Gecko), Unknown_TV_Unknown_0/Unknown (Unknown, Unknown)",
                     body, "X-YouTube-Client-Name: 7\nX-YouTube-Client-Version: " + ver + "\nOrigin: https://www.youtube.com\n" + bearer);
        if (st == 200) { good = v; break; }
        std::string why;
        if (cJSON *e = cJSON_Parse(body.c_str()))
        {
            if (const cJSON *er = cJSON_GetObjectItem(e, "error"))
                if (const cJSON *m = cJSON_GetObjectItem(er, "message"); cJSON_IsString(m)) why = m->valuestring;
            cJSON_Delete(e);
        }
        PPL_W("services", "youtube browse %s (TV %s%s) -> %ld %s", browse_id.c_str(), ver.c_str(), brand ? "" : ", main account", st, why.c_str());
        if (st != 400 && st != 403) break; // not a refusal of the request itself: no point trying the others
        if (yt_user_ctx().empty() && attempt == 3) break; // no brand account: the second half is the same requests
    }
    if (st != 200) { err = "YouTube " + browse_id + ": HTTP " + std::to_string(st); return false; }
    cJSON *j = cJSON_Parse(body.c_str());
    if (!j) { err = "bad answer"; return false; }
    std::string cont;
    yt_walk(j, out, cont, 0);
    cJSON_Delete(j);
    PPL_I("services", "youtube browse %s: %zu videos (TV %s)%s", browse_id.c_str(), out.size(), kTv[good], cont.empty() ? "" : " + more");
    if (!cont.empty() && !out.empty()) // v1.005: the feed goes on - the page fetches it by itself when you scroll near the end
    {
        Item more;
        more.id = "yt:c:" + cont + "|@tv";
        more.title = "More results";
        more.folder = true;
        out.push_back(std::move(more));
    }
    if (out.empty()) // what came back, to teach the parser a new shape
    {
        const std::size_t k = body.find("Renderer\"");
        PPL_W("services", "youtube browse %s: no video recognised; first renderer near: %.160s", browse_id.c_str(),
              k == std::string::npos ? body.c_str() : body.c_str() + (k > 60 ? k - 60 : 0));
    }
    return true;
}
inline bool ytm_list(const std::string &node, std::vector<Item> &out, std::string &err); // v10.02: more_media.hpp
inline bool yt_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    (void)a;
    if (node.rfind("ytm", 0) == 0) // v10.02: YouTube Music inside the YouTube tile
        return ytm_list(node, out, err);
    if (node.empty())
    {
        /* v9.71: the home = YouTube's own recommendations (signed in, TV home) or trending; no chips: the TV rail has them */
        std::string e2;
        bool got = false;
        if (!yt_bearer().empty())
        {
            got = yt_browse_tv("default", out, e2) && out.size() > 2;
            if (!got) { out.clear(); got = yt_browse_tv("FEwhat_to_watch", out, e2) && out.size() > 2; }
        }
        if (!got)
        {
            out.clear();
            Item h;
            h.id = "yt:shelf";
            h.title = "Trending";
            out.push_back(std::move(h));
            yt_search(yt_gl() == "IT" ? "trending italia" : "trending now", "", out, e2);
        }
        else if (out[0].id != "yt:shelf")
        {
            Item h;
            h.id = "yt:shelf";
            h.title = "Recommended";
            out.insert(out.begin(), std::move(h));
        }
        if (out.size() <= 1) { err = e2.empty() ? std::string("no videos") : e2; return false; }
        return true;
    }
    if (node.rfind("yt:q:", 0) == 0)
    {
        const std::string q = node.substr(5);
        Item h;
        h.id = "yt:shelf";
        h.title = "Results for \"" + q + "\"";
        out.push_back(std::move(h));
        return yt_search(q, "", out, err);
    }
    if (node.rfind("yt:t:", 0) == 0) /* v9.71: "Title|query" topic page (Music, Gaming...) */
    {
        const std::string rest = node.substr(5);
        const std::size_t bar = rest.find('|');
        Item h;
        h.id = "yt:shelf";
        h.title = rest.substr(0, bar);
        out.push_back(std::move(h));
        return yt_search(bar == std::string::npos ? rest : rest.substr(bar + 1), "", out, err);
    }
    if (node.rfind("yt:c:", 0) == 0)
    {
        const std::string rest = node.substr(5);
        const std::size_t bar = rest.find('|');
        if (bar != std::string::npos && rest.substr(bar + 1) == "@tv") // v1.005: the next page of a signed-in TV feed
            return yt_browse_tv("cont:" + rest.substr(0, bar), out, err);
        return yt_search(bar == std::string::npos ? "" : rest.substr(bar + 1), rest.substr(0, bar), out, err);
    }
    if (node.rfind("yt:v:", 0) == 0)
        return yt_player(node.substr(5), out, err);
    if (node.rfind("yt:b:", 0) == 0) // v9.60
    {
        const std::string bid = node.substr(5);
        if (!yt_browse_tv(bid, out, err)) return false;
        if (out.empty()) { err = "nothing here"; return false; }
        if (out[0].id != "yt:shelf")
        {
            Item h;
            h.id = "yt:shelf";
            h.title = bid == "FEsubscriptions" ? "Subscriptions" : bid == "FEhistory" ? "History" : "For you";
            out.insert(out.begin(), std::move(h));
        }
        return true;
    }
    err = "unknown node";
    return false;
}

} // namespace ms
} // namespace psplay
#include "psplay/music_servers.hpp" // v10.02: Subsonic family, podcasts, Audiobookshelf
#include "psplay/audio_online.hpp"  // v10.02: Radio Browser, Jamendo, Audius, Spreaker, RaiPlay Sound, LibriVox, IA
#include "psplay/dlna_client.hpp"   // v10.02: DLNA media servers
#include "psplay/net_services.hpp"  // v10.02: WebDAV, qBittorrent, Transmission, Sonarr, Radarr, Prowlarr, Jackett
#include "psplay/cloud.hpp"         // v10.02: OneDrive, Dropbox, Google Drive, Synology
#include "psplay/photos.hpp"        // v10.02: Immich, NASA APOD, Unsplash, Flickr
#include "psplay/social_ms.hpp"     // v1.005 b40: PS Play Social (kind "social")
#include "psplay/android_link.hpp"  // v1.005 b43: Android Link (kind "android", ppadb payload)
#include "psplay/mega.hpp"          // v10.02: MEGA
#include "psplay/cameras.hpp"       // v10.02: IP cameras (RTSP, ONVIF)
#include "psplay/plex.hpp"          // v10.02: Plex
#include "psplay/video_online.hpp"  // v10.02: Twitch, PeerTube, Dailymotion, Internet Archive, Free TV (iptv-org)
#include "psplay/tvheadend.hpp"     // v10.02: Tvheadend
#include "psplay/reading.hpp"       // v10.02: Komga, Kavita, OPDS (Calibre-Web)
#include "psplay/more_media.hpp"    // v10.02: YouTube Music, Invidious, TED
#include "psplay/accounts.hpp"      // v10.02: accounts and services manager
#include "psplay/hub_lists.hpp"     // v10.02: Gallery and Books service hubs
#include "psplay/manga.hpp"         // v10.02: MangaDex manga reader
#include "psplay/steam.hpp"         // v10.02: Steam library + play on the PC (Moonlight)
#include "psplay/spotify.hpp"       // v10.02: Spotify (Spot5 engine)
#include "psplay/gfn.hpp"           // v10.02: GeForce NOW sign-in + catalog
#include "psplay/xcloud.hpp"        // v10.02: native Xbox Cloud Gaming (ported from PSBox, GPL-3.0)
namespace psplay
{
namespace ms
{

// v10.02: the services' three operations as free functions, shared by the worker below and the web panel (/api/ms/*)
inline bool ms_any_login(const std::string &k, Account &acct, std::string &err)
{
    Result rr;
    Result &r = rr;
    r.acct = acct;
    const bool ok = k == "youtube" || k == "podcast" || k == "radio" || k == "audio" || k == "dlna" ? true /* no account */
           : k == "subsonic" ? sub_login(r.acct, r.err) /* v10.02 */
           : k == "onedrive" || k == "dropbox" || k == "gdrive" || k == "photos" || k == "mega" || k == "cams" || k == "plex" || k == "video" ||
                             k == "freetv" || k == "ytmusic" ? true /* sign-in happens inside the tree */
           : k == "immich" ? im_login(r.acct, r.err)
           : k == "synology" ? syn_login(r.acct, r.err)
           : k == "tvh" ? tvh_login(r.acct, r.err)
           : k == "komga" ? kg_login(r.acct, r.err)
           : k == "kavita" ? kv_login(r.acct, r.err)
           : k == "opds" ? opds_login(r.acct, r.err)
           : k == "webdav" ? dav_login(r.acct, r.err)
           : k == "qbit" ? qb_login(r.acct, r.err)
           : k == "transmission" ? tr_login(r.acct, r.err)
           : k == "sonarr" || k == "radarr" ? arr_login(r.acct, r.err)
           : k == "prowlarr" || k == "jackett" ? idx_login(r.acct, r.err)
           : k == "abs" ? abs_login(r.acct, r.err)      /* v10.02 */
           : k == "xtream" ? xt_login(r.acct, r.err)
           : k == "kodi" ? kodi_login(r.acct, r.err)
                         : emby_login(r.acct, r.err);
    acct = r.acct;
    err = r.err;
    return ok;
}
// ---- v10.03: better song covers for every online music service
// 1) the same picture in high resolution (YouTube Music / Google "=w60-h60", i.ytimg "default", Deezer, Jamendo "width=",
//    Audius "150x150", iTunes "100x100bb");
// 2) a song with no picture gets one from the iTunes Search API (free, no key) by "artist title" - at most 12 per page,
//    answers kept for the session.
inline std::string cover_hires(std::string u)
{
    if (u.empty()) return u;
    auto rep = [&](const char *a, const char *b) { const std::size_t p = u.find(a); if (p != std::string::npos) u.replace(p, std::strlen(a), b); };
    if (u.find("googleusercontent.com") != std::string::npos || u.find("ggpht.com") != std::string::npos)
    {
        const std::size_t eq = u.rfind('=');
        if (eq != std::string::npos && u.find("-h", eq) != std::string::npos) u = u.substr(0, eq) + "=w544-h544-l90-rj";
    }
    else if (u.find("i.ytimg.com") != std::string::npos) { rep("/default.jpg", "/hqdefault.jpg"); rep("/mqdefault.jpg", "/hqdefault.jpg"); }
    else if (u.find("dzcdn.net") != std::string::npos) { rep("/56x56-", "/500x500-"); rep("/250x250-", "/500x500-"); }
    else if (u.find("jamendo.com") != std::string::npos) { rep("width=200", "width=500"); rep("width=100", "width=500"); }
    else if (u.find("audius") != std::string::npos) rep("150x150", "480x480");
    else if (u.find("mzstatic.com") != std::string::npos) { rep("100x100bb", "600x600bb"); rep("60x60bb", "600x600bb"); }
    return u;
}
inline std::string cover_lookup(const std::string &artist, const std::string &title)
{
    static std::mutex mx;
    static std::map<std::string, std::string> cache;
    const std::string q = artist + " " + title;
    { std::lock_guard<std::mutex> lk(mx); auto it = cache.find(q); if (it != cache.end()) return it->second; }
    std::string body, art;
    if (api_req("GET", "https://itunes.apple.com/search?media=music&entity=song&limit=1&term=" + urlenc(q), "", "", body, 1 << 20) == 200)
    {
        cJSON *j = cJSON_Parse(body.c_str());
        art = cover_hires(js(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j, "results"), 0), "artworkUrl100"));
        cJSON_Delete(j);
    }
    std::lock_guard<std::mutex> lk(mx);
    cache[q] = art;
    return art;
}
inline void music_covers(const std::string &kind, std::vector<Item> &items)
{
    static const char *kMusic[] = {"ytmusic", "subsonic", "radio", "podcast", "abs", "raisound", "jamendo", "audius", "spreaker", "librivox", "lastfm", "spotify"};
    bool music = false;
    for (const char *m : kMusic) if (kind == m) music = true;
    if (!music) return;
    int lookups = 0;
    for (Item &it : items)
    {
        it.image = cover_hires(it.image);
        if (it.image.empty() && !it.folder && !it.play.empty() && !it.title.empty() && lookups < 12 && kind != "radio")
        {
            ++lookups;
            it.image = cover_lookup(it.sub, it.title); // "sub" is the artist on the music services
        }
    }
}
inline bool ms_any_list(const std::string &k, Account &acct, const std::string &node, std::vector<Item> &items, std::string &err)
{
    Result rr;
    Result &r = rr;
    r.acct = acct;
    struct { std::string node; } j{node};
    const bool ok = k == "youtube" ? yt_list(r.acct, j.node, r.items, r.err) /* v9.49 */
                       : k == "subsonic" ? sub_list(r.acct, j.node, r.items, r.err) /* v10.02 */
                       : k == "podcast" ? pod_list(j.node, r.items, r.err)          /* v10.02 */
                       : k == "radio" ? radio_list(j.node, r.items, r.err)          /* v10.02 */
                       : k == "audio" ? aud_list(j.node, r.items, r.err)            /* v10.02 */
                       : k == "dlna" ? dlna_list(r.acct, j.node, r.items, r.err)    /* v10.02 */
                       : k == "onedrive" ? od_list(j.node, r.items, r.err)
                       : k == "dropbox" ? dbx_list(j.node, r.items, r.err)
                       : k == "gdrive" ? gd_list(j.node, r.items, r.err)
                       : k == "immich" ? im_list(r.acct, j.node, r.items, r.err)
                       : k == "photos" ? photos_list(j.node, r.items, r.err)
                       : k == "social" ? social_list(j.node, r.items, r.err)   /* v1.005 b40 */
                       : k == "android" ? android_list(j.node, r.items, r.err) /* v1.005 b43 */
                       : k == "mega" ? mega::list(j.node, r.items, r.err)
                       : k == "cams" ? cams_list(j.node, r.items, r.err)
                       : k == "plex" ? plex::list(j.node, r.items, r.err)
                       : k == "video" ? [&] { bool h = false; const bool ok = more_video_list(j.node, r.items, r.err, h); return h ? ok : video_list(j.node, r.items, r.err); }()
                       : k == "ytmusic" ? ytm_list(j.node, r.items, r.err)
                       : k == "accounts" ? acc_list(j.node, r.items, r.err)
                       : k == "cloudgaming" ? cg_list(j.node, r.items, r.err)
                       : k == "gallery" ? gallery_hub_list(j.node, r.items, r.err)
                       : k == "books" ? books_hub_list(j.node, r.items, r.err)
                       : k == "manga" ? manga::list(j.node, r.items, r.err)
                       : k == "steam" ? steam::list(j.node, r.items, r.err)
                       : k == "spotify" ? spotify::list(j.node, r.items, r.err)
                       : k == "gfn" ? gfn::list(j.node, r.items, r.err)
                       : k == "xcloud" ? xc::list(j.node, r.items, r.err)
                       : k == "freetv" ? freetv_list(j.node, r.items, r.err)
                       : k == "tvh" ? tvh_list(r.acct, j.node, r.items, r.err)
                       : k == "komga" ? kg_list(r.acct, j.node, r.items, r.err)
                       : k == "kavita" ? kv_list(r.acct, j.node, r.items, r.err)
                       : k == "opds" ? opds_list(r.acct, j.node, r.items, r.err)
                       : k == "synology" ? syn_list(r.acct, j.node, r.items, r.err)
                       : k == "webdav" ? dav_list(r.acct, j.node, r.items, r.err)
                       : k == "qbit" ? qb_list(r.acct, j.node, r.items, r.err)
                       : k == "transmission" ? tr_list(r.acct, j.node, r.items, r.err)
                       : k == "sonarr" || k == "radarr" ? arr_list(r.acct, j.node, r.items, r.err)
                       : k == "prowlarr" || k == "jackett" ? idx_list(r.acct, j.node, r.items, r.err)
                       : k == "abs" ? abs_list(r.acct, j.node, r.items, r.err)      /* v10.02 */
                       : k == "xtream" ? xt_list(r.acct, j.node, r.items, r.err)
                       : k == "kodi" ? kodi_list(r.acct, j.node, r.items, r.err)
                                     : emby_list(r.acct, j.node, r.items, r.err);
    music_covers(k, r.items); // v10.03: high-resolution covers, and one for songs that have none
    items = std::move(r.items);
    err = r.err;
    return ok;
}
inline std::string ms_any_resolve(const std::string &play, std::string &err)
{
    std::string url;
    bool handled = false;
    if (play.rfind("mega:", 0) == 0 || play.rfind("megapub:", 0) == 0) url = mega::resolve(play, err);
    else if (play.rfind("ytm:", 0) == 0) url = ytm_resolve(play.substr(4), err);
    else
    {
        url = video_resolve(play, err, handled);
        if (!handled) url = resolve_play(play, err);
    }
    return url;
}

class Client
{
  public:
    Client()
    {
        ::pthread_mutex_init(&mx_, nullptr);
        ::pthread_cond_init(&cv_, nullptr);
    }
    void login(const Account &a, int gen) { push({1, gen, a, ""}); }
    void list(const Account &a, const std::string &node, int gen) { push({2, gen, a, node}); }
    // v10.02: links that need network work before playing (MEGA, YouTube Music, Twitch, cloud...) - resolved here,
    // so the UI never freezes; the result comes back as kind 4 with the direct URL in .node (empty = failed, see .err)
    void resolve(const Account &a, const std::string &play, int gen) { push({4, gen, a, play}); }
    // v10.02: Jellyfin/Emby playback report, node = "<itemId>|<event>|<seconds>|<paused>"
    void report(const Account &a, const std::string &item, int ev, double pos, bool paused)
    {
        push({3, 0, a, item + "|" + std::to_string(ev) + "|" + std::to_string(pos) + "|" + (paused ? "1" : "0")});
    }
    bool take(Result &out)
    {
        ::pthread_mutex_lock(&mx_);
        const bool any = !results_.empty();
        if (any)
        {
            out = std::move(results_.front());
            results_.pop_front();
        }
        ::pthread_mutex_unlock(&mx_);
        return any;
    }
    bool busy() const { return busy_; }

  private:
    struct Job
    {
        int kind, gen;
        Account acct;
        std::string node;
    };
    void push(Job j)
    {
        ::pthread_mutex_lock(&mx_);
        jobs_.push_back(std::move(j));
        if (!started_)
        {
            started_ = true;
            spawn_worker("media_servers", &Client::main_thunk, this);
        }
        ::pthread_cond_signal(&cv_);
        ::pthread_mutex_unlock(&mx_);
    }
    static void *main_thunk(void *self)
    {
        static_cast<Client *>(self)->main();
        return nullptr;
    }
    void main()
    {
        for (;;)
        {
            ::pthread_mutex_lock(&mx_);
            while (jobs_.empty())
                ::pthread_cond_wait(&cv_, &mx_);
            Job j = std::move(jobs_.front());
            jobs_.pop_front();
            busy_ = true;
            ::pthread_mutex_unlock(&mx_);
            Result r;
            r.kind = j.kind;
            r.gen = j.gen;
            r.node = j.node;
            r.acct = j.acct;
            r.acct.url = norm_url(r.acct.url);
            const std::string &k = r.acct.kind;
            if (j.kind == 3) // v10.02: fire-and-forget playback report
            {
                std::vector<std::string> f;
                std::size_t at = 0;
                for (;;)
                {
                    const std::size_t sep = j.node.find('|', at);
                    f.push_back(j.node.substr(at, sep == std::string::npos ? std::string::npos : sep - at));
                    if (sep == std::string::npos) break;
                    at = sep + 1;
                }
                if (f.size() == 4 && (k == "jellyfin" || k == "emby"))
                    emby_report(r.acct, f[0], std::atoi(f[1].c_str()), std::atof(f[2].c_str()), f[3] == "1");
                else if (f.size() == 4 && k == "subsonic") // v10.02: now playing / play count
                {
                    const int ev = std::atoi(f[1].c_str());
                    if (ev == 0 || (ev == 2 && std::atof(f[2].c_str()) > 30.0))
                        sub_scrobble(r.acct, f[0], ev == 2);
                }
                else if (f.size() == 4 && (k == "komga" || k == "kavita")) // v10.02: reading progress (page index)
                    read_progress(r.acct, f[0], std::atoi(f[2].c_str()), std::atoi(f[1].c_str()) == 2);
                else if (f.size() == 4 && k == "plex") // v10.02: Plex timeline
                    plex::report(f[0], std::atoi(f[1].c_str()), std::atof(f[2].c_str()));
                else if (f.size() == 4 && k == "abs" && std::atoi(f[1].c_str()) > 0) // v10.02: listening position
                    abs_progress(r.acct, f[0], std::atof(f[2].c_str()), 0.0);
                ::pthread_mutex_lock(&mx_);
                busy_ = false;
                ::pthread_mutex_unlock(&mx_);
                continue;
            }
            if (j.kind == 4) // v10.02: resolve a link off the UI thread
            {
                std::string e;
                const std::string url = ms_any_resolve(j.node, e);
                r.node = url;
                r.err = e;
                r.ok = !url.empty();
                PPL_I("services", "resolve %s -> %s", k.c_str(), r.ok ? "ok" : e.c_str());
            }
            else if (j.kind == 1)
            {
                r.ok = ms_any_login(k, r.acct, r.err);
                PPL_I("services", "login %s su %s: %s", k.c_str(), redact_url(r.acct.url).c_str(),
                      r.ok ? "ok" : r.err.c_str());
            }
            else
            {
                r.ok = ms_any_list(k, r.acct, j.node, r.items, r.err);
                const bool secret = j.node.rfind("lfmkey:", 0) == 0 || j.node.rfind("lfmlogin:", 0) == 0 ||
                                    j.node.rfind("lbkey:", 0) == 0 || j.node.rfind("jamkey:", 0) == 0 ||
                                    j.node.rfind("odid:", 0) == 0 || j.node.rfind("dbxkey:", 0) == 0 || j.node.rfind("dbxcode:", 0) == 0 ||
                                    j.node.rfind("gdid:", 0) == 0 || j.node.rfind("gdcode:", 0) == 0 ||
                                    j.node.rfind("unkey:", 0) == 0 || j.node.rfind("flkey:", 0) == 0 || j.node.rfind("nasakey:", 0) == 0 ||
                                    j.node.rfind("megalogin:", 0) == 0 || j.node.rfind("megalink:", 0) == 0 || j.node.rfind("mega:p", 0) == 0 ||
                                    j.node.rfind("camadd:", 0) == 0 || j.node.rfind("onvifcred:", 0) == 0 || j.node.rfind("cams:save:", 0) == 0 ||
                                    j.node.rfind("pikey:", 0) == 0 || j.node.rfind("gpcred:", 0) == 0 || j.node.rfind("gpnccred:", 0) == 0 ||
                                    j.node.rfind("acck_", 0) == 0 || j.node.rfind("gdid:", 0) == 0; // v10.02
                PPL_I("services", "%s: nodo '%s' -> %zu voci%s%s", k.c_str(), secret ? "<credenziali>" : j.node.c_str(), r.items.size(),
                      r.ok ? "" : ", error: ", r.ok ? "" : r.err.c_str());
            }
            ::pthread_mutex_lock(&mx_);
            results_.push_back(std::move(r));
            busy_ = false;
            ::pthread_mutex_unlock(&mx_);
        }
    }

    pthread_mutex_t mx_;
    pthread_cond_t cv_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    bool started_ = false;
    volatile bool busy_ = false;
};

} // namespace ms
} // namespace psplay
