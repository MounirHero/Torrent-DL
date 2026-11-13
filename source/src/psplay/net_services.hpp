// PS Play v10.02 - home-network services on the media-server framework (psplay::ms):
//   "webdav":       WebDAV / Nextcloud / ownCloud / NAS - folders and playable media (PROPFIND, Basic auth)
//   "qbit":         qBittorrent Web UI - torrents, progress, pause / resume / delete, add a magnet
//   "transmission": Transmission RPC - same features
//   "sonarr" / "radarr": calendar, queue, library, search and add (API key in the password field)
//   "prowlarr" / "jackett": torrent search on the user's indexers; results are magnets (debrid -> play, else download)
// Actions are folder nodes ("<x>:act:...") that the worker runs before listing the same view again.
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{

// ------------------------------------------------------------------ helpers
// plain-HTTP request that also returns the response headers (cookies, session ids) and decodes chunked bodies;
// HTTPS goes through api_req (no headers back)
inline int http_req_h(const char *method, const std::string &url, const std::string &headers, const std::string &payload,
                      std::string &body, std::string &resp_headers, int max_bytes = 8 << 20)
{
    body.clear();
    resp_headers.clear();
    const Url u = split_url(url);
    if (!u.ok) return -1;
    if (u.https) return api_req(method, url, headers, payload, body, max_bytes);
    const int fd = tcp_connect(u.host, u.port, 6);
    if (fd < 0) return -1;
    std::string hdrs = headers;
    if (!hdrs.empty() && hdrs.compare(hdrs.size() < 2 ? 0 : hdrs.size() - 2, 2, "\r\n") != 0) hdrs += "\r\n";
    const std::string req = std::string(method) + " " + u.path + " HTTP/1.1\r\nHost: " + u.host + ":" + std::to_string(u.port) +
                            "\r\nUser-Agent: PSPlay/10.02\r\n" + hdrs + "Content-Length: " + std::to_string(payload.size()) +
                            "\r\nConnection: close\r\n\r\n" + payload;
    if (!send_all(fd, req.data(), req.size())) { ::close(fd); return -1; }
    std::string raw;
    char buf[8192];
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);
    int status = -1;
    std::sscanf(raw.c_str(), "HTTP/%*d.%*d %d", &status);
    const std::size_t he = raw.find("\r\n\r\n");
    if (he == std::string::npos) return -1;
    resp_headers = raw.substr(0, he);
    std::string b = raw.substr(he + 4);
    std::string low = resp_headers;
    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.find("transfer-encoding: chunked") != std::string::npos)
    {
        std::size_t p = 0;
        while (p < b.size())
        {
            const std::size_t le = b.find("\r\n", p);
            if (le == std::string::npos) break;
            const long n = std::strtol(b.c_str() + p, nullptr, 16);
            if (n <= 0) break;
            body.append(b, le + 2, static_cast<std::size_t>(n));
            p = le + 2 + static_cast<std::size_t>(n) + 2;
        }
    }
    else
        body = b;
    return status;
}
inline std::string header_value(const std::string &headers, const char *name)
{
    std::string low = headers;
    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string key = "\n" + std::string(name) + ":";
    for (char &c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::size_t p = low.find(key);
    if (p == std::string::npos) return "";
    std::size_t s = p + key.size();
    while (s < headers.size() && headers[s] == ' ') ++s;
    const std::size_t e = headers.find("\r\n", s);
    return headers.substr(s, e == std::string::npos ? std::string::npos : e - s);
}
inline std::string human_size(double b)
{
    char o[32];
    if (b >= 1e9) std::snprintf(o, sizeof o, "%.1f GB", b / 1e9);
    else if (b >= 1e6) std::snprintf(o, sizeof o, "%.0f MB", b / 1e6);
    else std::snprintf(o, sizeof o, "%.0f KB", b / 1e3);
    return o;
}
inline Item act_item(const std::string &id, const std::string &title, const std::string &sub = "")
{
    Item it;
    it.id = id;
    it.title = title;
    it.sub = sub;
    it.folder = true;
    it.type = "Virtual";
    return it;
}
inline bool is_media_name(const std::string &n)
{
    std::string l;
    for (char c : n) l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *e : {".mkv", ".mp4", ".avi", ".m4v", ".mov", ".ts", ".webm", ".wmv", ".mpg", ".mp3", ".flac", ".m4a",
                          ".aac", ".ogg", ".opus", ".wav", ".m3u8", ".jpg", ".jpeg", ".png"})
    {
        const std::size_t k = std::strlen(e);
        if (l.size() > k && l.compare(l.size() - k, k, e) == 0) return true;
    }
    return false;
}

