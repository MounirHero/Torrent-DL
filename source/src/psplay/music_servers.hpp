// PS Play v10.02 - music services on the media-server framework (psplay::ms):
//   "subsonic": Subsonic API servers - Navidrome, Airsonic(-Advanced), Gonic, Funkwhale, Ampache, LMS...
//   "podcast":  podcasts without an account - Apple charts and search, RSS feeds, local subscriptions
//   "abs":      Audiobookshelf - libraries, continue listening, books split by audio file, progress sync
// Every service exposes the same tree of folders and playable items as Jellyfin/Emby (see media_servers.hpp).
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/net.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/region.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{
namespace ms
{

// ================================================================== Subsonic family
inline std::string sub_hex(const std::string &s)
{
    static const char *h = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) { o += h[c >> 4]; o += h[c & 15]; }
    return o;
}
// a.uid = user, a.token = "enc:<hex password>" (accepted by every Subsonic-compatible server)
inline std::string sub_q(const Account &a)
{
    return "u=" + urlenc(a.uid) + "&p=" + a.token + "&v=1.16.1&c=psplay&f=json";
}
inline std::string sub_url(const Account &a, const char *ep, const std::string &extra = "")
{
    return a.url + "/rest/" + ep + ".view?" + sub_q(a) + extra;
}

inline bool sub_login(Account &a, std::string &err)
{
    a.uid = a.user;
    a.token = "enc:" + sub_hex(a.pass);
    std::string body;
    const int st = http_get(sub_url(a, "ping"), body, 1 << 20);
    if (st <= 0) { err = "server not reachable"; return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *sr = cJSON_GetObjectItemCaseSensitive(r, "subsonic-response");
    const std::string status = js(sr, "status");
    const std::string msg = js(cJSON_GetObjectItemCaseSensitive(sr, "error"), "message");
    cJSON_Delete(r);
    if (status != "ok")
    {
        err = !msg.empty() ? msg : st == 200 ? L("not a Subsonic answer") : "HTTP " + std::to_string(st);
        return false;
    }
    return true;
}

inline std::string sub_dur(const cJSON *x)
{
    const int d = std::atoi(js(x, "duration").c_str());
    if (d <= 0) return "";
    char b[16];
    std::snprintf(b, sizeof b, "%d:%02d", d / 60, d % 60);
    return b;
}
inline void sub_song(const Account &a, const cJSON *x, std::vector<Item> &out)
{
    Item it;
    it.id = js(x, "id");
    it.title = js(x, "title");
    it.type = "Audio";
    const std::string art = js(x, "artist"), alb = js(x, "album"), d = sub_dur(x);
    it.sub = art;
    if (!alb.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + alb;
    if (!d.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + d;
    it.year = js(x, "year");
    it.genres = js(x, "genre");
    it.runtime_s = std::atof(js(x, "duration").c_str());
    it.artist = art;
    it.album = alb;
    if (!js(x, "coverArt").empty())
        it.image = sub_url(a, "getCoverArt", "&size=300&id=" + urlenc(js(x, "coverArt")));
    it.play = sub_url(a, "stream", "&id=" + urlenc(it.id));
    if (!it.id.empty()) out.push_back(std::move(it));
}
inline void sub_album(const Account &a, const cJSON *x, std::vector<Item> &out)
{
    Item it;
    it.id = "sub:album:" + js(x, "id");
    it.title = js(x, "name").empty() ? js(x, "title") : js(x, "name");
    it.type = "Album";
    it.folder = true;
    it.sub = js(x, "artist");
    it.year = js(x, "year");
    if (!it.year.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + it.year;
    it.genres = js(x, "genre");
    if (!js(x, "coverArt").empty())
        it.image = sub_url(a, "getCoverArt", "&size=300&id=" + urlenc(js(x, "coverArt")));
    out.push_back(std::move(it));
}
inline void sub_artist(const Account &a, const cJSON *x, std::vector<Item> &out)
{
    Item it;
    it.id = "sub:artist:" + js(x, "id");
    it.title = js(x, "name");
    it.type = "Artist";
    it.folder = true;
    const std::string n = js(x, "albumCount");
    if (!n.empty()) it.sub = n + L(" albums");
    if (!js(x, "coverArt").empty())
        it.image = sub_url(a, "getCoverArt", "&size=300&id=" + urlenc(js(x, "coverArt")));
    out.push_back(std::move(it));
}
inline const cJSON *sub_arr(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return v; // a single element may come as an object: callers handle both
}
template <class F> inline void sub_each(const cJSON *v, F f)
{
    if (cJSON_IsArray(v))
        for (int i = 0; i < cJSON_GetArraySize(v); ++i) f(cJSON_GetArrayItem(v, i));
    else if (cJSON_IsObject(v))
        f(v);
}

inline bool sub_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        const char *v[][2] = {{"sub:albums:newest", L("Recently added")}, {"sub:albums:frequent", L("Most played")},
                              {"sub:albums:recent", L("Recently played")}, {"sub:random", L("Random tracks")},
                              {"sub:albums:random", L("Random albums")},        {"sub:artists", L("Artists")},
                              {"sub:albums:alphabeticalByName", L("All albums")}, {"sub:playlists", "Playlist"},
                              {"sub:starred", L("Favourites")},                  {"sub:search", L("Search")}};
        for (auto &e : v)
        {
            Item it;
            it.id = e[0];
            it.title = e[1];
            it.folder = true;
            it.type = "Virtual";
            out.push_back(std::move(it));
        }
        return true;
    }
    std::string url;
    if (node == "sub:artists") url = sub_url(a, "getArtists");
    else if (node.rfind("sub:artist:", 0) == 0) url = sub_url(a, "getArtist", "&id=" + urlenc(node.substr(11)));
    else if (node.rfind("sub:albums:", 0) == 0) url = sub_url(a, "getAlbumList2", "&size=200&type=" + node.substr(11));
    else if (node.rfind("sub:album:", 0) == 0) url = sub_url(a, "getAlbum", "&id=" + urlenc(node.substr(10)));
    else if (node == "sub:random") url = sub_url(a, "getRandomSongs", "&size=150");
    else if (node == "sub:playlists") url = sub_url(a, "getPlaylists");
    else if (node.rfind("sub:playlist:", 0) == 0) url = sub_url(a, "getPlaylist", "&id=" + urlenc(node.substr(13)));
    else if (node == "sub:starred") url = sub_url(a, "getStarred2");
    else if (node.rfind("sub:", 0) != 0) url = sub_url(a, "getSong", "&id=" + urlenc(node)); // a song id from Recents
    else if (node.rfind("sub:q:", 0) == 0)
        url = sub_url(a, "search3", "&artistCount=20&albumCount=40&songCount=80&query=" + urlenc(node.substr(6)));
    else { err = "unknown node"; return false; }
    std::string body;
    const int st = http_get(url, body, 16 << 20);
    if (st != 200) { err = st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st); return false; }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *sr = cJSON_GetObjectItemCaseSensitive(root, "subsonic-response");
    if (js(sr, "status") != "ok")
    {
        err = js(cJSON_GetObjectItemCaseSensitive(sr, "error"), "message");
        if (err.empty()) err = L("invalid answer");
        cJSON_Delete(root);
        return false;
    }
    if (node == "sub:artists")
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "artists"), "index"),
                 [&](const cJSON *ix) { sub_each(sub_arr(ix, "artist"), [&](const cJSON *x) { sub_artist(a, x, out); }); });
    else if (node.rfind("sub:artist:", 0) == 0)
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "artist"), "album"), [&](const cJSON *x) { sub_album(a, x, out); });
    else if (node.rfind("sub:albums:", 0) == 0)
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "albumList2"), "album"), [&](const cJSON *x) { sub_album(a, x, out); });
    else if (node.rfind("sub:album:", 0) == 0)
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "album"), "song"), [&](const cJSON *x) { sub_song(a, x, out); });
    else if (node == "sub:random")
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "randomSongs"), "song"), [&](const cJSON *x) { sub_song(a, x, out); });
    else if (node == "sub:playlists")
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "playlists"), "playlist"), [&](const cJSON *x) {
            Item it;
            it.id = "sub:playlist:" + js(x, "id");
            it.title = js(x, "name");
            it.type = "Playlist";
            it.folder = true;
            it.sub = js(x, "songCount") + L(" tracks");
            if (!js(x, "coverArt").empty()) it.image = sub_url(a, "getCoverArt", "&size=300&id=" + urlenc(js(x, "coverArt")));
            out.push_back(std::move(it));
        });
    else if (node.rfind("sub:playlist:", 0) == 0)
        sub_each(sub_arr(cJSON_GetObjectItemCaseSensitive(sr, "playlist"), "entry"), [&](const cJSON *x) { sub_song(a, x, out); });
    else if (node.rfind("sub:", 0) != 0)
        sub_song(a, cJSON_GetObjectItemCaseSensitive(sr, "song"), out);
    else // starred2 / searchResult3: artists, albums, songs
    {
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(sr, node == "sub:starred" ? "starred2" : "searchResult3");
        sub_each(sub_arr(g, "artist"), [&](const cJSON *x) { sub_artist(a, x, out); });
        sub_each(sub_arr(g, "album"), [&](const cJSON *x) { sub_album(a, x, out); });
        sub_each(sub_arr(g, "song"), [&](const cJSON *x) { sub_song(a, x, out); });
    }
    cJSON_Delete(root);
    return true;
}

