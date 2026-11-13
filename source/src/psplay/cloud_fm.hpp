// PS Play v10.02 - the cloud services inside the File Manager: browse folders, download a file to the console and
// upload a local file to the current cloud folder. Reuses each service's browse functions (cloud.hpp, net_services.hpp,
// mega.hpp) and adds upload where the service's API allows it (WebDAV PUT, Dropbox upload, Google Drive multipart,
// OneDrive content PUT; MEGA and Synology upload are not implemented - their encrypted / chunked upload is out of scope).
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/cloud.hpp"
#include "psplay/mega.hpp"
#include "psplay/media_servers.hpp"
#include "psplay/net_services.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{
namespace cloudfm
{
// a cloud location is "<kind>|<node>"; kind is gdrive/onedrive/dropbox/mega/webdav/synology. The root ("") lists the
// services; a service root lists that service's top node.
struct Svc { const char *kind, *name, *icon; bool account; bool upload; };
inline const std::vector<Svc> &services()
{
    static const std::vector<Svc> s = {
        // v10.03: Google Drive and Dropbox removed - their sign-in needs a web redirect / app verification (the code stays)
        {"onedrive", "OneDrive", "onedrive", false, true},  {"mega", "MEGA", "mega", false, false},
        {"webdav", "WebDAV / Nextcloud", "webdav", true, true}, {"synology", "Synology", "synology", true, false}};
    return s;
}
inline bool browse(const std::string &kind, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (kind == "gdrive") return gd_list(node, out, err);
    if (kind == "onedrive") return od_list(node, out, err);
    if (kind == "dropbox") return dbx_list(node, out, err);
    if (kind == "mega") return mega::list(node, out, err);
    Account a;
    if (kind == "webdav") { if (!load_account("webdav", a)) { err = L("not set up"); return false; } return dav_list(a, node, out, err); }
    if (kind == "synology") { if (!load_account("synology", a)) { err = L("not set up"); return false; } return syn_list(a, node, out, err); }
    err = "unknown cloud";
    return false;
}

// the direct URL to download a file item (resolving temporary links); "" with err on failure
inline std::string download_url(const std::string &kind, const Item &it, std::string &err)
{
    if (kind == "mega") return mega::resolve(it.play, err);
    std::string u = resolve_play(it.play, err); // handles dropbox:/onedrive:/gdrive: and plain URLs
    return u;
}

// ---- upload a local file to the current folder (node of a folder in that service) ----
inline bool read_file(const std::string &path, std::string &body)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (512 << 20)) { std::fclose(f); return false; } // 512 MB cap for a single PUT/upload
    body.resize(static_cast<std::size_t>(n));
    const std::size_t got = std::fread(&body[0], 1, body.size(), f);
    std::fclose(f);
    body.resize(got);
    return true;
}
inline std::string base_name(const std::string &path) { const std::size_t s = path.rfind('/'); return s == std::string::npos ? path : path.substr(s + 1); }

inline bool upload(const std::string &kind, const std::string &folder_node, const std::string &local_path, std::string &err)
{
    std::string body;
    if (!read_file(local_path, body)) { err = L("could not read the file"); return false; }
    const std::string name = base_name(local_path);
    if (kind == "webdav")
    {
        Account a;
        if (!load_account("webdav", a)) { err = L("not set up"); return false; }
        const std::string origin = dav_origin(a.url);
        const std::string dir = folder_node.rfind("dav:", 0) == 0 ? origin + folder_node.substr(4) : a.url;
        std::string b, rh;
        const int st = http_req_h("PUT", dir + (dir.back() == '/' ? "" : "/") + urlenc(name), dav_auth(a), body, b, rh, 1 << 20);
        if (st >= 200 && st < 300) return true;
        err = "WebDAV HTTP " + std::to_string(st);
        return false;
    }
    if (kind == "dropbox")
    {
        auto c = cfg_load("dropbox");
        if (c["app_key"].empty()) c["app_key"] = keys::kDropboxAppKey;
        const std::string path = (folder_node.rfind("dbx:", 0) == 0 ? folder_node.substr(4) : "") + "/" + name;
        std::string arg = "{\"path\":\"" + jesc2(path) + "\",\"mode\":\"add\",\"autorename\":true,\"mute\":false}";
        std::string b;
        const int st = api_req("POST", "https://content.dropboxapi.com/2/files/upload",
                               "Authorization: Bearer " + c["access_token"] + "\r\nDropbox-API-Arg: " + arg + "\r\nContent-Type: application/octet-stream\r\n",
                               body, b, 1 << 20);
        if (st == 200) return true;
        if (st == 401 && dbx_refresh(c))
            return api_req("POST", "https://content.dropboxapi.com/2/files/upload",
                           "Authorization: Bearer " + c["access_token"] + "\r\nDropbox-API-Arg: " + arg + "\r\nContent-Type: application/octet-stream\r\n",
                           body, b, 1 << 20) == 200;
        err = "Dropbox HTTP " + std::to_string(st);
        return false;
    }
    if (kind == "onedrive")
    {
        auto c = cfg_load("onedrive");
        const std::string parent = folder_node.rfind("od:", 0) == 0 ? folder_node.substr(3) : "root";
        const std::string url = "https://graph.microsoft.com/v1.0/me/drive/items/" + urlenc(parent) + ":/" + urlenc(name) + ":/content";
        std::string b;
        int st = api_req("PUT", url, "Authorization: Bearer " + c["access_token"] + "\r\nContent-Type: application/octet-stream\r\n", body, b, 1 << 20);
        if (st == 401 && od_refresh(c))
            st = api_req("PUT", url, "Authorization: Bearer " + c["access_token"] + "\r\nContent-Type: application/octet-stream\r\n", body, b, 1 << 20);
        if (st == 200 || st == 201) return true;
        err = "OneDrive HTTP " + std::to_string(st);
        return false;
    }
    if (kind == "gdrive")
    {
        auto c = cfg_load("gdrive");
        if (c["client_id"].empty()) { c["client_id"] = keys::kGoogleClientId; c["client_secret"] = keys::kGoogleClientSecret; }
        gd_fresh(c);
        const std::string parent = folder_node.rfind("gd:", 0) == 0 ? folder_node.substr(3) : "root";
        // multipart: metadata + media in one request
        const std::string bnd = "psplayXcloudBoundary";
        std::string meta = "{\"name\":\"" + name + "\",\"parents\":[\"" + (parent == "root" ? "root" : parent) + "\"]}";
        std::string multi = "--" + bnd + "\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n" + meta +
                            "\r\n--" + bnd + "\r\nContent-Type: application/octet-stream\r\n\r\n" + body + "\r\n--" + bnd + "--";
        std::string b;
        const int st = api_req("POST", "https://www.googleapis.com/upload/drive/v3/files?uploadType=multipart&supportsAllDrives=true",
                               "Authorization: Bearer " + c["access_token"] + "\r\nContent-Type: multipart/related; boundary=" + bnd + "\r\n", multi, b, 1 << 20);
        if (st == 200 || st == 201) return true;
        err = "Google Drive HTTP " + std::to_string(st);
        return false;
    }
    err = L("upload is not available for this service");
    return false;
}
} // namespace cloudfm
} // namespace ms
} // namespace psplay
