// PS Play v10.02 - Debrid: turns a Stremio torrent source (infoHash) into a direct HTTP link.
// Services: Real-Debrid ("rd"), AllDebrid ("ad"), Premiumize ("pm"), configured with the account's API key
// in /data/ps_play/config/debrid.cfg:
//     service=rd
//     key=XXXXXXXX
// The resolution runs on its own worker thread: the UI starts it and polls the state every frame.
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/paths.hpp"
#include "psplay/apireq.hpp"
#include "psplay/plog.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cstdlib>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace debrid
{

inline const char *cfg_path() { return "/data/ps_play/config/debrid.cfg"; }

struct Config
{
    std::string service, key; // service: rd | ad | pm | tb
    // b98: Real-Debrid signed in with a code: its OAuth token expires; these renew it (empty for an API key)
    std::string rd_cid, rd_secret, rd_refresh;
    long long rd_expires = 0;
    bool ok() const { return !key.empty() && (service == "rd" || service == "ad" || service == "pm" || service == "tb"); }
    const char *name() const
    {
        return service == "rd" ? "Real-Debrid" : service == "ad" ? "AllDebrid" : service == "pm" ? "Premiumize" : service == "tb" ? "TorBox" : "Debrid";
    }
};

inline Config load()
{
    Config c;
    if (FILE *f = std::fopen(dp(cfg_path()), "rb"))
    {
        char ln[512];
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
                s.pop_back();
            if (s.rfind("service=", 0) == 0)
                c.service = s.substr(8);
            else if (s.rfind("key=", 0) == 0)
                c.key = s.substr(4);
            else if (s.rfind("rd_cid=", 0) == 0) c.rd_cid = s.substr(7);          // b98
            else if (s.rfind("rd_secret=", 0) == 0) c.rd_secret = s.substr(10);
            else if (s.rfind("rd_refresh=", 0) == 0) c.rd_refresh = s.substr(11);
            else if (s.rfind("rd_expires=", 0) == 0) c.rd_expires = std::atoll(s.c_str() + 11);
        }
        std::fclose(f);
    }
    return c;
}

inline bool save(const Config &c)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    FILE *f = std::fopen(dp(cfg_path()), "wb");
    if (!f)
        return false;
    std::fprintf(f, "service=%s\nkey=%s\n", c.service.c_str(), c.key.c_str());
    if (!c.rd_refresh.empty())   // b98: the code sign-in's renewal
        std::fprintf(f, "rd_cid=%s\nrd_secret=%s\nrd_refresh=%s\nrd_expires=%lld\n", c.rd_cid.c_str(), c.rd_secret.c_str(), c.rd_refresh.c_str(), c.rd_expires);
    std::fclose(f);
    return true;
}

inline std::string enc(const std::string &s)
{
    std::string o;
    char b[4];
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            o += static_cast<char>(c);
        else
        {
            std::snprintf(b, sizeof b, "%%%02X", c);
            o += b;
        }
    }
    return o;
}

inline std::string jstr(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    if (cJSON_IsString(v) && v->valuestring)
        return v->valuestring;
    if (cJSON_IsNumber(v))
    {
        char b[32];
        std::snprintf(b, sizeof b, "%.0f", v->valuedouble);
        return b;
    }
    return "";
}
inline double jnum(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return cJSON_IsNumber(v) ? v->valuedouble : 0.0;
}

inline bool is_video(const std::string &name)
{
    std::string l;
    for (char c : name)
        l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *e : {".mkv", ".mp4", ".avi", ".m4v", ".mov", ".ts", ".webm", ".wmv", ".mpg"})
    {
        const std::size_t n = std::strlen(e);
        if (l.size() > n && l.compare(l.size() - n, n, e) == 0)
            return true;
    }
    return false;
}

// "S02E05" style hint (empty for movies): a file whose name contains it wins over the biggest one
inline bool name_matches(const std::string &name, const std::string &hint)
{
    if (hint.empty())
        return false;
    std::string l, h;
    for (char c : name)
        l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char c : hint)
        h += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return l.find(h) != std::string::npos;
}

struct File
{
    std::string id, name, link;
    double size = 0.0;
};

