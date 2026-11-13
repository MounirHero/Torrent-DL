// PS Play v10.02 - cloud storage on the media-server framework (psplay::ms):
//   "onedrive": Microsoft Graph, device-code sign-in (the user's own Azure app id: "Allow public client flows" on,
//               delegated permission Files.Read). Files play from their pre-authenticated download URL.
//   "dropbox":  Dropbox API v2, OAuth with PKCE and no redirect (the user's own app key): Dropbox shows a code that is
//               typed back on the console. Files play from a temporary link fetched when they are opened.
//   "synology": DSM Web API - File Station (every shared folder) and Synology Photos (albums, timeline);
//               the player gets URLs carrying the session id.
// The sign-in steps are folder nodes ("<x>:..."); an "AuthLink" item carries the URL to open on the phone (its QR
// is drawn in the detail panel). Config files in /data/ps_play/config/<service>.cfg
#pragma once

#include "psplay/secret.hpp" // v10.03
#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/app_keys.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/url_auth.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>
#include <sys/stat.h>
#include <vector>

extern "C" int mbedtls_sha256_ret(const unsigned char *input, size_t ilen, unsigned char output[32], int is224);

namespace psplay
{
namespace ms
{

// ------------------------------------------------------------------ small key=value config files
inline std::map<std::string, std::string> cfg_load(const std::string &name)
{
    std::map<std::string, std::string> m;
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name + ".cfg").c_str(), "rb"))
    {
        char ln[4096];
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            const std::size_t eq = s.find('=');
            if (eq != std::string::npos) m[s.substr(0, eq)] = secret::open(s.substr(eq + 1)); // v10.03
        }
        std::fclose(f);
    }
    return m;
}
inline void cfg_save(const std::string &name, const std::map<std::string, std::string> &m)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen((std::string(dp("/data/ps_play/config/")) + name + ".cfg").c_str(), "wb"))
    {
        for (const auto &e : m) std::fprintf(f, "%s=%s\n", e.first.c_str(), secret::seal(e.second).c_str()); // v10.03: all encrypted
        std::fclose(f);
    }
}
inline std::string jstr_(const cJSON *o, const char *k) { return js(o, k); }
inline Item auth_link(const std::string &title, const std::string &url, const std::string &how)
{
    Item it;
    it.title = title;
    it.type = "AuthLink";
    it.backdrop = url; // the URL for the QR (the detail panel draws it)
    it.overview = how + "\n" + url;
    it.folder = true; // pressing it does nothing (empty id)
    return it;
}
inline std::string form_post(const std::string &url, const std::string &form, std::string &body)
{
    const int st = api_req("POST", url, "Content-Type: application/x-www-form-urlencoded\r\n", form, body);
    return std::to_string(st);
}
inline bool media_like(const std::string &name, std::string &type)
{
    std::string l;
    for (char c : name) l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto ends = [&](const char *e) { const std::size_t k = std::strlen(e); return l.size() > k && l.compare(l.size() - k, k, e) == 0; };
    for (const char *e : {".mp3", ".flac", ".m4a", ".aac", ".ogg", ".opus", ".wav"}) if (ends(e)) { type = "Audio"; return true; }
    for (const char *e : {".jpg", ".jpeg", ".png", ".webp", ".heic"}) if (ends(e)) { type = "Photo"; return true; }
    for (const char *e : {".mkv", ".mp4", ".avi", ".m4v", ".mov", ".ts", ".webm", ".wmv", ".mpg", ".m2ts"}) if (ends(e)) { type = "Video"; return true; }
    return false;
}

