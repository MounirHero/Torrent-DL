// PS Play v10.02 - free audio services on the media-server framework (psplay::ms), no account needed:
//   "radio": Radio Browser (radio-browser.info) - Italy, world top, genres, countries, search
//   "audio": hub - Jamendo (client id of the user's own, free), Audius, Spreaker, RaiPlay Sound,
//            LibriVox (public-domain audiobooks), Internet Archive Live Music (etree concerts)
// Included by media_servers.hpp after music_servers.hpp (it reuses pod_feed for RSS based shows/books).
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/region.hpp"
#include "psplay/scrobblers.hpp"
#include "psplay/app_keys.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{
namespace ms
{

inline Item folder_item(const std::string &id, const std::string &title, const std::string &sub = "",
                        const std::string &image = "", const char *type = "Virtual")
{
    Item it;
    it.id = id;
    it.title = title;
    it.sub = sub;
    it.image = image;
    it.folder = true;
    it.type = type;
    return it;
}

// ================================================================== Radio Browser
static const char *kRadioApi = "https://de1.api.radio-browser.info/json";

inline void radio_stations(const std::string &path, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const int st = http_get(std::string(kRadioApi) + path, body, 8 << 20);
    if (st != 200) { err = st <= 0 ? L("Radio Browser not reachable") : "HTTP " + std::to_string(st); return; }
    cJSON *arr = cJSON_Parse(body.c_str());
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        it.play = js(x, "url_resolved");
        if (it.play.empty()) it.play = js(x, "url");
        if (it.play.empty()) continue;
        it.id = js(x, "stationuuid");
        it.title = js(x, "name");
        it.type = "Radio";
        it.image = js(x, "favicon");
        std::string tags = js(x, "tags");
        if (tags.size() > 60) tags = tags.substr(0, tags.rfind(',', 60));
        const std::string br = js(x, "bitrate");
        it.sub = js(x, "country");
        if (!br.empty() && br != "0") it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + br + " kbps " + js(x, "codec");
        it.genres = tags;
        out.push_back(std::move(it));
    }
    cJSON_Delete(arr);
}

inline bool radio_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    static const char *kOrder = "order=clickcount&reverse=true&hidebroken=true";
    if (node.empty())
    {
        out.push_back(folder_item(std::string("radio:country:") + region::country(), L("Stations in your country"), L("Most played")));
        out.push_back(folder_item("radio:top", L("Most played worldwide")));
        out.push_back(folder_item("radio:trend", "In crescita"));
        out.push_back(folder_item("radio:tags", L("Genres")));
        out.push_back(folder_item("radio:countries", L("Countries")));
        out.push_back(folder_item("radio:search", L("Search a station")));
        out.push_back(folder_item("radio:globe", L("Radio globe"), L("Spin the world and listen")));
        return true;
    }
    if (node == "radio:globe") // v10.02: the stations with a position, for the globe view
    {
        std::string body;
        const int st = http_get(std::string(kRadioApi) + "/stations/search?has_geo_info=true&hidebroken=true&order=clickcount&reverse=true&limit=8000",
                                body, 24 << 20);
        if (st != 200) { err = L("Radio Browser not reachable"); return false; }
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const cJSON *la = cJSON_GetObjectItemCaseSensitive(x, "geo_lat"), *lo = cJSON_GetObjectItemCaseSensitive(x, "geo_long");
            std::string url = js(x, "url_resolved");
            if (url.empty()) url = js(x, "url");
            if (!cJSON_IsNumber(la) || !cJSON_IsNumber(lo) || url.empty()) continue;
            Item it;
            it.type = "GeoStation";
            it.title = js(x, "name");
            it.sub = js(x, "country") + (js(x, "state").empty() ? "" : ", " + js(x, "state"));
            it.genres = js(x, "tags").substr(0, 60);
            it.image = js(x, "favicon");
            it.play = url;
            it.id = js(x, "stationuuid");
            it.lat = la->valuedouble;
            it.lon = lo->valuedouble;
            out.push_back(std::move(it));
        }
        cJSON_Delete(arr);
        if (out.empty()) err = L("no stations with a position");
        return !out.empty();
    }
    if (node.rfind("radio:country:", 0) == 0)
        radio_stations("/stations/bycountrycodeexact/" + urlenc(node.substr(14)) + "?limit=300&" + kOrder, out, err);
    else if (node == "radio:top")
        radio_stations("/stations/topclick/150?hidebroken=true", out, err);
    else if (node == "radio:trend")
        radio_stations("/stations/lastclick/100?hidebroken=true", out, err);
    else if (node.rfind("radio:tag:", 0) == 0)
        radio_stations("/stations/bytagexact/" + urlenc(node.substr(10)) + "?limit=200&" + kOrder, out, err);
    else if (node.rfind("radio:q:", 0) == 0)
        radio_stations("/stations/search?limit=150&" + std::string(kOrder) + "&name=" + urlenc(node.substr(8)), out, err);
    else if (node == "radio:tags" || node == "radio:countries")
    {
        const bool tags = node == "radio:tags";
        std::string body;
        const int st = http_get(std::string(kRadioApi) + (tags ? "/tags?order=stationcount&reverse=true&limit=80&hidebroken=true"
                                                              : "/countries?order=stationcount&reverse=true&hidebroken=true"),
                                body, 4 << 20);
        if (st != 200) { err = "HTTP " + std::to_string(st); return false; }
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && i < 120; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const std::string name = js(x, "name"), n = js(x, "stationcount");
            if (name.empty()) continue;
            out.push_back(folder_item(tags ? "radio:tag:" + name : "radio:country:" + js(x, "iso_3166_1"), name, n + L(" stations")));
        }
        cJSON_Delete(arr);
    }
    else { err = "unknown node"; return false; }
    if (out.empty() && err.empty()) err = L("no stations");
    return !out.empty();
}