// ================================================================== WebDAV
// a.url = the WebDAV root (e.g. https://cloud/remote.php/dav/files/USER), a.user / a.pass = credentials
inline std::string dav_auth(const Account &a) { return a.user.empty() ? "" : "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n"; }
inline std::string dav_origin(const std::string &url)
{
    const std::size_t s = url.find("://");
    const std::size_t e = s == std::string::npos ? std::string::npos : url.find('/', s + 3);
    return e == std::string::npos ? url : url.substr(0, e);
}
inline std::string url_decode(const std::string &s)
{
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i)
        if (s[i] == '%' && i + 2 < s.size()) { o += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
        else o += s[i];
    return o;
}
inline bool dav_propfind(const Account &a, const std::string &url, int depth, std::string &body, std::string &err)
{
    std::string rh;
    const std::string pl = "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:resourcetype/><d:getcontentlength/>"
                           "<d:getcontenttype/><d:getlastmodified/></d:prop></d:propfind>";
    const int st = http_req_h("PROPFIND", url, dav_auth(a) + "Depth: " + std::to_string(depth) + "\r\nContent-Type: application/xml\r\n", pl, body, rh, 16 << 20);
    if (st == 207) return true;
    err = st == 401 ? L("credentials rejected") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
    return false;
}
inline bool dav_login(Account &a, std::string &err)
{
    std::string body;
    if (!dav_propfind(a, a.url + "/", 0, body, err)) return false;
    a.token = "-";
    return true;
}
// the XML tags may come with any namespace prefix (d:, D:, lp1:...): strip them before reading
inline std::string dav_strip_ns(const std::string &x)
{
    std::string o;
    o.reserve(x.size());
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        o += x[i];
        if (x[i] == '<')
        {
            std::size_t j = i + 1;
            if (j < x.size() && x[j] == '/') { o += '/'; ++j; }
            const std::size_t colon = x.find(':', j), sp = x.find_first_of(" >/", j);
            i = (colon != std::string::npos && colon < sp) ? colon : j - 1;
        }
    }
    return o;
}
inline bool dav_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const std::string origin = dav_origin(a.url);
    const std::string url = node.rfind("dav:", 0) == 0 ? origin + node.substr(4) : a.url + "/";
    std::string body;
    if (!dav_propfind(a, url, 1, body, err)) return false;
    const std::string x = dav_strip_ns(body);
    const std::string self = url.substr(origin.size());
    const std::string cred = a.user.empty() ? "" : urlenc(a.user) + ":" + urlenc(a.pass) + "@";
    std::vector<Item> dirs, files;
    for (std::size_t p = x.find("<response"); p != std::string::npos; p = x.find("<response", p + 9))
    {
        const std::size_t e = x.find("</response>", p);
        if (e == std::string::npos) break;
        std::string href = xml_tag(x, "href", p, e);
        if (href.rfind("http", 0) == 0) href = href.substr(dav_origin(href).size());
        std::string a1 = href, a2 = self;
        while (!a1.empty() && a1.back() == '/') a1.pop_back();
        while (!a2.empty() && a2.back() == '/') a2.pop_back();
        if (a1 == a2) continue; // the folder itself
        const bool dir = x.find("<collection", p) < e;
        std::string name = url_decode(a1.substr(a1.find_last_of('/') + 1));
        Item it;
        it.title = name;
        if (dir)
        {
            it.id = "dav:" + href;
            it.folder = true;
            it.type = "Folder";
            dirs.push_back(std::move(it));
        }
        else
        {
            const double sz = std::atof(xml_tag(x, "getcontentlength", p, e).c_str());
            it.sub = human_size(sz);
            std::string mod = xml_tag(x, "getlastmodified", p, e);
            if (mod.size() > 16) it.sub += "  \xC2\xB7  " + mod.substr(5, 11);
            const std::string ct = xml_tag(x, "getcontenttype", p, e);
            it.type = ct.rfind("audio", 0) == 0 ? "Audio" : ct.rfind("image", 0) == 0 ? "Photo" : "Video";
            if (!is_media_name(name)) continue;
            const std::size_t sch = origin.find("://");
            it.play = origin.substr(0, sch + 3) + cred + origin.substr(sch + 3) + href; // Basic auth in the URL for the player
            it.id = "dav:" + href;
            if (it.type == "Audio") it.artist.clear();
            files.push_back(std::move(it));
        }
    }
    for (auto &d : dirs) out.push_back(std::move(d));
    for (auto &f : files) out.push_back(std::move(f));
    if (out.empty()) err = L("no media files in this folder");
    return !out.empty();
}