// ================================================================== OneDrive
static const char *kMsLogin = "https://login.microsoftonline.com/common/oauth2/v2.0";
inline bool od_refresh(std::map<std::string, std::string> &c)
{
    if (c["refresh_token"].empty()) return false;
    std::string body;
    form_post(std::string(kMsLogin) + "/token", "client_id=" + urlenc(c["client_id"]) + "&grant_type=refresh_token&refresh_token=" +
                                                 urlenc(c["refresh_token"]) + "&scope=" + urlenc("Files.Read offline_access"), body);
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string at = js(r, "access_token"), rt = js(r, "refresh_token");
    cJSON_Delete(r);
    if (at.empty()) return false;
    c["access_token"] = at;
    if (!rt.empty()) c["refresh_token"] = rt;
    cfg_save("onedrive", c);
    return true;
}
inline int od_get(std::map<std::string, std::string> &c, const std::string &path, std::string &body)
{
    int st = api_req("GET", "https://graph.microsoft.com/v1.0" + path, "Authorization: Bearer " + c["access_token"] + "\r\n", "", body, 16 << 20);
    if (st == 401 && od_refresh(c))
        st = api_req("GET", "https://graph.microsoft.com/v1.0" + path, "Authorization: Bearer " + c["access_token"] + "\r\n", "", body, 16 << 20);
    return st;
}
inline bool od_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("onedrive");
    std::string body;
    if (node == "od:logout") // v10.03: Options > Sign out - the tokens go, the application id stays
    {
        const std::string cid = c["client_id"];
        c.clear();
        if (!cid.empty()) c["client_id"] = cid;
        cfg_save("onedrive", c);
        return od_list("", out, err);
    }
    if (node.rfind("odid:q:", 0) == 0) // the Azure application (client) id
    {
        c.clear();
        c["client_id"] = node.substr(7);
        cfg_save("onedrive", c);
        return od_list("od:start", out, err);
    }
    if (c["client_id"].empty() && keys::kOneDriveClientId[0]) c["client_id"] = keys::kOneDriveClientId; // v10.03: PS Play's own app
    if (c["client_id"].empty())
    {
        Item it;
        it.id = "odid:search"; it.title = L("Enter the Application (client) ID"); it.folder = true; it.type = "Virtual";
        it.overview = L("Register a free app at portal.azure.com (App registrations): personal and work accounts, \"Allow public client flows\" on, delegated permission Files.Read. Then paste its ID here.");
        out.push_back(it);
        return true;
    }
    if (node == "od:start" || (c["access_token"].empty() && node != "od:poll"))
    {
        form_post(std::string(kMsLogin) + "/devicecode", "client_id=" + urlenc(c["client_id"]) + "&scope=" + urlenc("Files.Read offline_access"), body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string code = js(r, "user_code"), dev = js(r, "device_code"), uri = js(r, "verification_uri");
        const std::string e = js(r, "error_description");
        cJSON_Delete(r);
        if (dev.empty()) { err = "Microsoft: " + (e.empty() ? std::string(L("could not get a code")) : e.substr(0, 160)); return false; }
        c["device_code"] = dev;
        cfg_save("onedrive", c);
        Item p; p.id = "od:poll"; p.title = code; p.sub = uri.empty() ? "https://microsoft.com/devicelogin" : uri; p.folder = true;
        p.type = "LoginCode"; p.play = p.sub; p.image = "OneDrive"; // v10.03: the full-screen sign-in
        out.push_back(p);
        return true;
    }
    if (node == "od:poll")
    {
        form_post(std::string(kMsLogin) + "/token", "grant_type=urn:ietf:params:oauth:grant-type:device_code&client_id=" + urlenc(c["client_id"]) +
                                                     "&device_code=" + urlenc(c["device_code"]), body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string at = js(r, "access_token"), rt = js(r, "refresh_token"), e = js(r, "error");
        cJSON_Delete(r);
        if (at.empty())
        {
            err = e == "authorization_pending" ? L("code not entered yet: try again in a few seconds") : L("sign-in failed (") + e + ")";
            return false;
        }
        c["access_token"] = at;
        c["refresh_token"] = rt;
        c.erase("device_code");
        cfg_save("onedrive", c);
        return od_list("", out, err);
    }
    // browsing
    std::string path;
    if (node.empty() || node == "od:poll") path = "/me/drive/root/children";
    else if (node == "od:recent") path = "/me/drive/recent";
    else if (node == "od:shared") path = "/me/drive/sharedWithMe";
    else if (node.rfind("od:q:", 0) == 0) path = "/me/drive/root/search(q='" + urlenc(node.substr(5)) + "')";
    else if (node.rfind("od:", 0) == 0) path = "/me/drive/items/" + urlenc(node.substr(3)) + "/children";
    path += std::string(path.find('?') == std::string::npos ? "?" : "&") + "$top=500&$expand=thumbnails";
    const int st = od_get(c, path, body);
    if (st == 401) { c.erase("access_token"); cfg_save("onedrive", c); err = L("session expired: open OneDrive again to sign in"); return false; }
    if (st != 200) { err = "OneDrive HTTP " + std::to_string(st); return false; }
    if (node.empty())
    {
        Item s; s.folder = true; s.type = "Virtual";
        s.id = "od:search"; s.title = L("Search"); out.push_back(s);
        s.id = "od:recent"; s.title = "Recenti"; out.push_back(s);
        s.id = "od:shared"; s.title = L("Shared with me"); out.push_back(s);
    }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "value");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const cJSON *rem = cJSON_GetObjectItemCaseSensitive(x, "remoteItem"); // shared items
        const cJSON *src = rem ? rem : x;
        Item it;
        it.title = js(x, "name");
        const cJSON *th = cJSON_GetObjectItemCaseSensitive(x, "thumbnails");
        if (cJSON_IsArray(th) && cJSON_GetArraySize(th) > 0)
            it.image = js(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(th, 0), "medium"), "url");
        if (cJSON_GetObjectItemCaseSensitive(src, "folder"))
        {
            it.id = "od:" + js(src, "id");
            it.folder = true;
            it.type = "Folder";
            it.sub = js(cJSON_GetObjectItemCaseSensitive(src, "folder"), "childCount") + L(" items");
            out.push_back(std::move(it));
            continue;
        }
        std::string type;
        if (!media_like(it.title, type)) continue;
        it.type = type;
        it.id = "od:" + js(src, "id");
        it.play = js(x, "@microsoft.graph.downloadUrl");
        if (it.play.empty()) it.play = "onedrive:" + js(src, "id"); // resolved when opened
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, "size");
        it.sub = human_size(cJSON_IsNumber(sz) ? sz->valuedouble : 0);
        std::string mod = js(x, "lastModifiedDateTime");
        if (mod.size() >= 10) it.sub += "  \xC2\xB7  " + mod.substr(0, 10);
        if (type == "Photo" && it.image.empty()) it.image = it.play;
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    return true;
}