// now playing (submission=false) at the start, a play count (submission=true) at the end
inline void sub_scrobble(const Account &a, const std::string &id, bool submission)
{
    std::string body;
    http_get(sub_url(a, "scrobble", "&id=" + urlenc(id) + (submission ? "&submission=true" : "&submission=false")), body, 64 << 10);
}

// ================================================================== Podcasts (no account)
inline std::string pod_subs_path() { return std::string(dp("/data/ps_play")) + "/podcasts.txt"; }

inline std::vector<std::string> pod_subs() // lines "feed|title|image"
{
    std::vector<std::string> v;
    if (FILE *f = std::fopen(pod_subs_path().c_str(), "rb"))
    {
        char ln[2048];
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (!s.empty() && s[0] != '#') v.push_back(s);
        }
        std::fclose(f);
    }
    return v;
}
inline bool pod_is_sub(const std::string &feed)
{
    for (const std::string &l : pod_subs())
        if (l.rfind(feed + "|", 0) == 0) return true;
    return false;
}
inline void pod_set_sub(const std::string &feed, const std::string &title, const std::string &image, bool on)
{
    std::vector<std::string> v = pod_subs(), keep;
    for (const std::string &l : v)
        if (l.rfind(feed + "|", 0) != 0) keep.push_back(l);
    if (on) keep.insert(keep.begin(), feed + "|" + title + "|" + image);
    if (FILE *f = std::fopen(pod_subs_path().c_str(), "wb"))
    {
        std::fputs("# PS Play podcasts: feed|title|image\n", f);
        for (const std::string &l : keep) std::fprintf(f, "%s\n", l.c_str());
        std::fclose(f);
    }
}