// ================================================================== qBittorrent (Web API v2)
inline std::string qb_cookie(const Account &a) { return a.token == "-" ? "" : "Cookie: " + a.token + "\r\nReferer: " + a.url + "\r\n"; }
inline bool qb_login(Account &a, std::string &err)
{
    std::string body, rh;
    const int st = http_req_h("POST", a.url + "/api/v2/auth/login", "Content-Type: application/x-www-form-urlencoded\r\nReferer: " + a.url + "\r\n",
                              "username=" + urlenc(a.user) + "&password=" + urlenc(a.pass), body, rh);
    if (st <= 0) { err = L("server not reachable"); return false; }
    if (body.find("Ok") == std::string::npos) { err = st == 403 ? L("IP banned after too many attempts") : L("credentials rejected"); return false; }
    const std::string sc = header_value(rh, "Set-Cookie");
    a.token = sc.empty() ? "-" : sc.substr(0, sc.find(';')); // no cookie: the client is whitelisted (no auth)
    return true;
}
inline int qb_call(const Account &a, const char *method, const std::string &path, const std::string &form, std::string &body)
{
    std::string rh;
    return http_req_h(method, a.url + path, qb_cookie(a) + (form.empty() ? "" : "Content-Type: application/x-www-form-urlencoded\r\n"), form, body, rh);
}
inline std::string tor_state_it(const std::string &s)
{
    if (s == "downloading" || s == "forcedDL" || s == "metaDL") return "in download";
    if (s == "uploading" || s == "forcedUP" || s == "stalledUP") return "completato, in seed";
    if (s == "pausedDL" || s == "stoppedDL") return L("paused");
    if (s == "pausedUP" || s == "stoppedUP") return "completato";
    if (s == "stalledDL") return L("waiting for peers");
    if (s == "queuedDL" || s == "queuedUP") return "in coda";
    if (s == "checkingDL" || s == "checkingUP" || s == "checkingResumeData") return "verifica";
    if (s == "error" || s == "missingFiles") return "errore";
    return s;
}
inline std::string pct_line(double progress, double dl_speed, double size)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.1f%%  \xC2\xB7  %s", progress * 100.0, human_size(size).c_str());
    std::string s = b;
    if (dl_speed > 1000) s += "  \xC2\xB7  " + human_size(dl_speed) + "/s";
    return s;
}
inline bool qb_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    std::string view = node;
    if (node.rfind("qbadd:q:", 0) == 0)
    {
        const int st = qb_call(a, "POST", "/api/v2/torrents/add", "urls=" + urlenc(node.substr(8)), body);
        out.push_back(act_item("", st == 200 ? L("Torrent added") : L("Could not add it (HTTP ") + std::to_string(st) + ")"));
        view = "";
    }
    else if (node.rfind("qb:act:", 0) == 0) // qb:act:<pause|resume|delete>:<hash>
    {
        const std::string rest = node.substr(7);
        const std::size_t c = rest.find(':');
        const std::string act = rest.substr(0, c), hash = rest.substr(c + 1);
        int st;
        if (act == "delete")
            st = qb_call(a, "POST", "/api/v2/torrents/delete", "hashes=" + hash + "&deleteFiles=false", body);
        else // qBittorrent 5 renamed pause/resume to stop/start: try both
        {
            st = qb_call(a, "POST", std::string("/api/v2/torrents/") + (act == "pause" ? "stop" : "start"), "hashes=" + hash, body);
            if (st == 404) st = qb_call(a, "POST", "/api/v2/torrents/" + act, "hashes=" + hash, body);
        }
        out.push_back(act_item("", st == 200 ? L("Done") : L("Command failed (HTTP ") + std::to_string(st) + ")"));
        view = act == "delete" ? "" : "qb:t:" + hash;
    }
    if (view.empty())
    {
        if (qb_call(a, "GET", "/api/v2/torrents/info?sort=added_on&reverse=true", "", body) != 200) { err = L("session expired: sign in again"); return false; }
        out.push_back(act_item("qbadd:search", L("+ Add a magnet or a .torrent link")));
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *t = cJSON_GetArrayItem(arr, i);
            Item it = act_item("qb:t:" + js(t, "hash"), js(t, "name"));
            const cJSON *pr = cJSON_GetObjectItemCaseSensitive(t, "progress"), *sp = cJSON_GetObjectItemCaseSensitive(t, "dlspeed"),
                        *sz = cJSON_GetObjectItemCaseSensitive(t, "size");
            it.sub = tor_state_it(js(t, "state")) + "  \xC2\xB7  " +
                     pct_line(cJSON_IsNumber(pr) ? pr->valuedouble : 0, cJSON_IsNumber(sp) ? sp->valuedouble : 0, cJSON_IsNumber(sz) ? sz->valuedouble : 0);
            it.type = "Torrent";
            out.push_back(std::move(it));
        }
        cJSON_Delete(arr);
        return true;
    }
    if (view.rfind("qb:t:", 0) == 0)
    {
        const std::string hash = view.substr(5);
        out.push_back(act_item("qb:act:pause:" + hash, L("Pause")));
        out.push_back(act_item("qb:act:resume:" + hash, L("Resume")));
        out.push_back(act_item("qb:act:delete:" + hash, L("Remove the torrent (the files stay)")));
        if (qb_call(a, "GET", "/api/v2/torrents/files?hash=" + hash, "", body) == 200)
        {
            cJSON *arr = cJSON_Parse(body.c_str());
            for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && i < 300; ++i)
            {
                const cJSON *f = cJSON_GetArrayItem(arr, i);
                const cJSON *pr = cJSON_GetObjectItemCaseSensitive(f, "progress"), *sz = cJSON_GetObjectItemCaseSensitive(f, "size");
                Item it = act_item("", js(f, "name"), pct_line(cJSON_IsNumber(pr) ? pr->valuedouble : 0, 0, cJSON_IsNumber(sz) ? sz->valuedouble : 0));
                it.type = "File";
                out.push_back(std::move(it));
            }
            cJSON_Delete(arr);
        }
        return true;
    }
    err = "unknown node";
    return false;
}