// ================================================================== Dropbox
inline std::string b64url(const unsigned char *d, std::size_t n)
{
    std::string s = b64(std::string(reinterpret_cast<const char *>(d), n));
    for (char &c : s) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    while (!s.empty() && s.back() == '=') s.pop_back();
    return s;
}
inline bool dbx_refresh(std::map<std::string, std::string> &c)
{
    if (c["app_key"].empty()) c["app_key"] = keys::kDropboxAppKey;
    if (c["refresh_token"].empty()) return false;
    std::string body;
    form_post("https://api.dropboxapi.com/oauth2/token", "grant_type=refresh_token&refresh_token=" + urlenc(c["refresh_token"]) +
                                                          "&client_id=" + urlenc(c["app_key"]), body);
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string at = js(r, "access_token");
    cJSON_Delete(r);
    if (at.empty()) return false;
    c["access_token"] = at;
    cfg_save("dropbox", c);
    return true;
}
inline int dbx_rpc(std::map<std::string, std::string> &c, const std::string &ep, const std::string &json, std::string &body)
{
    const std::string h = "Content-Type: application/json\r\n";
    int st = api_req("POST", "https://api.dropboxapi.com/2" + ep, h + "Authorization: Bearer " + c["access_token"] + "\r\n", json, body, 16 << 20);
    if (st == 401 && dbx_refresh(c))
        st = api_req("POST", "https://api.dropboxapi.com/2" + ep, h + "Authorization: Bearer " + c["access_token"] + "\r\n", json, body, 16 << 20);
    return st;
}
inline std::string jesc2(const std::string &s)
{
    std::string o;
    for (char ch : s) { if (ch == '"' || ch == '\\') o += '\\'; o += ch; }
    return o;
}
inline bool dbx_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("dropbox");
    if (c["app_key"].empty()) c["app_key"] = keys::kDropboxAppKey; // v10.02: PS Play's own Dropbox app
    std::string body;
    if (node.rfind("dbxkey:q:", 0) == 0) { c.clear(); c["app_key"] = node.substr(9); cfg_save("dropbox", c); return dbx_list("", out, err); }
    if (c["app_key"].empty())
    {
        Item it; it.id = "dbxkey:search"; it.title = L("Enter the Dropbox App key"); it.folder = true; it.type = "Virtual";
        it.overview = L("Create a free app at dropbox.com/developers/apps (Scoped access, Full Dropbox, permissions files.metadata.read and files.content.read), then paste its App key here.");
        out.push_back(it);
        return true;
    }
    if (node.rfind("dbxcode:q:", 0) == 0) // the code shown by Dropbox after the authorization
    {
        form_post("https://api.dropboxapi.com/oauth2/token", "grant_type=authorization_code&code=" + urlenc(node.substr(10)) +
                                                              "&client_id=" + urlenc(c["app_key"]) + "&code_verifier=" + urlenc(c["verifier"]), body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string at = js(r, "access_token"), rt = js(r, "refresh_token"), e = js(r, "error_description");
        cJSON_Delete(r);
        if (at.empty()) { err = "Dropbox: " + (e.empty() ? std::string(L("invalid code")) : e); return false; }
        c["access_token"] = at;
        c["refresh_token"] = rt;
        c.erase("verifier");
        cfg_save("dropbox", c);
        return dbx_list("", out, err);
    }
    if (c["access_token"].empty())
    {
        // PKCE: a random verifier, its SHA-256 as the challenge
        std::string v;
        static const char *al = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
        std::srand(static_cast<unsigned>(std::time(nullptr)) ^ static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&v)));
        for (int i = 0; i < 64; ++i) v += al[std::rand() % 66];
        unsigned char h[32];
        mbedtls_sha256_ret(reinterpret_cast<const unsigned char *>(v.data()), v.size(), h, 0);
        c["verifier"] = v;
        cfg_save("dropbox", c);
        const std::string url = "https://www.dropbox.com/oauth2/authorize?client_id=" + urlenc(c["app_key"]) +
                                "&response_type=code&token_access_type=offline&code_challenge_method=S256&code_challenge=" + b64url(h, 32);
        out.push_back(auth_link(L("1. Allow PS Play on Dropbox"), url, L("Scan the QR with the phone, allow access and copy the code")));
        Item p; p.id = "dbxcode:search"; p.title = L("2. Enter the code Dropbox shows"); p.folder = true; p.type = "Virtual";
        out.push_back(p);
        return true;
    }
    std::string path = node.rfind("dbx:", 0) == 0 ? node.substr(4) : "";
    int st;
    if (node.rfind("dbx:q:", 0) == 0)
        st = dbx_rpc(c, "/files/search_v2", "{\"query\":\"" + jesc2(node.substr(6)) + "\",\"options\":{\"max_results\":200}}", body);
    else
        st = dbx_rpc(c, "/files/list_folder", "{\"path\":\"" + jesc2(path) + "\",\"limit\":2000}", body);
    if (st == 401) { c.erase("access_token"); cfg_save("dropbox", c); err = L("session expired: open Dropbox again to sign in"); return false; }
    if (st != 200) { err = "Dropbox HTTP " + std::to_string(st); return false; }
    if (node.empty()) { Item s; s.id = "dbx:search"; s.title = L("Search"); s.folder = true; s.type = "Virtual"; out.push_back(s); }
    cJSON *r = cJSON_Parse(body.c_str());
    const bool search = node.rfind("dbx:q:", 0) == 0;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, search ? "matches" : "entries");
    std::vector<Item> dirs, files;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        if (search) x = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "metadata"), "metadata");
        Item it;
        it.title = js(x, "name");
        const std::string p = js(x, "path_lower");
        if (js(x, ".tag") == "folder") { it.id = "dbx:" + p; it.folder = true; it.type = "Folder"; dirs.push_back(std::move(it)); continue; }
        std::string type;
        if (!media_like(it.title, type)) continue;
        it.type = type;
        it.id = "dbxf:" + p;
        it.play = "dropbox:" + p; // a temporary link is fetched when it is opened
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, "size");
        it.sub = human_size(cJSON_IsNumber(sz) ? sz->valuedouble : 0);
        files.push_back(std::move(it));
    }
    cJSON_Delete(r);
    for (auto &d : dirs) out.push_back(std::move(d));
    for (auto &f : files) out.push_back(std::move(f));
    return true;
}