inline std::string xml_unescape(std::string s)
{
    if (s.rfind("<![CDATA[", 0) == 0)
    {
        const std::size_t e = s.rfind("]]>");
        return s.substr(9, e == std::string::npos ? std::string::npos : e - 9);
    }
    static const char *ent[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"}};
    for (auto &e : ent)
        for (std::size_t p = s.find(e[0]); p != std::string::npos; p = s.find(e[0], p + 1))
            s.replace(p, std::strlen(e[0]), e[1]);
    return s;
}
inline std::string strip_tags(const std::string &s)
{
    std::string o;
    bool in = false;
    for (char c : s)
    {
        if (c == '<') in = true;
        else if (c == '>') { in = false; o += ' '; }
        else if (!in) o += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    }
    std::string r;
    for (char c : o)
        if (!(c == ' ' && !r.empty() && r.back() == ' ')) r += c;
    return r;
}
// text of the first <tag>...</tag> inside [from, to)
inline std::string xml_tag(const std::string &x, const char *tag, std::size_t from = 0, std::size_t to = std::string::npos)
{
    const std::string open = std::string("<") + tag;
    std::size_t p = x.find(open, from);
    while (p != std::string::npos && p < to)
    {
        const char nx = p + open.size() < x.size() ? x[p + open.size()] : 0;
        if (nx == '>' || nx == ' ') break; // not a longer tag name with the same prefix
        p = x.find(open, p + 1);
    }
    if (p == std::string::npos || p >= to) return "";
    const std::size_t gt = x.find('>', p);
    if (gt == std::string::npos || x[gt - 1] == '/') return "";
    const std::size_t end = x.find(std::string("</") + tag + ">", gt);
    if (end == std::string::npos || end > to) return "";
    std::string v = x.substr(gt + 1, end - gt - 1);
    while (!v.empty() && (v.front() == ' ' || v.front() == '\n' || v.front() == '\r' || v.front() == '\t')) v.erase(v.begin());
    return xml_unescape(v);
}
inline std::string xml_attr(const std::string &x, const char *tag, const char *attr, std::size_t from = 0,
                            std::size_t to = std::string::npos)
{
    const std::size_t p = x.find(std::string("<") + tag, from);
    if (p == std::string::npos || p >= to) return "";
    const std::size_t gt = x.find('>', p);
    const std::string key = std::string(attr) + "=\"";
    const std::size_t a = x.find(key, p);
    if (a == std::string::npos || a > gt) return "";
    const std::size_t e = x.find('"', a + key.size());
    return xml_unescape(x.substr(a + key.size(), e - a - key.size()));
}

inline void pod_show(const std::string &id, const std::string &title, const std::string &sub, const std::string &image,
                     std::vector<Item> &out)
{
    Item it;
    it.id = id;
    it.title = title;
    it.sub = sub;
    it.image = image;
    it.type = "Podcast";
    it.folder = true;
    out.push_back(std::move(it));
}

inline bool pod_feed(const std::string &feed, std::vector<Item> &out, std::string &err)
{
    std::string x;
    const int st = http_get(feed, x, 24 << 20);
    if (st != 200 || x.empty()) { err = st <= 0 ? "feed not reachable" : "HTTP " + std::to_string(st); return false; }
    const std::size_t first = x.find("<item");
    const std::string ch_title = xml_tag(x, "title", 0, first);
    std::string ch_img = xml_attr(x, "itunes:image", "href", 0, first);
    if (ch_img.empty()) ch_img = xml_tag(x, "url", x.find("<image"), first);
    const std::string ch_desc = strip_tags(xml_tag(x, "description", 0, first));
    // first row: subscribe / unsubscribe (opening it toggles and shows the feed again)
    Item t;
    const bool sub = pod_is_sub(feed);
    t.id = std::string(sub ? "pod:unsub:" : "pod:sub:") + feed + "|" + ch_title + "|" + ch_img;
    t.title = sub ? L("\xE2\x9C\x93 Subscribed (Cross to undo)") : L("+ Subscribe");
    t.sub = ch_title;
    t.image = ch_img;
    t.overview = ch_desc;
    t.folder = true;
    t.type = "Virtual";
    out.push_back(std::move(t));
    int n = 0;
    for (std::size_t p = first; p != std::string::npos && n < 300; p = x.find("<item", p + 5))
    {
        const std::size_t e = x.find("</item>", p);
        if (e == std::string::npos) break;
        Item it;
        it.play = xml_attr(x, "enclosure", "url", p, e);
        if (it.play.empty()) continue;
        it.title = xml_tag(x, "title", p, e);
        it.id = it.play;
        it.type = "Episode";
        std::string date = xml_tag(x, "pubDate", p, e); // "Tue, 14 Oct 2026 06:00:00 GMT" -> "14 Oct 2026"
        if (date.size() > 16 && date[3] == ',') date = date.substr(5, 11);
        std::string dur = xml_tag(x, "itunes:duration", p, e);
        if (!dur.empty() && dur.find(':') == std::string::npos)
        {
            const int s = std::atoi(dur.c_str());
            char b[16];
            std::snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
            dur = b;
        }
        it.sub = date + (dur.empty() ? "" : "  \xC2\xB7  " + dur);
        it.image = xml_attr(x, "itunes:image", "href", p, e);
        if (it.image.empty()) it.image = ch_img;
        std::string d = xml_tag(x, "description", p, e);
        if (d.empty()) d = xml_tag(x, "itunes:summary", p, e);
        it.overview = strip_tags(d).substr(0, 700);
        out.push_back(std::move(it));
        ++n;
    }
    return true;
}

inline void pod_itunes_results(const cJSON *arr, std::vector<Item> &out)
{
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *r = cJSON_GetArrayItem(arr, i);
        const std::string feed = js(r, "feedUrl");
        if (!feed.empty())
            pod_show("pod:feed:" + feed, js(r, "collectionName"), js(r, "artistName"), js(r, "artworkUrl600"), out);
        else if (!js(r, "id").empty()) // charts: no feed url, it is looked up when opened
            pod_show("pod:itunes:" + js(r, "id"), js(r, "name"), js(r, "artistName"), js(r, "artworkUrl100"), out);
    }
}