// index of the file to play: Stremio's fileIdx when valid, else the episode match, else the biggest video
inline int pick(const std::vector<File> &files, int file_idx, const std::string &hint)
{
    if (file_idx >= 0 && file_idx < static_cast<int>(files.size()) && is_video(files[static_cast<std::size_t>(file_idx)].name))
        return file_idx;
    int best = -1;
    for (int i = 0; i < static_cast<int>(files.size()); ++i)
        if (is_video(files[static_cast<std::size_t>(i)].name) && name_matches(files[static_cast<std::size_t>(i)].name, hint))
            if (best < 0 || files[static_cast<std::size_t>(i)].size > files[static_cast<std::size_t>(best)].size)
                best = i;
    if (best >= 0)
        return best;
    for (int i = 0; i < static_cast<int>(files.size()); ++i)
        if (is_video(files[static_cast<std::size_t>(i)].name))
            if (best < 0 || files[static_cast<std::size_t>(i)].size > files[static_cast<std::size_t>(best)].size)
                best = i;
    return best;
}

// ------------------------------------------------------------------ Real-Debrid
inline std::string rd_hdr(const Config &c) { return std::string("Content-Type: application/x-www-form-urlencoded\r\n") + "Authorization: Bearer " + c.key + "\r\n"; }

inline bool rd_refresh(Config &c);
inline bool rd_resolve(const Config &c0, const std::string &hash, int file_idx, const std::string &hint,
                       volatile bool &cancel, std::string &url, std::string &err)
{
    static const std::string api = "https://api.real-debrid.com/rest/1.0";
    Config c = c0;   // b98: a code sign-in's token is renewed here (and saved) when it is about to expire or is refused
    if (!c.rd_refresh.empty() && c.rd_expires > 0 && static_cast<long long>(std::time(nullptr)) > c.rd_expires - 300 && rd_refresh(c)) save(c);
    std::string body;
    int st = api_req("POST", api + "/torrents/addMagnet", rd_hdr(c), "magnet=" + enc("magnet:?xt=urn:btih:" + hash), body);
    if (st == 401 && !c.rd_refresh.empty() && rd_refresh(c))
    {
        save(c);
        st = api_req("POST", api + "/torrents/addMagnet", rd_hdr(c), "magnet=" + enc("magnet:?xt=urn:btih:" + hash), body);
    }
    if (st == 401 || st == 403)
    {
        err = L("API key rejected");
        return false;
    }
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string id = jstr(r, "id");
    cJSON_Delete(r);
    if (id.empty())
    {
        err = "addMagnet HTTP " + std::to_string(st);
        return false;
    }
    // file list, then select the one to play
    std::vector<File> files;
    std::string status;
    for (int t = 0; t < 20 && !cancel; ++t)
    {
        body.clear();
        api_req("GET", api + "/torrents/info/" + id, rd_hdr(c), "", body);
        cJSON *info = cJSON_Parse(body.c_str());
        status = jstr(info, "status");
        files.clear();
        const cJSON *fa = cJSON_GetObjectItemCaseSensitive(info, "files");
        for (int i = 0; cJSON_IsArray(fa) && i < cJSON_GetArraySize(fa); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(fa, i);
            File f;
            f.id = jstr(x, "id");
            f.name = jstr(x, "path");
            f.size = jnum(x, "bytes");
            files.push_back(f);
        }
        cJSON_Delete(info);
        if (status != "magnet_conversion" && !files.empty())
            break;
        ::usleep(500000);
    }
    const int k = pick(files, file_idx, hint);
    if (k < 0)
    {
        err = L("no video file in the torrent");
        return false;
    }
    body.clear();
    api_req("POST", api + "/torrents/selectFiles/" + id, rd_hdr(c), "files=" + files[static_cast<std::size_t>(k)].id, body);
    // a cached torrent is "downloaded" right away; an uncached one is left to download on the account
    std::string link;
    for (int t = 0; t < 24 && !cancel; ++t)
    {
        body.clear();
        api_req("GET", api + "/torrents/info/" + id, rd_hdr(c), "", body);
        cJSON *info = cJSON_Parse(body.c_str());
        status = jstr(info, "status");
        const cJSON *links = cJSON_GetObjectItemCaseSensitive(info, "links");
        if (status == "downloaded" && cJSON_IsArray(links) && cJSON_GetArraySize(links) > 0)
            link = cJSON_GetArrayItem(links, 0)->valuestring ? cJSON_GetArrayItem(links, 0)->valuestring : "";
        cJSON_Delete(info);
        if (!link.empty() || status == "error" || status == "dead" || status == "virus" || status == "magnet_error")
            break;
        if (t >= 4 && status == "downloading") // not in the cache: no point waiting here
            break;
        ::usleep(500000);
    }
    if (link.empty())
    {
        err = status == "downloading" || status == "queued"
                  ? L("not cached: the download goes on in your Real-Debrid account")
                  : "stato " + (status.empty() ? std::string("sconosciuto") : status);
        return false;
    }
    body.clear();
    st = api_req("POST", api + "/unrestrict/link", rd_hdr(c), "link=" + enc(link), body);
    cJSON *u = cJSON_Parse(body.c_str());
    url = jstr(u, "download");
    cJSON_Delete(u);
    if (url.empty())
        err = "unrestrict HTTP " + std::to_string(st);
    return !url.empty();
}