// ================================================================== Transmission RPC
inline int tr_rpc(Account &a, const std::string &json, std::string &body)
{
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::string rh;
        std::string h = "Content-Type: application/json\r\n";
        if (!a.user.empty()) h += "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n";
        if (!a.token.empty() && a.token != "-") h += "X-Transmission-Session-Id: " + a.token + "\r\n";
        const int st = http_req_h("POST", a.url + "/transmission/rpc", h, json, body, rh);
        if (st == 409) { a.token = header_value(rh, "X-Transmission-Session-Id"); continue; } // new session id, then again
        return st;
    }
    return 409;
}
inline bool tr_login(Account &a, std::string &err)
{
    std::string body;
    a.token.clear();
    const int st = tr_rpc(a, "{\"method\":\"session-get\"}", body);
    if (st != 200) { err = st == 401 ? L("credentials rejected") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    if (a.token.empty()) a.token = "-";
    return true;
}
inline bool tr_list(const Account &acct, const std::string &node, std::vector<Item> &out, std::string &err)
{
    Account a = acct; // the session id may change
    std::string body;
    std::string view = node;
    if (node.rfind("tradd:q:", 0) == 0)
    {
        std::string m = node.substr(8);
        std::string esc;
        for (char c : m) { if (c == '"' || c == '\\') esc += '\\'; esc += c; }
        const int st = tr_rpc(a, "{\"method\":\"torrent-add\",\"arguments\":{\"filename\":\"" + esc + "\"}}", body);
        out.push_back(act_item("", st == 200 && body.find("success") != std::string::npos ? L("Torrent added") : L("Could not add it")));
        view = "";
    }
    else if (node.rfind("tr:act:", 0) == 0) // tr:act:<start|stop|remove>:<id>
    {
        const std::string rest = node.substr(7);
        const std::size_t c = rest.find(':');
        const std::string act = rest.substr(0, c), id = rest.substr(c + 1);
        const std::string method = act == "start" ? "torrent-start" : act == "stop" ? "torrent-stop" : "torrent-remove";
        tr_rpc(a, "{\"method\":\"" + method + "\",\"arguments\":{\"ids\":[" + id + "]}}", body);
        out.push_back(act_item("", L("Done")));
        view = act == "remove" ? "" : "tr:t:" + id;
    }
    if (tr_rpc(a, "{\"method\":\"torrent-get\",\"arguments\":{\"fields\":[\"id\",\"name\",\"percentDone\",\"status\",\"rateDownload\","
                  "\"totalSize\",\"files\",\"fileStats\",\"errorString\"]}}", body) != 200)
    { err = L("server not reachable"); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "arguments"), "torrents");
    static const char *kSt[] = {L("paused"), L("check queued"), "verifica", "in coda", "in download", L("seed queued"), "in seed"};
    if (view.empty())
        out.push_back(act_item("tradd:search", L("+ Add a magnet or a .torrent link")));
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *t = cJSON_GetArrayItem(arr, i);
        const std::string id = js(t, "id");
        const int st = std::atoi(js(t, "status").c_str());
        const cJSON *pd = cJSON_GetObjectItemCaseSensitive(t, "percentDone"), *rd = cJSON_GetObjectItemCaseSensitive(t, "rateDownload"),
                    *ts = cJSON_GetObjectItemCaseSensitive(t, "totalSize");
        const std::string line = std::string(st >= 0 && st <= 6 ? kSt[st] : "?") + "  \xC2\xB7  " +
                                 pct_line(cJSON_IsNumber(pd) ? pd->valuedouble : 0, cJSON_IsNumber(rd) ? rd->valuedouble : 0, cJSON_IsNumber(ts) ? ts->valuedouble : 0);
        if (view.empty())
        {
            Item it = act_item("tr:t:" + id, js(t, "name"), line);
            it.type = "Torrent";
            out.push_back(std::move(it));
        }
        else if (view == "tr:t:" + id)
        {
            out.push_back(act_item("", js(t, "name"), line));
            out.push_back(act_item("tr:act:start:" + id, L("Start")));
            out.push_back(act_item("tr:act:stop:" + id, L("Pause")));
            out.push_back(act_item("tr:act:remove:" + id, L("Remove the torrent (the files stay)")));
            const cJSON *files = cJSON_GetObjectItemCaseSensitive(t, "files");
            for (int k = 0; cJSON_IsArray(files) && k < cJSON_GetArraySize(files) && k < 300; ++k)
            {
                const cJSON *f = cJSON_GetArrayItem(files, k);
                const cJSON *len = cJSON_GetObjectItemCaseSensitive(f, "length"), *got = cJSON_GetObjectItemCaseSensitive(f, "bytesCompleted");
                const double l = cJSON_IsNumber(len) ? len->valuedouble : 0, g = cJSON_IsNumber(got) ? got->valuedouble : 0;
                out.push_back(act_item("", js(f, "name"), pct_line(l > 0 ? g / l : 0, 0, l)));
            }
        }
    }
    cJSON_Delete(r);
    return true;
}