// ================================================================== Jamendo (needs a free client id)
inline std::string jam_key()
{
    std::string k;
    if (FILE *f = std::fopen(dp("/data/ps_play/config/jamendo.cfg"), "rb"))
    {
        char ln[128] = {0};
        if (std::fgets(ln, sizeof ln, f)) k = ln;
        std::fclose(f);
    }
    while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
    return k.empty() ? std::string(keys::kJamendoClientId) : k; // v10.02: PS Play's own Jamendo app
}
// v1.005 b39: endless lists (as video_online.hpp's vpage): aud_list sets these for a paged node ("|p=N" = page N)
namespace apage { inline thread_local std::string node; inline thread_local int page = 1; }
inline void apage_more(std::vector<Item> &out, std::size_t added, std::size_t full)
{
    if (apage::node.empty() || added < full) return;
    Item m; m.id = "more:" + apage::node + "|p=" + std::to_string(apage::page + 1); m.title = L("More results"); m.folder = true;
    out.push_back(std::move(m));
}
inline void jam_tracks(const std::string &query, std::vector<Item> &out, std::string &err)
{
    const std::size_t ab_ = out.size();   // v1.005 b39
    std::string body;
    const int st = http_get("https://api.jamendo.com/v3.0/tracks/?format=json&limit=100&audioformat=mp32&imagesize=300&client_id=" +
                                jam_key() + query + (apage::page > 1 ? "&offset=" + std::to_string((apage::page - 1) * 100) : std::string()), body, 8 << 20);
    if (st != 200) { err = "Jamendo HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "results");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        it.id = "jam:" + js(x, "id");
        it.title = js(x, "name");
        it.artist = js(x, "artist_name");
        it.album = js(x, "album_name");
        it.sub = it.artist + (it.album.empty() ? "" : "  \xC2\xB7  " + it.album);
        it.image = js(x, "image");
        it.play = js(x, "audio");
        it.type = "Audio";
        it.runtime_s = std::atof(js(x, "duration").c_str());
        if (!it.play.empty()) out.push_back(std::move(it));
    }
    const std::string msg = js(cJSON_GetObjectItemCaseSensitive(r, "headers"), "error_message");
    cJSON_Delete(r);
    if (out.empty()) err = msg.empty() ? L("no tracks") : "Jamendo: " + msg;
    apage_more(out, out.size() - ab_, 100);
}