// ------------------------------------------------------------------ AllDebrid
inline bool ad_resolve(const Config &c, const std::string &hash, int file_idx, const std::string &hint,
                       volatile bool &cancel, std::string &url, std::string &err)
{
    const std::string api = "https://api.alldebrid.com/v4";
    const std::string q = "agent=psplay&apikey=" + enc(c.key);
    std::string body;
    api_req("GET", api + "/magnet/upload?" + q + "&magnets[]=" + enc(hash), "", "", body);
    cJSON *r = cJSON_Parse(body.c_str());
    if (jstr(r, "status") != "success")
    {
        const cJSON *e = cJSON_GetObjectItemCaseSensitive(r, "error");
        err = "AllDebrid: " + (jstr(e, "message").empty() ? std::string(L("upload failed")) : jstr(e, "message"));
        cJSON_Delete(r);
        return false;
    }
    const cJSON *mags = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "magnets");
    const std::string id = cJSON_IsArray(mags) && cJSON_GetArraySize(mags) > 0 ? jstr(cJSON_GetArrayItem(mags, 0), "id") : "";
    cJSON_Delete(r);
    if (id.empty())
    {
        err = "AllDebrid: id mancante";
        return false;
    }
    std::vector<File> files;
    std::string status;
    for (int t = 0; t < 10 && !cancel; ++t)
    {
        body.clear();
        api_req("GET", api + "/magnet/status?" + q + "&id=" + id, "", "", body);
        cJSON *s = cJSON_Parse(body.c_str());
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(s, "data"), "magnets");
        if (cJSON_IsArray(m))
            m = cJSON_GetArrayItem(m, 0);
        status = jstr(m, "status");
        files.clear();
        const cJSON *links = cJSON_GetObjectItemCaseSensitive(m, "links");
        for (int i = 0; cJSON_IsArray(links) && i < cJSON_GetArraySize(links); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(links, i);
            File f;
            f.link = jstr(x, "link");
            f.name = jstr(x, "filename");
            f.size = jnum(x, "size");
            files.push_back(f);
        }
        cJSON_Delete(s);
        if (status == "Ready" && !files.empty())
            break;
        if (t >= 3 && status == "Downloading")
            break;
        ::usleep(600000);
    }
    const int k = pick(files, file_idx, hint);
    if (status != "Ready" || k < 0)
    {
        err = status == "Downloading" ? L("not cached: the download goes on in your AllDebrid account")
                                      : "AllDebrid: stato " + (status.empty() ? std::string("sconosciuto") : status);
        return false;
    }
    body.clear();
    api_req("GET", api + "/link/unlock?" + q + "&link=" + enc(files[static_cast<std::size_t>(k)].link), "", "", body);
    cJSON *u = cJSON_Parse(body.c_str());
    url = jstr(cJSON_GetObjectItemCaseSensitive(u, "data"), "link");
    cJSON_Delete(u);
    if (url.empty())
        err = "AllDebrid: unlock fallito";
    return !url.empty();
}