// ================================================================== Sonarr / Radarr (API v3)
inline std::string arr_hdr(const Account &a) { return "X-Api-Key: " + a.pass + "\r\nContent-Type: application/json\r\n"; }
inline bool arr_login(Account &a, std::string &err)
{
    std::string body;
    const int st = api_req("GET", a.url + "/api/v3/system/status", arr_hdr(a), "", body);
    if (st != 200) { err = st == 401 ? L("API key rejected (it goes in the Password field)") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    a.token = "-";
    return true;
}
inline std::string arr_poster(const cJSON *x)
{
    const cJSON *imgs = cJSON_GetObjectItemCaseSensitive(x, "images");
    for (int i = 0; cJSON_IsArray(imgs) && i < cJSON_GetArraySize(imgs); ++i)
    {
        const cJSON *im = cJSON_GetArrayItem(imgs, i);
        if (js(im, "coverType") == "poster") return js(im, "remoteUrl");
    }
    return "";
}
inline void arr_media(const cJSON *x, bool sonarr, std::vector<Item> &out, const std::string &id_prefix)
{
    Item it;
    it.title = js(x, "title");
    it.year = js(x, "year");
    it.overview = js(x, "overview");
    it.image = arr_poster(x);
    it.type = sonarr ? "Series" : "Movie";
    it.folder = true;
    std::string st = sonarr ? js(x, "status") : (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "hasFile")) ? "scaricato" : "mancante");
    if (sonarr)
    {
        const cJSON *stats = cJSON_GetObjectItemCaseSensitive(x, "statistics");
        if (stats) st += "  \xC2\xB7  " + js(stats, "episodeFileCount") + "/" + js(stats, "episodeCount") + " episodi";
    }
    it.sub = it.year + (st.empty() ? "" : "  \xC2\xB7  " + st);
    it.id = id_prefix + js(x, sonarr ? "tvdbId" : "tmdbId");
    out.push_back(std::move(it));
}
inline bool arr_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const bool sonarr = a.kind == "sonarr";
    std::string body;
    auto get = [&](const std::string &p) {
        const int st = api_req("GET", a.url + p, arr_hdr(a), "", body, 32 << 20);
        if (st != 200) err = st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st);
        return st == 200;
    };
    if (node.empty())
    {
        out.push_back(act_item("arr:calendar", L("Coming up"), L("The next 3 weeks")));
        out.push_back(act_item("arr:queue", L("Download queue")));
        out.push_back(act_item("arr:library", sonarr ? L("Your series") : L("Your movies")));
        out.push_back(act_item("arr:search", sonarr ? L("Search and add a series") : L("Search and add a movie")));
        return true;
    }
    if (node == "arr:calendar")
    {
        char a0[16], a1[16];
        const std::time_t now = std::time(nullptr), end = now + 21 * 86400;
        std::strftime(a0, sizeof a0, "%Y-%m-%d", std::gmtime(&now));
        std::strftime(a1, sizeof a1, "%Y-%m-%d", std::gmtime(&end));
        if (!get(std::string("/api/v3/calendar?start=") + a0 + "&end=" + a1 + (sonarr ? "&includeSeries=true" : ""))) return false;
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            Item it;
            it.type = "Virtual";
            it.folder = true;
            if (sonarr)
            {
                const cJSON *s = cJSON_GetObjectItemCaseSensitive(x, "series");
                it.title = js(s, "title") + "  S" + js(x, "seasonNumber") + "E" + js(x, "episodeNumber");
                it.sub = js(x, "airDate") + "  \xC2\xB7  " + js(x, "title");
                it.image = arr_poster(s);
                it.overview = js(x, "overview");
            }
            else
            {
                it.title = js(x, "title");
                std::string d = js(x, "digitalRelease");
                if (d.empty()) d = js(x, "inCinemas");
                it.sub = d.substr(0, 10);
                it.image = arr_poster(x);
                it.overview = js(x, "overview");
            }
            out.push_back(std::move(it));
        }
        cJSON_Delete(arr);
        if (out.empty()) err = L("nothing coming up");
        return !out.empty();
    }
    if (node == "arr:queue")
    {
        if (!get("/api/v3/queue?pageSize=100")) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "records");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, "size"), *left = cJSON_GetObjectItemCaseSensitive(x, "sizeleft");
            const double s = cJSON_IsNumber(sz) ? sz->valuedouble : 0, l = cJSON_IsNumber(left) ? left->valuedouble : 0;
            out.push_back(act_item("", js(x, "title"), js(x, "status") + "  \xC2\xB7  " + pct_line(s > 0 ? (s - l) / s : 0, 0, s)));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("queue empty");
        return !out.empty();
    }
    if (node == "arr:library")
    {
        if (!get(sonarr ? "/api/v3/series" : "/api/v3/movie")) return false;
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i) arr_media(cJSON_GetArrayItem(arr, i), sonarr, out, "arr:info:");
        cJSON_Delete(arr);
        return true;
    }
    if (node.rfind("arr:q:", 0) == 0)
    {
        if (!get(std::string(sonarr ? "/api/v3/series/lookup?term=" : "/api/v3/movie/lookup?term=") + urlenc(node.substr(6)))) return false;
        cJSON *arr = cJSON_Parse(body.c_str());
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && i < 40; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const bool have = !js(x, "id").empty() && js(x, "id") != "0";
            arr_media(x, sonarr, out, have ? "arr:info:" : "arr:add:");
            if (!have) out.back().sub += L("  \xC2\xB7  Cross to add");
        }
        cJSON_Delete(arr);
        if (out.empty()) err = L("no results");
        return !out.empty();
    }
    if (node.rfind("arr:add:", 0) == 0) // look the title up again by id, then add it with the first profile and root folder
    {
        const std::string id = node.substr(8);
        if (!get(std::string(sonarr ? "/api/v3/series/lookup?term=tvdb:" : "/api/v3/movie/lookup?term=tmdb:") + id)) return false;
        cJSON *arr = cJSON_Parse(body.c_str());
        cJSON *x = cJSON_IsArray(arr) && cJSON_GetArraySize(arr) > 0 ? cJSON_DetachItemFromArray(arr, 0) : nullptr;
        cJSON_Delete(arr);
        if (!x) { err = L("title not found"); return false; }
        std::string prof, root;
        if (get("/api/v3/qualityprofile")) { cJSON *p = cJSON_Parse(body.c_str()); if (cJSON_IsArray(p) && cJSON_GetArraySize(p) > 0) prof = js(cJSON_GetArrayItem(p, 0), "id"); cJSON_Delete(p); }
        if (get("/api/v3/rootfolder")) { cJSON *p = cJSON_Parse(body.c_str()); if (cJSON_IsArray(p) && cJSON_GetArraySize(p) > 0) root = js(cJSON_GetArrayItem(p, 0), "path"); cJSON_Delete(p); }
        if (prof.empty() || root.empty()) { cJSON_Delete(x); err = L("set up at least one quality profile and one root folder"); return false; }
        cJSON_AddNumberToObject(x, "qualityProfileId", std::atoi(prof.c_str()));
        cJSON_AddStringToObject(x, "rootFolderPath", root.c_str());
        cJSON_DeleteItemFromObjectCaseSensitive(x, "monitored");
        cJSON_AddBoolToObject(x, "monitored", 1);
        cJSON *opt = cJSON_CreateObject();
        cJSON_AddBoolToObject(opt, sonarr ? "searchForMissingEpisodes" : "searchForMovie", 1);
        cJSON_AddItemToObject(x, "addOptions", opt);
        if (sonarr) cJSON_AddNumberToObject(x, "languageProfileId", 1);
        char *pl = cJSON_PrintUnformatted(x);
        const std::string title = js(x, "title");
        cJSON_Delete(x);
        const int st = api_req("POST", a.url + (sonarr ? "/api/v3/series" : "/api/v3/movie"), arr_hdr(a), pl ? pl : "{}", body);
        std::free(pl);
        out.push_back(act_item("arr:library", st == 201 || st == 200 ? "Aggiunto: " + title + L(" (search started)")
                                                                      : L("Not added (HTTP ") + std::to_string(st) + ")"));
        return true;
    }
    if (node.rfind("arr:info:", 0) == 0)
    {
        out.push_back(act_item("arr:library", L("Already in the library")));
        return true;
    }
    err = "unknown node";
    return false;
}