// ------------------------------------------------------------------ v10.02: Podcast Index (key+secret) and gPodder sync
extern "C" int mbedtls_sha1_ret(const unsigned char *input, size_t ilen, unsigned char output[20]);
inline std::string pod_cfg(const char *name)
{
    std::string v;
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name).c_str(), "rb"))
    {
        char ln[256] = {0};
        if (std::fgets(ln, sizeof ln, f)) v = ln;
        std::fclose(f);
    }
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
    return v;
}
inline void pod_cfg_save(const char *name, const std::string &v)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name).c_str(), "wb")) { std::fprintf(f, "%s\n", v.c_str()); std::fclose(f); }
}
inline bool pi_get(const std::string &path, std::string &body)
{
    const std::string kv = pod_cfg("podcastindex.key");
    const std::size_t c = kv.find(':');
    if (c == std::string::npos) return false;
    const std::string key = kv.substr(0, c), secret = kv.substr(c + 1), date = std::to_string(static_cast<long>(std::time(nullptr)));
    const std::string in = key + secret + date;
    unsigned char d[20];
    mbedtls_sha1_ret(reinterpret_cast<const unsigned char *>(in.data()), in.size(), d);
    char hex[41];
    for (int i = 0; i < 20; ++i) std::snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return api_req("GET", "https://api.podcastindex.org/api/1.0" + path,
                   "User-Agent: PSPlay/10.02\r\nX-Auth-Key: " + key + "\r\nX-Auth-Date: " + date + "\r\nAuthorization: " + hex + "\r\n", "", body, 8 << 20) == 200;
}
inline void pi_feeds(const std::string &body, std::vector<Item> &out)
{
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "feeds");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const std::string url = js(x, "url");
        if (!url.empty()) pod_show("pod:feed:" + url, js(x, "title"), js(x, "author"), js(x, "image").empty() ? js(x, "artwork") : js(x, "image"), out);
    }
    cJSON_Delete(r);
}
// gpodder.net: remote subscriptions merged into the local list, then the whole list sent back
inline std::string gp_sync()
{
    const std::string cred = pod_cfg("gpodder.cfg");
    const std::size_t c = cred.find(':');
    if (c == std::string::npos) return L("gPodder credentials missing");
    const std::string user = cred.substr(0, c), pass = cred.substr(c + 1);
    std::string cred64; // base64 (net_services.hpp's b64 is included later)
    {
        static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const std::string in = user + ":" + pass;
        int val = 0, bits = -6;
        for (unsigned char ch : in) { val = (val << 8) + ch; bits += 8; while (bits >= 0) { cred64 += t[(val >> bits) & 63]; bits -= 6; } }
        if (bits > -6) cred64 += t[((val << 8) >> (bits + 8)) & 63];
        while (cred64.size() % 4) cred64 += '=';
    }
    const std::string auth = "Authorization: Basic " + cred64 + "\r\n";
    std::string body;
    int st = api_req("GET", "https://gpodder.net/subscriptions/" + urlenc(user) + ".json", auth, "", body, 4 << 20);
    if (st == 401) return L("gPodder: credentials rejected");
    if (st != 200) return L("gPodder not reachable (HTTP ") + std::to_string(st) + ")";
    int added = 0;
    cJSON *arr = cJSON_Parse(body.c_str());
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *u = cJSON_GetArrayItem(arr, i);
        if (cJSON_IsString(u) && !pod_is_sub(u->valuestring)) { pod_set_sub(u->valuestring, u->valuestring, "", true); ++added; }
    }
    cJSON_Delete(arr);
    std::string list = "[";
    int n = 0;
    for (const std::string &l : pod_subs())
    {
        std::string feed = l.substr(0, l.find('|')), e;
        for (char ch : feed) { if (ch == '"' || ch == '\\') e += '\\'; e += ch; }
        list += std::string(n++ ? "," : "") + "\"" + e + "\"";
    }
    list += "]";
    st = api_req("PUT", "https://gpodder.net/subscriptions/" + urlenc(user) + "/psplay-ps5.json", auth + "Content-Type: application/json\r\n", list, body);
    return std::to_string(added) + L(" subscriptions imported, ") + std::to_string(n) + " inviate" + (st == 200 ? "" : " (invio: HTTP " + std::to_string(st) + ")");
}