// ================================================================== Synology (DSM Web API)
inline std::string syn_q(const Account &a) { return "&_sid=" + urlenc(a.token); }
inline bool syn_login(Account &a, std::string &err)
{
    std::string body;
    const int st = api_req("GET", a.url + "/webapi/auth.cgi?api=SYNO.API.Auth&version=6&method=login&account=" + urlenc(a.user) +
                                      "&passwd=" + urlenc(a.pass) + "&session=PSPlay&format=sid", "", "", body);
    if (st <= 0) { err = L("NAS not reachable"); return false; }
    cJSON *r = cJSON_Parse(body.c_str());
    a.token = js(cJSON_GetObjectItemCaseSensitive(r, "data"), "sid");
    const std::string code = js(cJSON_GetObjectItemCaseSensitive(r, "error"), "code");
    cJSON_Delete(r);
    if (a.token.empty())
    {
        err = code == "400" ? L("credentials rejected") : code == "403" || code == "406" ? L("two-step verification is required: use an account without 2FA")
                                                                                        : L("sign-in failed (code ") + code + ")";
        return false;
    }
    return true;
}
inline bool syn_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string body;
    auto call = [&](const std::string &q) {
        const int st = api_req("GET", a.url + "/webapi/entry.cgi?" + q + syn_q(a), "", "", body, 16 << 20);
        cJSON *r = cJSON_Parse(body.c_str());
        const bool ok = st == 200 && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "success"));
        if (!ok) err = "DSM: " + (st != 200 ? "HTTP " + std::to_string(st) : std::string(L("error ")) + js(cJSON_GetObjectItemCaseSensitive(r, "error"), "code"));
        return ok ? r : (cJSON_Delete(r), nullptr);
    };
    if (node.empty())
    {
        out.push_back(act_item("syn:fs:", "File Station", L("Every shared folder")));
        out.push_back(act_item("syn:ph:albums", "Synology Photos: album"));
        out.push_back(act_item("syn:ph:recent", L("Synology Photos: recent photos")));
        return true;
    }
    if (node.rfind("syn:fs:", 0) == 0)
    {
        const std::string folder = node.substr(7);
        cJSON *r = folder.empty() ? call("api=SYNO.FileStation.List&version=2&method=list_share")
                                  : call("api=SYNO.FileStation.List&version=2&method=list&additional=%5B%22size%22%5D&folder_path=" + urlenc(folder));
        if (!r) return false;
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), folder.empty() ? "shares" : "files");
        std::vector<Item> dirs, files;
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            Item it;
            it.title = js(x, "name");
            const std::string p = js(x, "path");
            if (folder.empty() || cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "isdir")))
            {
                it.id = "syn:fs:" + p; it.folder = true; it.type = "Folder";
                dirs.push_back(std::move(it));
                continue;
            }
            std::string type;
            if (!media_like(it.title, type)) continue;
            it.type = type;
            it.id = "syn:file:" + p;
            it.play = a.url + "/webapi/entry.cgi?api=SYNO.FileStation.Download&version=2&method=download&mode=open&path=" + urlenc(p) + syn_q(a);
            const cJSON *sz = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "additional"), "size");
            if (cJSON_IsNumber(sz)) it.sub = human_size(sz->valuedouble);
            if (type == "Photo")
                it.image = a.url + "/webapi/entry.cgi?api=SYNO.FileStation.Thumb&version=2&method=get&size=small&path=" + urlenc(p) + syn_q(a);
            files.push_back(std::move(it));
        }
        cJSON_Delete(r);
        for (auto &d : dirs) out.push_back(std::move(d));
        for (auto &f : files) out.push_back(std::move(f));
        if (out.empty()) err = L("no media files");
        return !out.empty();
    }
    auto photos = [&](cJSON *r) {
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "list");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const std::string id = js(x, "id");
            const std::string ck = js(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "additional"), "thumbnail"), "cache_key");
            Item it;
            it.title = js(x, "filename");
            it.type = js(x, "type") == "video" ? "Video" : "Photo";
            it.id = "syn:ph:" + id;
            const std::string thumb = a.url + "/webapi/entry.cgi?api=SYNO.Foto.Thumbnail&version=2&method=get&type=unit&id=" + id +
                                      "&cache_key=" + urlenc(ck) + syn_q(a);
            it.image = thumb + "&size=sm";
            it.play = it.type == "Photo" ? thumb + "&size=xl"
                                         : a.url + "/webapi/entry.cgi?api=SYNO.Foto.Download&version=2&method=download&unit_id=%5B" + id + "%5D" + syn_q(a);
            const std::time_t t = static_cast<std::time_t>(std::atol(js(x, "time").c_str()));
            char d[16] = "";
            if (t > 0) std::strftime(d, sizeof d, "%Y-%m-%d", std::gmtime(&t));
            it.sub = d;
            out.push_back(std::move(it));
        }
    };
    if (node == "syn:ph:albums")
    {
        cJSON *r = call("api=SYNO.Foto.Browse.Album&version=2&method=list&offset=0&limit=500");
        if (!r) return false;
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "list");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            out.push_back(act_item("syn:alb:" + js(x, "id"), js(x, "name"), js(x, "item_count") + L(" items")));
        }
        cJSON_Delete(r);
        if (out.empty()) err = L("no albums (is Synology Photos installed?)");
        return !out.empty();
    }
    if (node == "syn:ph:recent" || node.rfind("syn:alb:", 0) == 0)
    {
        cJSON *r = node == "syn:ph:recent"
                       ? call("api=SYNO.Foto.Browse.Item&version=1&method=list&offset=0&limit=300&sort_by=takentime&sort_direction=desc&additional=%5B%22thumbnail%22%5D")
                       : call("api=SYNO.Foto.Browse.Item&version=1&method=list&offset=0&limit=1000&additional=%5B%22thumbnail%22%5D&album_id=" + node.substr(8));
        if (!r) return false;
        photos(r);
        cJSON_Delete(r);
        if (out.empty()) err = L("no photos");
        return !out.empty();
    }
    err = "unknown node";
    return false;
}