// ================================================================== Prowlarr / Jackett
inline bool idx_login(Account &a, std::string &err)
{
    std::string body;
    const bool jackett = a.kind == "jackett";
    const int st = jackett ? api_req("GET", a.url + "/api/v2.0/indexers?configured=true&apikey=" + urlenc(a.pass), "", "", body)
                           : api_req("GET", a.url + "/api/v1/system/status", "X-Api-Key: " + a.pass + "\r\n", "", body);
    if (st != 200) { err = st == 401 ? L("API key rejected (it goes in the Password field)") : st <= 0 ? L("server not reachable") : "HTTP " + std::to_string(st); return false; }
    a.token = "-";
    return true;
}
inline bool idx_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const bool jackett = a.kind == "jackett";
    if (node.empty())
    {
        out.push_back(act_item("idx:search", L("Search a torrent"), L("On all your indexers")));
        for (const char *q : {"2160p", "1080p ITA", "MULTi"})
            out.push_back(act_item(std::string("idx:q:") + q, std::string(L("Latest: ")) + q));
        return true;
    }
    if (node.rfind("idx:q:", 0) != 0) { err = "unknown node"; return false; }
    std::string body;
    const std::string q = urlenc(node.substr(6));
    const int st = jackett ? api_req("GET", a.url + "/api/v2.0/indexers/all/results?apikey=" + urlenc(a.pass) + "&Query=" + q, "", "", body, 32 << 20)
                           : api_req("GET", a.url + "/api/v1/search?type=search&limit=200&query=" + q, "X-Api-Key: " + a.pass + "\r\n", "", body, 32 << 20);
    if (st != 200) { err = "ricerca HTTP " + std::to_string(st); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = jackett ? cJSON_GetObjectItemCaseSensitive(r, "Results") : r;
    struct Res { Item it; double seeds; };
    std::vector<Res> res;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        std::string magnet = js(x, jackett ? "MagnetUri" : "magnetUrl");
        const std::string hash = js(x, jackett ? "InfoHash" : "infoHash");
        if (magnet.rfind("magnet:", 0) != 0 && !hash.empty()) magnet = "magnet:?xt=urn:btih:" + hash;
        if (magnet.rfind("magnet:", 0) != 0) continue; // only results with a magnet / hash (debrid or download)
        Item it;
        it.title = js(x, jackett ? "Title" : "title");
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, jackett ? "Size" : "size");
        const cJSON *se = cJSON_GetObjectItemCaseSensitive(x, jackett ? "Seeders" : "seeders");
        const double seeds = cJSON_IsNumber(se) ? se->valuedouble : 0;
        it.sub = human_size(cJSON_IsNumber(sz) ? sz->valuedouble : 0) + "  \xC2\xB7  " + std::to_string(static_cast<int>(seeds)) + " seed  \xC2\xB7  " +
                 js(x, jackett ? "Tracker" : "indexer");
        it.play = magnet;
        it.id = magnet;
        it.type = "Torrent";
        res.push_back({std::move(it), seeds});
    }
    cJSON_Delete(r);
    std::stable_sort(res.begin(), res.end(), [](const Res &x, const Res &y) { return x.seeds > y.seeds; });
    for (auto &x : res) out.push_back(std::move(x.it));
    if (out.empty()) err = L("no results with a magnet");
    return !out.empty();
}

} // namespace ms
} // namespace psplay