// Nextcloud "GPodder Sync" app: "<cloud url>|<user>|<app password>" in config/gpodder_nc.cfg
inline std::string gpnc_sync()
{
    const std::string v = pod_cfg("gpodder_nc.cfg");
    const std::size_t a = v.find('|'), b = a == std::string::npos ? a : v.find('|', a + 1);
    if (b == std::string::npos) return L("Nextcloud setup missing");
    std::string cloud = v.substr(0, a);
    while (!cloud.empty() && cloud.back() == '/') cloud.pop_back();
    if (cloud.rfind("http", 0) != 0) cloud = "https://" + cloud;
    std::string cred64;
    {
        static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const std::string in = v.substr(a + 1, b - a - 1) + ":" + v.substr(b + 1);
        int val = 0, bits = -6;
        for (unsigned char ch : in) { val = (val << 8) + ch; bits += 8; while (bits >= 0) { cred64 += t[(val >> bits) & 63]; bits -= 6; } }
        if (bits > -6) cred64 += t[((val << 8) >> (bits + 8)) & 63];
        while (cred64.size() % 4) cred64 += '=';
    }
    const std::string auth = "Authorization: Basic " + cred64 + "\r\nOCS-APIRequest: true\r\n";
    std::string body;
    int st = api_req("GET", cloud + "/index.php/apps/gpoddersync/subscriptions?since=0", auth, "", body, 4 << 20);
    if (st == 401) return L("Nextcloud: credentials rejected (use an app password)");
    if (st != 200) return L("Nextcloud GPodder Sync not reachable (HTTP ") + std::to_string(st) + ")";
    int added = 0;
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *add = cJSON_GetObjectItemCaseSensitive(r, "add");
    for (int i = 0; cJSON_IsArray(add) && i < cJSON_GetArraySize(add); ++i)
    {
        const cJSON *u = cJSON_GetArrayItem(add, i);
        if (cJSON_IsString(u) && !pod_is_sub(u->valuestring)) { pod_set_sub(u->valuestring, u->valuestring, "", true); ++added; }
    }
    cJSON_Delete(r);
    std::string list = "{\"add\":[";
    int n = 0;
    for (const std::string &l : pod_subs())
    {
        std::string feed = l.substr(0, l.find('|')), e;
        for (char ch : feed) { if (ch == '"' || ch == '\\') e += '\\'; e += ch; }
        list += std::string(n++ ? "," : "") + "\"" + e + "\"";
    }
    list += "],\"remove\":[]}";
    st = api_req("POST", cloud + "/index.php/apps/gpoddersync/subscription_change/create", auth + "Content-Type: application/json\r\n", list, body);
    return std::to_string(added) + L(" subscriptions imported from Nextcloud, ") + std::to_string(n) + " inviate" + (st == 200 ? "" : " (invio: HTTP " + std::to_string(st) + ")");
}