// ------------------------------------------------------------------ Premiumize
// ------------------------------------------------------------------ b98: sign-in with a code (QR + code)
// Real-Debrid: OAuth device flow with the open-source apps' client id (real-debrid.com/device), the credentials it
// gives, then a token that is renewed (rd_refresh). AllDebrid: PIN (v4.1/pin/get, v4/pin/check) -> a permanent API key.
// TorBox: device authorization (/v1/api/user/auth/device/start and /token) -> its API token. Premiumize: API key only.
struct DevLogin
{
    std::string service, code, url, qr, device, check, err;
    int interval = 5;
    long long until = 0;
};
static constexpr const char *kRdOpenClient = "X245A4XAIBGVM";
inline const cJSON *jdata(const cJSON *r) { const cJSON *d = r ? cJSON_GetObjectItemCaseSensitive(r, "data") : nullptr; return d ? d : r; }
inline bool login_start(const std::string &svc, DevLogin &d)
{
    d = DevLogin();
    d.service = svc;
    std::string body;
    const long long now = static_cast<long long>(std::time(nullptr));
    if (svc == "rd")
    {
        const int st = api_req("GET", std::string("https://api.real-debrid.com/oauth/v2/device/code?client_id=") + kRdOpenClient + "&new_credentials=yes", "", "", body);
        cJSON *r = cJSON_Parse(body.c_str());
        d.device = jstr(r, "device_code"); d.code = jstr(r, "user_code"); d.url = jstr(r, "verification_url"); d.qr = jstr(r, "direct_verification_url");
        d.interval = static_cast<int>(jnum(r, "interval"));
        const double ex = jnum(r, "expires_in");
        cJSON_Delete(r);
        if (d.device.empty() || d.code.empty()) { d.err = "Real-Debrid: HTTP " + std::to_string(st); return false; }
        if (d.url.empty()) d.url = "https://real-debrid.com/device";
        d.until = now + (ex > 0 ? static_cast<long long>(ex) : 600);
    }
    else if (svc == "ad")
    {
        const int st = api_req("GET", "https://api.alldebrid.com/v4.1/pin/get?agent=psplay", "", "", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *x = jdata(r);
        d.code = jstr(x, "pin"); d.check = jstr(x, "check"); d.qr = jstr(x, "user_url"); d.url = jstr(x, "base_url");
        const double ex = jnum(x, "expires_in");
        cJSON_Delete(r);
        if (d.code.empty() || d.check.empty()) { d.err = "AllDebrid: HTTP " + std::to_string(st); return false; }
        if (d.url.empty()) d.url = "https://alldebrid.com/pin/";
        d.until = now + (ex > 0 ? static_cast<long long>(ex) : 600);
    }
    else if (svc == "tb")
    {
        const std::string u = "https://api.torbox.app/v1/api/user/auth/device/start?app=PS%20Play";
        int st = api_req("GET", u, "", "", body);
        if (st == 404 || st == 405) st = api_req("POST", u, "Content-Type: application/json\r\n", "{}", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *x = jdata(r);
        d.device = jstr(x, "device_code");
        d.code = jstr(x, "code"); if (d.code.empty()) d.code = jstr(x, "user_code");
        d.qr = jstr(x, "verification_uri_complete"); if (d.qr.empty()) d.qr = jstr(x, "friendly_verification_url");
        d.url = jstr(x, "verification_url"); if (d.url.empty()) d.url = jstr(x, "verification_uri");
        const double iv = jnum(x, "interval");
        cJSON_Delete(r);
        if (d.device.empty() || d.code.empty()) { d.err = "TorBox: HTTP " + std::to_string(st); return false; }
        if (d.url.empty()) d.url = "https://torbox.app/oauth/device";
        if (iv > 0) d.interval = static_cast<int>(iv);
        d.until = now + 600;
    }
    else { d.err = "no code sign-in for this service"; return false; }
    if (d.qr.empty()) d.qr = d.url;
    if (d.interval < 3 || d.interval > 30) d.interval = 5;
    return true;
}
// one look: 1 signed in (out filled), 0 still waiting, -1 failed (d.err)
inline int login_poll(DevLogin &d, Config &out)
{
    if (static_cast<long long>(std::time(nullptr)) > d.until) { d.err = L("The code expired: start again"); return -1; }
    std::string body;
    if (d.service == "rd")
    {
        const int st = api_req("GET", std::string("https://api.real-debrid.com/oauth/v2/device/credentials?client_id=") + kRdOpenClient + "&code=" + enc(d.device), "", "", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string cid = jstr(r, "client_id"), sec = jstr(r, "client_secret");
        cJSON_Delete(r);
        if (st != 200 || cid.empty() || sec.empty()) return 0;   // 403 until the user confirms
        const int t = api_req("POST", "https://api.real-debrid.com/oauth/v2/token", "Content-Type: application/x-www-form-urlencoded\r\n",
                              "client_id=" + enc(cid) + "&client_secret=" + enc(sec) + "&code=" + enc(d.device) + "&grant_type=" + enc("http://oauth.net/grant_type/device/1.0"), body);
        cJSON *k = cJSON_Parse(body.c_str());
        Config c;
        c.service = "rd"; c.key = jstr(k, "access_token"); c.rd_refresh = jstr(k, "refresh_token"); c.rd_cid = cid; c.rd_secret = sec;
        const double ex = jnum(k, "expires_in");
        cJSON_Delete(k);
        if (c.key.empty()) { d.err = "Real-Debrid: token HTTP " + std::to_string(t); return -1; }
        c.rd_expires = static_cast<long long>(std::time(nullptr)) + (ex > 0 ? static_cast<long long>(ex) : 3600);
        out = c;
        return 1;
    }
    if (d.service == "ad")
    {
        api_req("POST", "https://api.alldebrid.com/v4/pin/check", "Content-Type: application/x-www-form-urlencoded\r\n",
                "agent=psplay&check=" + enc(d.check) + "&pin=" + enc(d.code), body);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *x = jdata(r);
        const std::string key = jstr(x, "apikey");
        const cJSON *act = x ? cJSON_GetObjectItemCaseSensitive(x, "activated") : nullptr;
        const cJSON *e = r ? cJSON_GetObjectItemCaseSensitive(r, "error") : nullptr;
        const std::string ecode = e ? jstr(e, "code") : std::string();
        cJSON_Delete(r);
        if (!key.empty() && (!act || cJSON_IsTrue(act))) { out = Config(); out.service = "ad"; out.key = key; return 1; }
        if (ecode.find("EXPIRED") != std::string::npos || ecode.find("INVALID") != std::string::npos) { d.err = "AllDebrid: " + ecode; return -1; }
        return 0;
    }
    if (d.service == "tb")
    {
        api_req("POST", "https://api.torbox.app/v1/api/user/auth/device/token", "Content-Type: application/json\r\n", "{\"device_code\":\"" + d.device + "\"}", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *x = jdata(r);
        std::string key = jstr(x, "access_token");
        if (key.empty()) key = jstr(x, "token");
        cJSON_Delete(r);
        if (!key.empty()) { out = Config(); out.service = "tb"; out.key = key; return 1; }
        return 0;
    }
    d.err = "unknown service";
    return -1;
}
inline bool rd_refresh(Config &c)
{
    if (c.rd_cid.empty() || c.rd_secret.empty() || c.rd_refresh.empty()) return false;
    std::string body;
    api_req("POST", "https://api.real-debrid.com/oauth/v2/token", "Content-Type: application/x-www-form-urlencoded\r\n",
            "client_id=" + enc(c.rd_cid) + "&client_secret=" + enc(c.rd_secret) + "&code=" + enc(c.rd_refresh) + "&grant_type=" + enc("http://oauth.net/grant_type/device/1.0"), body);
    cJSON *k = cJSON_Parse(body.c_str());
    const std::string tok = jstr(k, "access_token"), ref = jstr(k, "refresh_token");
    const double ex = jnum(k, "expires_in");
    cJSON_Delete(k);
    if (tok.empty()) return false;
    c.key = tok;
    if (!ref.empty()) c.rd_refresh = ref;
    c.rd_expires = static_cast<long long>(std::time(nullptr)) + (ex > 0 ? static_cast<long long>(ex) : 3600);
    return true;
}

// v1.005 b39: TorBox (api.torbox.app, API key as a Bearer token). Add the magnet (createtorrent), wait until TorBox has it
// (cached torrents are ready at once), pick the file like the other services, then ask for its direct link (requestdl).
inline bool tb_resolve(const Config &c, const std::string &hash, int file_idx, const std::string &hint,
                       volatile bool &cancel, std::string &url, std::string &err)
{
    static const std::string api = "https://api.torbox.app/v1/api";
    const std::string auth = "Authorization: Bearer " + c.key + "\r\n";
    std::string body;
    const std::string bnd = "----psplayTorBox7f3a";
    const std::string mp = "--" + bnd + "\r\nContent-Disposition: form-data; name=\"magnet\"\r\n\r\nmagnet:?xt=urn:btih:" + hash +
                           "\r\n--" + bnd + "--\r\n";
    int st = api_req("POST", api + "/torrents/createtorrent", auth + "Content-Type: multipart/form-data; boundary=" + bnd + "\r\n", mp, body, 1 << 20);
    if (st == 401 || st == 403) { err = "TorBox: API key not valid"; return false; }
    long long tid = 0;
    if (cJSON *r = cJSON_Parse(body.c_str()))
    {
        if (cJSON *dt = cJSON_GetObjectItemCaseSensitive(r, "data")) tid = static_cast<long long>(jnum(dt, "torrent_id"));
        if (!tid) err = "TorBox: " + (jstr(r, "detail").empty() ? std::string("could not add the torrent") : jstr(r, "detail"));
        cJSON_Delete(r);
    }
    else err = "TorBox: no answer (HTTP " + std::to_string(st) + ")";
    if (!tid) return false;
    std::vector<File> files;
    bool ready = false;
    for (int i = 0; i < 40 && !cancel && !ready; ++i)   // ~60 s
    {
        if (i) ::usleep(1500 * 1000);
        body.clear();
        api_req("GET", api + "/torrents/mylist?bypass_cache=true&id=" + std::to_string(tid), auth, "", body, 4 << 20);
        cJSON *r = cJSON_Parse(body.c_str());
        if (!r) continue;
        cJSON *dt = cJSON_GetObjectItemCaseSensitive(r, "data");
        if (cJSON_IsObject(dt))
        {
            ready = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(dt, "download_finished")) ||
                    cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(dt, "download_present"));
            files.clear();
            const cJSON *fl = cJSON_GetObjectItemCaseSensitive(dt, "files");
            const cJSON *f = nullptr;
            cJSON_ArrayForEach(f, fl)
            {
                File x;
                x.id = std::to_string(static_cast<long long>(jnum(f, "id")));
                x.name = jstr(f, "short_name").empty() ? jstr(f, "name") : jstr(f, "short_name");
                x.size = jnum(f, "size");
                files.push_back(x);
            }
        }
        cJSON_Delete(r);
    }
    if (cancel) { err = "cancelled"; return false; }
    if (!ready || files.empty()) { err = "TorBox is still downloading this torrent: try again in a few minutes"; return false; }
    const int k = pick(files, file_idx, hint);
    if (k < 0) { err = "TorBox: no video file in the torrent"; return false; }
    body.clear();
    api_req("GET", api + "/torrents/requestdl?token=" + enc(c.key) + "&torrent_id=" + std::to_string(tid) + "&file_id=" +
            files[static_cast<std::size_t>(k)].id, auth, "", body, 1 << 20);
    if (cJSON *r = cJSON_Parse(body.c_str()))
    {
        url = jstr(r, "data");
        if (url.empty()) err = "TorBox: " + (jstr(r, "detail").empty() ? std::string("no download link") : jstr(r, "detail"));
        cJSON_Delete(r);
    }
    return !url.empty();
}

inline bool pm_resolve(const Config &c, const std::string &hash, int file_idx, const std::string &hint,
                       std::string &url, std::string &err)
{
    std::string body;
    const int st = api_req("POST", "https://www.premiumize.me/api/transfer/directdl?apikey=" + enc(c.key),
                           "Content-Type: application/x-www-form-urlencoded\r\n", "src=" + enc("magnet:?xt=urn:btih:" + hash), body);
    cJSON *r = cJSON_Parse(body.c_str());
    if (jstr(r, "status") != "success")
    {
        err = "Premiumize: " + (jstr(r, "message").empty() ? "HTTP " + std::to_string(st) : jstr(r, "message"));
        cJSON_Delete(r);
        return false;
    }
    std::vector<File> files;
    const cJSON *ct = cJSON_GetObjectItemCaseSensitive(r, "content");
    for (int i = 0; cJSON_IsArray(ct) && i < cJSON_GetArraySize(ct); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(ct, i);
        File f;
        f.name = jstr(x, "path");
        f.link = jstr(x, "link");
        f.size = jnum(x, "size");
        files.push_back(f);
    }
    cJSON_Delete(r);
    const int k = pick(files, file_idx, hint);
    if (k < 0)
    {
        err = L("Premiumize: not cached");
        return false;
    }
    url = files[static_cast<std::size_t>(k)].link;
    return !url.empty();
}

// ------------------------------------------------------------------ async resolver
class Resolver
{
  public:
    enum State : int { idle = 0, busy = 1, done = 2, failed = 3 };
    Resolver() { ::pthread_mutex_init(&mx_, nullptr); }

    // starts one resolution; a previous one still running is abandoned (its result is discarded)
    bool start(const Config &c, const std::string &hash, int file_idx, const std::string &hint)
    {
        ::pthread_mutex_lock(&mx_);
        if (state_ == busy)
            cancel_ = true;
        auto *job = new Job{this, c, hash, file_idx, hint, ++gen_};
        state_ = busy;
        url_.clear();
        err_.clear();
        ::pthread_mutex_unlock(&mx_);
        if (!spawn_worker("debrid", &Resolver::thunk, job))
        {
            delete job;
            set(gen_, failed, "", L("thread not started"));
            return false;
        }
        return true;
    }
    int state() const { return state_; }
    // takes the finished result (done or failed) once, the state goes back to idle
    bool take(std::string &url, std::string &err)
    {
        ::pthread_mutex_lock(&mx_);
        const bool fin = state_ == done || state_ == failed;
        if (fin)
        {
            url = url_;
            err = err_;
            state_ = idle;
        }
        ::pthread_mutex_unlock(&mx_);
        return fin;
    }
    void cancel() { cancel_ = true; }

  private:
    struct Job
    {
        Resolver *self;
        Config cfg;
        std::string hash;
        int file_idx;
        std::string hint;
        int gen;
    };
    static void *thunk(void *p)
    {
        Job *j = static_cast<Job *>(p);
        Resolver *self = j->self;
        self->cancel_ = false;
        std::string url, err;
        bool ok = false;
        PPL_I("debrid", "%s: resolving %s (fileIdx %d, %s)", j->cfg.name(), j->hash.c_str(), j->file_idx, j->hint.c_str());
        if (j->cfg.service == "rd")
            ok = rd_resolve(j->cfg, j->hash, j->file_idx, j->hint, self->cancel_, url, err);
        else if (j->cfg.service == "ad")
            ok = ad_resolve(j->cfg, j->hash, j->file_idx, j->hint, self->cancel_, url, err);
        else if (j->cfg.service == "tb")   // v1.005 b39
            ok = tb_resolve(j->cfg, j->hash, j->file_idx, j->hint, self->cancel_, url, err);
        else
            ok = pm_resolve(j->cfg, j->hash, j->file_idx, j->hint, url, err);
        PPL_I("debrid", "%s: %s %s", j->cfg.name(), ok ? "ok" : "failed:", ok ? "" : err.c_str());
        self->set(j->gen, ok ? done : failed, url, err);
        delete j;
        return nullptr;
    }
    void set(int gen, int st, const std::string &url, const std::string &err)
    {
        ::pthread_mutex_lock(&mx_);
        if (gen == gen_) // an abandoned job never overwrites the current one
        {
            state_ = st;
            url_ = url;
            err_ = err;
        }
        ::pthread_mutex_unlock(&mx_);
    }

    pthread_mutex_t mx_;
    volatile int state_ = idle;
    volatile bool cancel_ = false;
    int gen_ = 0;
    std::string url_, err_;
};

} // namespace debrid
} // namespace psplay