// ================================================================== Google Drive
// The user's own OAuth client of type "Desktop app" (console.cloud.google.com, Drive API enabled, scope drive.readonly,
// the user's account as a test user or the app published). Sign-in: QR -> Google consent on the phone -> the browser
// lands on http://127.0.0.1/?code=... (a page that does not load): the code is copied back to the console.
// Files are played from https://www.googleapis.com/drive/v3/files/<id>?alt=media with the Bearer token added by
// url_auth (http_get and the player's curl reader); pictures from their thumbnail link at full size.
static const char *kGdFiles = "https://www.googleapis.com/drive/v3/files";
inline void gd_register(const std::map<std::string, std::string> &c)
{
    const auto it = c.find("access_token");
    url_auth::set(kGdFiles, it == c.end() || it->second.empty() ? "" : "Authorization: Bearer " + it->second);
}
inline bool gd_refresh(std::map<std::string, std::string> &c)
{
    if (c["client_id"].empty()) { c["client_id"] = keys::kGoogleClientId; c["client_secret"] = keys::kGoogleClientSecret; }
    if (c["refresh_token"].empty()) return false;
    std::string body;
    form_post("https://oauth2.googleapis.com/token", "client_id=" + urlenc(c["client_id"]) + "&client_secret=" + urlenc(c["client_secret"]) +
                                                      "&refresh_token=" + urlenc(c["refresh_token"]) + "&grant_type=refresh_token", body);
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string at = js(r, "access_token");
    const cJSON *ex = cJSON_GetObjectItemCaseSensitive(r, "expires_in");
    cJSON_Delete(r);
    if (at.empty()) return false;
    c["access_token"] = at;
    c["expires_at"] = std::to_string(static_cast<long>(std::time(nullptr)) + (cJSON_IsNumber(ex) ? 3300 : 3300));
    cfg_save("gdrive", c);
    gd_register(c);
    return true;
}
inline void gd_fresh(std::map<std::string, std::string> &c) // a token valid for the next minutes
{
    if (std::atol(c["expires_at"].c_str()) < static_cast<long>(std::time(nullptr)) + 300) gd_refresh(c);
    else gd_register(c);
}
inline int gd_get(std::map<std::string, std::string> &c, const std::string &q, std::string &body)
{
    gd_fresh(c);
    int st = api_req("GET", std::string(kGdFiles) + q, "Authorization: Bearer " + c["access_token"] + "\r\n", "", body, 16 << 20);
    if (st == 401 && gd_refresh(c))
        st = api_req("GET", std::string(kGdFiles) + q, "Authorization: Bearer " + c["access_token"] + "\r\n", "", body, 16 << 20);
    return st;
}
inline std::string gd_code_from(std::string in) // the code alone, or the whole "http://127.0.0.1/?code=...&scope=..." URL
{
    const std::size_t c = in.find("code=");
    if (c != std::string::npos) { in = in.substr(c + 5); const std::size_t a = in.find('&'); if (a != std::string::npos) in.resize(a); }
    return url_decode(in);
}
inline bool gd_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("gdrive");
    if (c["client_id"].empty()) // v10.02: PS Play's own Google app
    {
        c["client_id"] = keys::kGoogleClientId;
        c["client_secret"] = keys::kGoogleClientSecret;
    }
    std::string body;
    if (node.rfind("gdid:q:", 0) == 0) // "CLIENT_ID:CLIENT_SECRET"
    {
        const std::string v = node.substr(7);
        const std::size_t k = v.rfind(':');
        if (k == std::string::npos) { err = "formato: CLIENT_ID:CLIENT_SECRET"; return false; }
        c.clear();
        c["client_id"] = v.substr(0, k);
        c["client_secret"] = v.substr(k + 1);
        cfg_save("gdrive", c);
        return gd_list("", out, err);
    }
    if (c["client_id"].empty())
    {
        Item it; it.id = "gdid:search"; it.title = L("Enter your own client ID and secret"); it.folder = true; it.type = "Virtual";
        it.overview = L("At console.cloud.google.com: create a project, enable the Google Drive API, set up the consent screen (add your account as a test user) and create an OAuth client ID of type \"Desktop app\".");
        out.push_back(it);
        return true;
    }
    if (node.rfind("gdcode:q:", 0) == 0)
    {
        form_post("https://oauth2.googleapis.com/token", "client_id=" + urlenc(c["client_id"]) + "&client_secret=" + urlenc(c["client_secret"]) +
                                                          "&code=" + urlenc(gd_code_from(node.substr(9))) + "&code_verifier=" + urlenc(c["verifier"]) +
                                                          "&redirect_uri=" + urlenc("http://127.0.0.1") + "&grant_type=authorization_code", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string at = js(r, "access_token"), rt = js(r, "refresh_token"), e = js(r, "error_description");
        cJSON_Delete(r);
        if (at.empty()) { err = "Google: " + (e.empty() ? std::string(L("invalid code")) : e); return false; }
        c["access_token"] = at;
        c["refresh_token"] = rt;
        c["expires_at"] = std::to_string(static_cast<long>(std::time(nullptr)) + 3300);
        c.erase("verifier");
        cfg_save("gdrive", c);
        gd_register(c);
        return gd_list("", out, err);
    }
    if (c["refresh_token"].empty() && c["access_token"].empty())
    {
        std::string v;
        static const char *al = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
        std::srand(static_cast<unsigned>(std::time(nullptr)) * 2654435761u);
        for (int i = 0; i < 64; ++i) v += al[std::rand() % 66];
        unsigned char h[32];
        mbedtls_sha256_ret(reinterpret_cast<const unsigned char *>(v.data()), v.size(), h, 0);
        c["verifier"] = v;
        cfg_save("gdrive", c);
        const std::string url = "https://accounts.google.com/o/oauth2/v2/auth?client_id=" + urlenc(c["client_id"]) +
                                "&redirect_uri=" + urlenc("http://127.0.0.1") + "&response_type=code&access_type=offline&prompt=consent"
                                "&scope=" + urlenc("https://www.googleapis.com/auth/drive.readonly") +
                                "&code_challenge_method=S256&code_challenge=" + b64url(h, 32);
        out.push_back(auth_link(L("1. Allow PS Play on Google"), url,
                                L("Scan the QR, sign in and allow. The last page does not open: that is normal. Copy from the address bar the value after code= (up to &)")));
        Item p; p.id = "gdcode:search"; p.title = L("2. Enter the code (the value after code=)"); p.folder = true; p.type = "Virtual";
        out.push_back(p);
        return true;
    }
    static const char *kFields = "&fields=nextPageToken,files(id,name,mimeType,size,thumbnailLink,modifiedTime,videoMediaMetadata)"
                                 "&pageSize=1000&supportsAllDrives=true&includeItemsFromAllDrives=true";
    std::string q;
    if (node.empty() || node == "gd:root") q = "?q=" + urlenc("'root' in parents and trashed=false") + "&orderBy=folder,name";
    else if (node == "gd:recent") q = "?q=" + urlenc("trashed=false and mimeType != 'application/vnd.google-apps.folder'") + "&orderBy=viewedByMeTime desc";
    else if (node == "gd:shared") q = "?q=" + urlenc("sharedWithMe and trashed=false") + "&orderBy=folder,name";
    else if (node.rfind("gd:q:", 0) == 0)
    {
        std::string t = node.substr(5), e;
        for (char ch : t) { if (ch == '\'' || ch == '\\') e += '\\'; e += ch; }
        q = "?q=" + urlenc("name contains '" + e + "' and trashed=false");
    }
    else if (node.rfind("gd:", 0) == 0) q = "?q=" + urlenc("'" + node.substr(3) + "' in parents and trashed=false") + "&orderBy=folder,name";
    const int st = gd_get(c, q + kFields, body);
    if (st == 401) { c.erase("access_token"); c.erase("refresh_token"); cfg_save("gdrive", c); err = L("access expired: open Google Drive again"); return false; }
    if (st != 200) { err = "Google Drive HTTP " + std::to_string(st) + (st == 403 ? " (Drive API abilitata?)" : ""); return false; }
    if (node.empty())
    {
        Item s; s.folder = true; s.type = "Virtual";
        s.id = "gd:search"; s.title = L("Search"); out.push_back(s);
        s.id = "gd:recent"; s.title = "Recenti"; out.push_back(s);
        s.id = "gd:shared"; s.title = L("Shared with me"); out.push_back(s);
    }
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "files");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const std::string mime = js(x, "mimeType"), id = js(x, "id");
        Item it;
        it.title = js(x, "name");
        if (mime == "application/vnd.google-apps.folder")
        {
            it.id = "gd:" + id; it.folder = true; it.type = "Folder";
            out.push_back(std::move(it));
            continue;
        }
        it.type = mime.rfind("video/", 0) == 0 ? "Video" : mime.rfind("audio/", 0) == 0 ? "Audio" : mime.rfind("image/", 0) == 0 ? "Photo" : "";
        if (it.type.empty()) continue; // documents, archives...
        std::string thumb = js(x, "thumbnailLink");
        it.image = thumb;
        it.id = "gdf:" + id;
        if (it.type == "Photo" && !thumb.empty())
        {
            const std::size_t eq = thumb.rfind("=s");
            it.play = (eq != std::string::npos ? thumb.substr(0, eq) : thumb) + "=s2048";
        }
        else
            it.play = "gdrive:" + id; // resolved when opened (fresh token registered for the player)
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, "size");
        it.sub = sz && cJSON_IsString(sz) ? human_size(std::atof(sz->valuestring)) : "";
        const std::string mod = js(x, "modifiedTime");
        if (mod.size() >= 10) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + mod.substr(0, 10);
        const cJSON *vm = cJSON_GetObjectItemCaseSensitive(x, "videoMediaMetadata");
        if (vm) { const std::string w = js(vm, "width"), hh = js(vm, "height"); if (!w.empty()) it.genres = w + "x" + hh; }
        out.push_back(std::move(it));
    }
    cJSON_Delete(r);
    return true;
}