inline bool pod_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        pod_show("pod:search", L("Search a podcast"), "Apple Podcasts", "", out);
        out.back().type = "Virtual";
        pod_show("pod:subs", L("My subscriptions"), std::to_string(pod_subs().size()) + " podcast", "", out);
        out.back().type = "Virtual";
        { std::string cc = region::country(); for (char &c : cc) c = (char)std::tolower((unsigned char)c); // v10.02: content region
          pod_show("pod:top:" + cc, L("Top charts: your country"), "Apple Podcasts", "", out); }
        out.back().type = "Virtual";
        pod_show("pod:top:us", L("Top charts: USA"), "Apple Podcasts", "", out);
        out.back().type = "Virtual";
        pod_show("pod:pi", "Podcast Index", L("The open podcast catalogue"), "", out);
        out.back().type = "Virtual";
        pod_show("pod:gp", L("Sync with gPodder"), L("The same subscriptions as the phone"), "", out);
        out.back().type = "Virtual";
        return true;
    }
    if (node.rfind("pikey:q:", 0) == 0) { pod_cfg_save("podcastindex.key", node.substr(8)); return pod_list("pod:pi", out, err); }
    if (node.rfind("gpcred:q:", 0) == 0) { pod_cfg_save("gpodder.cfg", node.substr(9)); return pod_list("pod:gp", out, err); }
    if (node == "pod:pi")
    {
        if (pod_cfg("podcastindex.key").find(':') == std::string::npos)
        {
            pod_show("pikey:search", L("Enter the API key and secret"), L("Free at api.podcastindex.org"), "", out);
            out.back().type = "Virtual";
            return true;
        }
        pod_show("pi:search", L("Search"), "", "", out);
        out.back().type = "Virtual";
        pod_show("pod:pi:trend:it", L("Trending in Italian"), "", "", out);
        out.back().type = "Virtual";
        pod_show("pod:pi:trend:en", L("Trending in English"), "", "", out);
        out.back().type = "Virtual";
        return true;
    }
    if (node.rfind("pod:pi:trend:", 0) == 0 || node.rfind("pi:q:", 0) == 0)
    {
        std::string body;
        const bool trend = node.rfind("pod:pi:trend:", 0) == 0;
        if (!pi_get(trend ? "/podcasts/trending?max=60&lang=" + node.substr(13) : "/search/byterm?max=60&q=" + urlenc(node.substr(5)), body))
        { err = L("Podcast Index not reachable or wrong key"); return false; }
        pi_feeds(body, out);
        if (out.empty()) err = L("no podcasts");
        return !out.empty();
    }
    if (node.rfind("gpnccred:q:", 0) == 0) { pod_cfg_save("gpodder_nc.cfg", node.substr(11)); return pod_list("pod:gp", out, err); }
    if (node == "pod:gp" || node == "pod:gp:sync" || node == "pod:gp:nc")
    {
        if (pod_cfg("gpodder_nc.cfg").find('|') != std::string::npos)
        {
            pod_show("pod:gp:nc", L("Sync with Nextcloud"), "App GPodder Sync", "", out);
            out.back().type = "Virtual";
        }
        pod_show("gpnccred:search", L("Nextcloud: sign in"), "", "", out);
        out.back().type = "Virtual";
        if (pod_cfg("gpodder.cfg").find(':') == std::string::npos)
        {
            pod_show("gpcred:search", L("gpodder.net: sign in"), "", "", out);
            out.back().type = "Virtual";
            return true;
        }
        if (node == "pod:gp:sync") { Item m; m.title = gp_sync(); m.folder = true; m.type = "Virtual"; out.push_back(m); }
        if (node == "pod:gp:nc") { Item m; m.title = gpnc_sync(); m.folder = true; m.type = "Virtual"; out.push_back(m); }
        pod_show("pod:gp:sync", L("Sync now"), L("Import and send the subscriptions"), "", out);
        out.back().type = "Virtual";
        pod_show("gpcred:search", L("Change gPodder account"), "", "", out);
        out.back().type = "Virtual";
        return true;
    }
    if (node == "pod:subs")
    {
        for (const std::string &l : pod_subs())
        {
            const std::size_t a = l.find('|'), b = a == std::string::npos ? a : l.find('|', a + 1);
            const std::string feed = l.substr(0, a);
            const std::string title = a == std::string::npos ? feed : l.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
            const std::string img = b == std::string::npos ? "" : l.substr(b + 1);
            pod_show("pod:feed:" + feed, title, "", img, out);
        }
        if (out.empty()) err = L("no subscriptions: open a podcast and choose + Subscribe");
        return !out.empty();
    }
    if (node.rfind("pod:sub:", 0) == 0 || node.rfind("pod:unsub:", 0) == 0) // toggle, then the feed again
    {
        const bool on = node.rfind("pod:sub:", 0) == 0;
        const std::string rest = node.substr(on ? 8 : 10);
        const std::size_t a = rest.find('|'), b = a == std::string::npos ? a : rest.find('|', a + 1);
        const std::string feed = rest.substr(0, a);
        pod_set_sub(feed, a == std::string::npos ? feed : rest.substr(a + 1, b - a - 1), b == std::string::npos ? "" : rest.substr(b + 1), on);
        return pod_feed(feed, out, err);
    }
    if (node.rfind("pod:feed:", 0) == 0)
        return pod_feed(node.substr(9), out, err);
    std::string body;
    if (node.rfind("pod:top:", 0) == 0)
    {
        const int st = api_req("GET", "https://rss.applemarketingtools.com/api/v2/" + node.substr(8) + "/podcasts/top/100/podcasts.json", "", "", body, 4 << 20); // v10.02: HTTPS path (http_get gave -1)
        if (st != 200) { err = "HTTP " + std::to_string(st); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        pod_itunes_results(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "feed"), "results"), out);
        cJSON_Delete(r);
        return true;
    }
    if (node.rfind("pod:itunes:", 0) == 0) // chart entry: look the feed up, then open it
    {
        http_get("https://itunes.apple.com/lookup?id=" + urlenc(node.substr(11)), body, 1 << 20);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "results");
        const std::string feed = cJSON_IsArray(res) && cJSON_GetArraySize(res) > 0 ? js(cJSON_GetArrayItem(res, 0), "feedUrl") : "";
        cJSON_Delete(r);
        if (feed.empty()) { err = L("feed not available"); return false; }
        return pod_feed(feed, out, err);
    }
    if (node.rfind("pod:q:", 0) == 0)
    {
        const int st = http_get("https://itunes.apple.com/search?media=podcast&limit=60&term=" + urlenc(node.substr(6)), body, 4 << 20);
        if (st != 200) { err = "HTTP " + std::to_string(st); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        pod_itunes_results(cJSON_GetObjectItemCaseSensitive(r, "results"), out);
        cJSON_Delete(r);
        if (out.empty()) err = L("no podcasts found");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}

// ================================================================== Audiobookshelf
inline std::string abs_hdr(const Account &a) { return "Content-Type: application/json\r\nAuthorization: Bearer " + a.token + "\r\n"; }

inline bool abs_login(Account &a, std::string &err)
{
    std::string body;
    const std::string pl = "{\"username\":\"" + a.user + "\",\"password\":\"" + a.pass + "\"}";
    const int st = api_req("POST", a.url + "/login", "Content-Type: application/json\r\n", pl, body, 4 << 20);
    if (st != 200) { err = st == 401 ? L("credentials rejected") : st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(r, "user");
    a.token = js(u, "token");
    a.uid = js(u, "id");
    cJSON_Delete(r);
    if (a.token.empty()) { err = "invalid login answer"; return false; }
    return true;
}

inline void abs_book(const Account &a, const cJSON *li, std::vector<Item> &out)
{
    const cJSON *media = cJSON_GetObjectItemCaseSensitive(li, "media");
    const cJSON *md = cJSON_GetObjectItemCaseSensitive(media, "metadata");
    Item it;
    it.id = "abs:item:" + js(li, "id");
    it.title = js(md, "title");
    it.type = js(li, "mediaType") == "podcast" ? "Podcast" : "Book";
    it.folder = true;
    it.sub = js(md, "authorName");
    const std::string nar = js(md, "narratorName");
    if (!nar.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + std::string(L("read by ")) + nar;
    it.year = js(md, "publishedYear");
    it.genres = js(md, "genres");
    it.overview = strip_tags(js(md, "description")).substr(0, 900);
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(media, "duration");
    if (cJSON_IsNumber(d)) it.runtime_s = d->valuedouble;
    it.image = a.url + "/api/items/" + js(li, "id") + "/cover?width=300&token=" + a.token;
    out.push_back(std::move(it));
}

inline bool abs_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    auto get = [&](const std::string &path) {
        const int st = api_req("GET", a.url + path, abs_hdr(a), "", body, 24 << 20);
        if (st != 200) err = st == 401 ? "session expired: sign in again" : st <= 0 ? "server not reachable" : "HTTP " + std::to_string(st);
        return st == 200;
    };
    if (node.empty())
    {
        Item c;
        c.id = "abs:continue"; c.title = L("Continue listening"); c.folder = true; c.type = "Virtual";
        out.push_back(c);
        c.id = "abs:search"; c.title = L("Search"); c.sub = L("Books, authors, podcasts");
        out.push_back(c);
        if (!get("/api/libraries")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *libs = cJSON_GetObjectItemCaseSensitive(r, "libraries");
        for (int i = 0; cJSON_IsArray(libs) && i < cJSON_GetArraySize(libs); ++i)
        {
            const cJSON *l = cJSON_GetArrayItem(libs, i);
            Item it;
            it.id = "abs:lib:" + js(l, "id");
            it.title = js(l, "name");
            it.sub = js(l, "mediaType") == "podcast" ? "Podcast" : L("Audiobooks");
            it.folder = true;
            it.type = "Virtual";
            out.push_back(std::move(it));
        }
        cJSON_Delete(r);
        return true;
    }
    if (node == "abs:continue")
    {
        if (!get("/api/me/items-in-progress")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "libraryItems");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i) abs_book(a, cJSON_GetArrayItem(arr, i), out);
        cJSON_Delete(r);
        if (out.empty()) err = L("nothing in progress");
        return !out.empty();
    }
    if (node.rfind("abs:lib:", 0) == 0)
    {
        if (!get("/api/libraries/" + node.substr(8) + "/items?limit=1000&sort=media.metadata.title")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "results");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i) abs_book(a, cJSON_GetArrayItem(arr, i), out);
        cJSON_Delete(r);
        return true;
    }
    if (node.rfind("abs:item:", 0) == 0)
    {
        const std::string id = node.substr(9);
        if (!get("/api/items/" + id + "?expanded=1")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *media = cJSON_GetObjectItemCaseSensitive(r, "media");
        const std::string cover = a.url + "/api/items/" + id + "/cover?width=300&token=" + a.token;
        // the saved position (seconds from the start of the whole book)
        double cur = 0.0;
        std::string pb;
        if (api_req("GET", a.url + "/api/me/progress/" + id, abs_hdr(a), "", pb, 1 << 20) == 200)
        {
            cJSON *p = cJSON_Parse(pb.c_str());
            const cJSON *ct = cJSON_GetObjectItemCaseSensitive(p, "currentTime");
            if (cJSON_IsNumber(ct)) cur = ct->valuedouble;
            cJSON_Delete(p);
        }
        const cJSON *eps = cJSON_GetObjectItemCaseSensitive(media, "episodes");
        if (cJSON_IsArray(eps)) // podcast library item
        {
            for (int i = 0; i < cJSON_GetArraySize(eps); ++i)
            {
                const cJSON *e = cJSON_GetArrayItem(eps, i);
                const cJSON *af = cJSON_GetObjectItemCaseSensitive(e, "audioFile");
                Item it;
                it.title = js(e, "title");
                it.type = "Episode";
                it.image = cover;
                it.overview = strip_tags(js(e, "description")).substr(0, 700);
                it.id = id + "|0|" + js(e, "id");
                it.play = a.url + "/api/items/" + id + "/file/" + js(af, "ino") + "?token=" + a.token;
                if (!js(af, "ino").empty()) out.push_back(std::move(it));
            }
        }
        else // book: one playable entry per audio file, each knowing where it starts in the whole book
        {
            const cJSON *files = cJSON_GetObjectItemCaseSensitive(media, "audioFiles");
            const std::string title = js(cJSON_GetObjectItemCaseSensitive(media, "metadata"), "title");
            double offset = 0.0;
            const int nf = cJSON_IsArray(files) ? cJSON_GetArraySize(files) : 0;
            for (int i = 0; i < nf; ++i)
            {
                const cJSON *f = cJSON_GetArrayItem(files, i);
                const cJSON *dd = cJSON_GetObjectItemCaseSensitive(f, "duration");
                const double dur = cJSON_IsNumber(dd) ? dd->valuedouble : 0.0;
                Item it;
                it.title = nf == 1 ? title : title + "  \xC2\xB7  " + std::to_string(i + 1) + "/" + std::to_string(nf);
                it.type = "Audio";
                it.image = cover;
                it.runtime_s = dur;
                char ob[32];
                std::snprintf(ob, sizeof ob, "%.0f", offset);
                it.id = id + "|" + ob;
                it.play = a.url + "/api/items/" + id + "/file/" + js(f, "ino") + "?token=" + a.token;
                if (cur > offset + 5.0 && cur < offset + dur - 5.0) // the saved position falls inside this file
                {
                    it.resume_s = cur - offset;
                    char b[24];
                    const int m = static_cast<int>(it.resume_s) / 60;
                    std::snprintf(b, sizeof b, "  \xC2\xB7  \xE2\x96\xB6 %d:%02d", m / 60, m % 60);
                    it.sub = b;
                }
                offset += dur;
                if (!js(f, "ino").empty()) out.push_back(std::move(it));
            }
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no audio files");
        return !out.empty();
    }
    if (node.rfind("abs:q:", 0) == 0) // search every book library
    {
        std::vector<Item> libs;
        if (!abs_list(a, "", libs, err)) return false;
        for (const Item &l : libs)
        {
            if (l.id.rfind("abs:lib:", 0) != 0) continue;
            if (!get("/api/libraries/" + l.id.substr(8) + "/search?limit=40&q=" + urlenc(node.substr(6)))) continue;
            cJSON *r = cJSON_Parse(body.c_str());
            for (const char *k : {"book", "podcast"})
            {
                const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, k);
                for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
                    abs_book(a, cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(arr, i), "libraryItem"), out);
            }
            cJSON_Delete(r);
        }
        if (out.empty()) err = L("no results");
        return !out.empty();
    }
    if (node.rfind("abs:", 0) != 0) // "<itemId>|<offset>" from Recents: open the book
        return abs_list(a, "abs:item:" + node.substr(0, node.find('|')), out, err);
    err = "unknown node";
    return false;
}

// item = "<libraryItemId>|<offset seconds>[|<episodeId>]", pos = seconds inside the file
inline void abs_progress(const Account &a, const std::string &item, double pos, double file_dur)
{
    const std::size_t p1 = item.find('|');
    if (p1 == std::string::npos) return;
    const std::size_t p2 = item.find('|', p1 + 1);
    const std::string id = item.substr(0, p1);
    const double offset = std::atof(item.c_str() + p1 + 1);
    const std::string ep = p2 == std::string::npos ? "" : item.substr(p2 + 1);
    (void)file_dur;
    char pl[96];
    std::snprintf(pl, sizeof pl, "{\"currentTime\":%.1f}", offset + pos);
    std::string body;
    api_req("PATCH", a.url + "/api/me/progress/" + id + (ep.empty() ? "" : "/" + ep), abs_hdr(a), pl, body, 64 << 10);
}

} // namespace ms
} // namespace psplay