// ================================================================== Audius
inline std::string audius_host()
{
    static std::string host;
    if (!host.empty()) return host;
    std::string body;
    if (http_get("https://api.audius.co", body, 1 << 20) == 200)
    {
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(r, "data");
        if (cJSON_IsArray(d) && cJSON_GetArraySize(d) > 0 && cJSON_IsString(cJSON_GetArrayItem(d, 0)))
            host = cJSON_GetArrayItem(d, 0)->valuestring;
        cJSON_Delete(r);
    }
    if (host.empty()) host = "https://discoveryprovider.audius.co";
    return host;
}
inline void audius_tracks(const std::string &path, std::vector<Item> &out, std::string &err)
{
    const std::string host = audius_host();
    std::string body;
    const int st = http_get(host + "/v1" + path + (path.find('?') == std::string::npos ? "?" : "&") + "app_name=psplay", body, 8 << 20);
    if (st != 200) { err = "Audius HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "data");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        const std::string id = js(x, "id");
        it.id = "aud:" + id;
        it.title = js(x, "title");
        it.artist = js(cJSON_GetObjectItemCaseSensitive(x, "user"), "name");
        it.sub = it.artist + "  \xC2\xB7  " + js(x, "genre");
        it.genres = js(x, "mood");
        it.image = js(cJSON_GetObjectItemCaseSensitive(x, "artwork"), "480x480");
        it.runtime_s = std::atof(js(x, "duration").c_str());
        it.play = host + "/v1/tracks/" + id + "/stream?app_name=psplay";
        it.type = "Audio";
        if (!id.empty()) out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no tracks");
}

// ================================================================== Spreaker (search, then the show's RSS feed)
inline void spreaker_search(const std::string &q, std::vector<Item> &out, std::string &err)
{
    const std::size_t ab_ = out.size();   // v1.005 b39
    std::string body;
    const int st = http_get("https://api.spreaker.com/v2/search?type=shows&limit=60&q=" + urlenc(q) + (apage::page > 1 ? "&offset=" + std::to_string((apage::page - 1) * 60) : std::string()), body, 4 << 20);
    if (st != 200) { err = "Spreaker HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "response"), "items");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const std::string id = js(x, "show_id");
        if (!id.empty())
            out.push_back(folder_item("pod:feed:https://www.spreaker.com/show/" + id + "/episodes/feed", js(x, "title"), "Spreaker",
                                      js(x, "image_url"), "Podcast"));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no shows found");
    apage_more(out, out.size() - ab_, 60);
}

// ================================================================== LibriVox (catalog API, episodes from each book's RSS)
inline void librivox_books(const std::string &query, std::vector<Item> &out, std::string &err)
{
    const std::size_t ab_ = out.size();   // v1.005 b39
    std::string body;
    const int st = http_get("https://librivox.org/api/feed/audiobooks/?format=json&extended=1&limit=80" + query + (apage::page > 1 ? "&offset=" + std::to_string((apage::page - 1) * 80) : std::string()), body, 8 << 20);
    if (st != 200) { err = st == 404 ? L("no books found") : "LibriVox HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "books");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *b = cJSON_GetArrayItem(arr, i);
        const std::string rss = js(b, "url_rss");
        if (rss.empty()) continue;
        std::string author;
        const cJSON *au = cJSON_GetObjectItemCaseSensitive(b, "authors");
        if (cJSON_IsArray(au) && cJSON_GetArraySize(au) > 0)
            author = js(cJSON_GetArrayItem(au, 0), "first_name") + " " + js(cJSON_GetArrayItem(au, 0), "last_name");
        Item it = folder_item("pod:feed:" + rss, js(b, "title"), author + "  \xC2\xB7  " + js(b, "language"), "", "Book");
        it.overview = strip_tags(js(b, "description")).substr(0, 700);
        it.year = js(b, "copyright_year");
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    if (out.empty() && err.empty()) err = L("no books found");
    apage_more(out, out.size() - ab_, 80);
}

// ================================================================== Internet Archive Live Music (etree)
inline void ia_search(const std::string &q, std::vector<Item> &out, std::string &err)
{
    const std::size_t ab_ = out.size();   // v1.005 b39
    std::string body;
    const int st = http_get("https://archive.org/advancedsearch.php?q=" + urlenc(q) +
                                "&fl[]=identifier&fl[]=title&fl[]=creator&fl[]=date&sort[]=downloads+desc&rows=120&output=json" +
                                (apage::page > 1 ? "&page=" + std::to_string(apage::page) : std::string()),
                            body, 8 << 20);
    if (st != 200) { err = "Internet Archive HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "response"), "docs");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *d = cJSON_GetArrayItem(arr, i);
        const std::string id = js(d, "identifier");
        std::string date = js(d, "date");
        if (date.size() > 10) date.resize(10);
        if (!id.empty())
            out.push_back(folder_item("ia:item:" + id, js(d, "title"), js(d, "creator") + "  \xC2\xB7  " + date,
                                      "https://archive.org/services/img/" + id, "Album"));
    }
    cJSON_Delete(r);
    if (out.empty()) err = L("no concerts found");
    apage_more(out, out.size() - ab_, 120);
}
inline void ia_item(const std::string &id, std::vector<Item> &out, std::string &err)
{
    std::string body;
    const int st = http_get("https://archive.org/metadata/" + urlenc(id), body, 8 << 20);
    if (st != 200) { err = "HTTP " + std::to_string(st); return; }
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string creator = js(cJSON_GetObjectItemCaseSensitive(r, "metadata"), "creator");
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(r, "files");
    for (int pass = 0; pass < 2 && out.empty(); ++pass) // MP3 first, then Ogg
        for (int i = 0; cJSON_IsArray(files) && i < cJSON_GetArraySize(files); ++i)
        {
            const cJSON *f = cJSON_GetArrayItem(files, i);
            const std::string fmt = js(f, "format"), name = js(f, "name");
            if (pass == 0 ? fmt != "VBR MP3" && fmt != "MP3" && fmt != "128Kbps MP3" : fmt != "Ogg Vorbis") continue;
            Item it;
            it.id = id + "/" + name;
            it.title = js(f, "title").empty() ? name : js(f, "title");
            it.artist = creator;
            it.sub = creator + (js(f, "length").empty() ? "" : "  \xC2\xB7  " + js(f, "length"));
            it.image = "https://archive.org/services/img/" + id;
            it.play = "https://archive.org/download/" + urlenc(id) + "/" + urlenc(name);
            it.type = "Audio";
            out.push_back(std::move(it));
        }
    cJSON_Delete(r);
    if (out.empty()) err = L("no audio files");
}

// ================================================================== hub
inline bool aud_list(const std::string &node_in, std::vector<Item> &out, std::string &err)
{
    // v1.005 b39: "|p=N" (the endless lists' "more:" item) = page N of the same node
    std::string node = node_in;
    apage::page = 1;
    { const std::size_t bar = node.rfind("|p="); if (bar != std::string::npos) { apage::page = std::max(1, std::atoi(node.c_str() + bar + 3)); node.resize(bar); } }
    apage::node.clear();
    for (const char *pfx : {"aud:jam:", "aud:jamtag:", "jam:q:", "spk:q:", "lv:recent", "lv:q:", "lva:q:", "ia:top", "ia:q:"})
        if (node.rfind(pfx, 0) == 0) { apage::node = node; break; }
    if (node.empty())
    {
        out.push_back(folder_item("aud:raisound", "RaiPlay Sound", L("Rai radio live and Rai podcasts")));
        out.push_back(folder_item("aud:jamendo", "Jamendo", L("Free and legal music")));
        out.push_back(folder_item("aud:audius", "Audius", L("Independent music")));
        out.push_back(folder_item("aud:spreaker", "Spreaker", L("Podcasts from creators")));
        out.push_back(folder_item("aud:librivox", "LibriVox", L("Public-domain audiobooks")));
        out.push_back(folder_item("aud:ia", "Internet Archive Live Music", L("Recorded concerts")));
        out.push_back(folder_item("aud:scrobble", L("Scrobbling: Last.fm and ListenBrainz"), L("Record what you listen to")));
        return true;
    }
    // --- v10.02: scrobbling setup (values typed on the keyboard arrive as "<key>:q:<text>")
    if (node == "aud:scrobble" || node.rfind("lfmkey:q:", 0) == 0 || node.rfind("lfmlogin:q:", 0) == 0 ||
        node.rfind("lbkey:q:", 0) == 0 || node.rfind("scr:off:", 0) == 0)
    {
        std::string msg;
        namespace sc = psplay::scrobble;
        if (node.rfind("lfmkey:q:", 0) == 0)
        {
            const std::string v = node.substr(9);
            const std::size_t c = v.find(':');
            if (c == std::string::npos) msg = "Formato: API_KEY:SECRET";
            else { sc::write_cfg(sc::kLfmCfg, {{"api_key", v.substr(0, c)}, {"secret", v.substr(c + 1)}}); msg = L("Last.fm key saved: now sign in"); }
        }
        else if (node.rfind("lfmlogin:q:", 0) == 0)
        {
            const std::string v = node.substr(11);
            const std::size_t c = v.find(':');
            const std::string e = c == std::string::npos ? L("enter the username, then the password") : sc::lfm_login(v.substr(0, c), v.substr(c + 1));
            msg = e.empty() ? L("Last.fm connected") : "Last.fm: " + e;
        }
        else if (node.rfind("lbkey:q:", 0) == 0)
        {
            sc::write_cfg(sc::kLbCfg, {{"token", node.substr(8)}});
            msg = L("ListenBrainz connected");
        }
        else if (node == "scr:off:lfm") { ::unlink(dp(sc::kLfmCfg)); msg = "Last.fm scollegato"; }
        else if (node == "scr:off:lb") { ::unlink(dp(sc::kLbCfg)); msg = L("ListenBrainz disconnected"); }
        if (!msg.empty()) { Item m = folder_item("aud:scrobble", msg); m.type = "Virtual"; out.push_back(m); }
        const std::string lfm_user = sc::read_cfg(sc::kLfmCfg, "user");
        if (sc::lfm_ready())
            out.push_back(folder_item("scr:off:lfm", L("Last.fm: connected as ") + lfm_user, L("Cross to disconnect")));
        else
        {
            out.push_back(folder_item("lfmlogin:search", L("Last.fm: sign in"), L("The password is not saved")));
        }
        if (sc::lb_ready())
            out.push_back(folder_item("scr:off:lb", L("ListenBrainz: connected"), L("Cross to disconnect")));
        else
            out.push_back(folder_item("lbkey:search", L("ListenBrainz: enter the token"), L("From listenbrainz.org/settings")));
        return true;
    }
    // --- RaiPlay Sound: the Rai stations (Radio Browser) and the Rai podcasts (Apple catalog)
    if (node == "aud:raisound")
    {
        out.push_back(folder_item("aud:raisound:live", L("Rai radio live")));
        out.push_back(folder_item("pod:q:RaiPlay Sound", L("Rai podcasts"), L("From the Apple Podcasts catalogue")));
        return true;
    }
    if (node == "aud:raisound:live")
    {
        radio_stations("/stations/search?limit=60&order=clickcount&reverse=true&hidebroken=true&countrycode=IT&name=Rai", out, err);
        return !out.empty();
    }
    // --- Jamendo
    if (node == "aud:jamendo")
    {
        if (jam_key().empty())
        {
            out.push_back(folder_item("jamkey:search", L("Enter the Jamendo client id"),
                                      L("Free at devportal.jamendo.com")));
            return true;
        }
        out.push_back(folder_item("aud:jam:popularity_week", L("Popular this week")));
        out.push_back(folder_item("aud:jam:popularity_month", L("Popular this month")));
        out.push_back(folder_item("aud:jam:releasedate_desc", L("New releases")));
        for (const char *g : {"rock", "pop", "electronic", "jazz", "classical", "hiphop", "ambient", "lounge", "soundtrack"})
            out.push_back(folder_item(std::string("aud:jamtag:") + g, std::string(L("Genre: ")) + g));
        out.push_back(folder_item("jam:search", L("Search")));
        return true;
    }
    if (node.rfind("jamkey:q:", 0) == 0) // the client id typed on the keyboard
    {
        ::mkdir(dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(dp("/data/ps_play/config/jamendo.cfg"), "wb")) { std::fprintf(f, "%s\n", node.substr(9).c_str()); std::fclose(f); }
        return aud_list("aud:jamendo", out, err);
    }
    if (node.rfind("aud:jam:", 0) == 0) { jam_tracks("&order=" + node.substr(8), out, err); return !out.empty(); }
    if (node.rfind("aud:jamtag:", 0) == 0) { jam_tracks("&order=popularity_total&tags=" + node.substr(11), out, err); return !out.empty(); }
    if (node.rfind("jam:q:", 0) == 0) { jam_tracks("&search=" + urlenc(node.substr(6)), out, err); return !out.empty(); }
    // --- Audius
    if (node == "aud:audius")
    {
        out.push_back(folder_item("aud:au:trending", L("Trending")));
        out.push_back(folder_item("aud:au:underground", L("Trending underground")));
        out.push_back(folder_item("au:search", L("Search")));
        return true;
    }
    if (node == "aud:au:trending") { audius_tracks("/tracks/trending", out, err); return !out.empty(); }
    if (node == "aud:au:underground") { audius_tracks("/tracks/trending/underground", out, err); return !out.empty(); }
    if (node.rfind("au:q:", 0) == 0) { audius_tracks("/tracks/search?query=" + urlenc(node.substr(5)), out, err); return !out.empty(); }
    // --- Spreaker
    if (node == "aud:spreaker")
    {
        out.push_back(folder_item("spk:search", L("Search a show")));
        for (const char *q : {L("news"), L("history"), "true crime", L("football"), L("technology"), L("comedy")})
            out.push_back(folder_item(std::string("spk:q:") + q, q));
        return true;
    }
    if (node.rfind("spk:q:", 0) == 0) { spreaker_search(node.substr(6), out, err); return !out.empty(); }
    // --- LibriVox
    if (node == "aud:librivox")
    {
        out.push_back(folder_item("lv:recent", L("Latest releases")));
        out.push_back(folder_item("lv:search", L("Search by title")));
        out.push_back(folder_item("lva:search", L("Search by author")));
        return true;
    }
    if (node == "lv:recent") { librivox_books("", out, err); return !out.empty(); }   // b39: the offset comes from the page
    if (node.rfind("lv:q:", 0) == 0) { librivox_books("&title=%5E" + urlenc(node.substr(5)), out, err); return !out.empty(); }
    if (node.rfind("lva:q:", 0) == 0) { librivox_books("&author=" + urlenc(node.substr(6)), out, err); return !out.empty(); }
    // --- Internet Archive Live Music
    if (node == "aud:ia")
    {
        out.push_back(folder_item("ia:top", L("Most downloaded")));
        out.push_back(folder_item("ia:search", L("Search an artist or a concert")));
        return true;
    }
    if (node == "ia:top") { ia_search("collection:etree", out, err); return !out.empty(); }
    if (node.rfind("ia:q:", 0) == 0)
    {
        const std::string t = node.substr(5);
        ia_search("collection:etree AND (creator:(" + t + ") OR title:(" + t + "))", out, err);
        return !out.empty();
    }
    if (node.rfind("ia:item:", 0) == 0) { ia_item(node.substr(8), out, err); return !out.empty(); }
    // --- podcasts / RSS shows opened from here (Spreaker, LibriVox, Rai podcasts)
    if (node.rfind("pod:", 0) == 0)
        return pod_list(node, out, err);
    err = "unknown node";
    return false;
}

} // namespace ms
} // namespace psplay