// ------------------------------------------------------------------ links resolved when an item is opened
// "onedrive:<id>" / "dropbox:<path>" -> a direct URL; anything else is returned as it is
inline std::string resolve_play(const std::string &play, std::string &err)
{
    std::string body;
    if (play.rfind("dropbox:", 0) == 0)
    {
        auto c = cfg_load("dropbox");
        if (dbx_rpc(c, "/files/get_temporary_link", "{\"path\":\"" + jesc2(play.substr(8)) + "\"}", body) != 200) { err = L("could not get the Dropbox link"); return ""; }
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string l = js(r, "link");
        cJSON_Delete(r);
        return l;
    }
    if (play.rfind("gdrive:", 0) == 0)
    {
        auto c = cfg_load("gdrive");
        gd_fresh(c); // registers the Bearer header for the player
        if (c["access_token"].empty()) { err = L("Google Drive access expired"); return ""; }
        return std::string(kGdFiles) + "/" + play.substr(7) + "?alt=media&supportsAllDrives=true";
    }
    if (play.rfind("onedrive:", 0) == 0)
    {
        auto c = cfg_load("onedrive");
        if (od_get(c, "/me/drive/items/" + urlenc(play.substr(9)) + "?select=id,@microsoft.graph.downloadUrl", body) != 200) { err = L("could not get the OneDrive link"); return ""; }
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string l = js(r, "@microsoft.graph.downloadUrl");
        cJSON_Delete(r);
        return l;
    }
    return play;
}

} // namespace ms
} // namespace psplay
