// PS Play v10.02 - native Xbox Cloud Gaming client (kind "xcloud"), phase 1: everything up to the stream.
// Ported from PSBox Cloud Gaming by RafaelNGP (github.com/RafaelNGP/xbox-cloud-gaming-ps5, GPL-3.0-or-later, like PS Play):
//   sign-in      Microsoft account device code (login.live.com, client id of the Xbox app as PSBox uses), refresh token
//                saved in /data/ps_play/config/xcloud.cfg (masked in the logs)
//   Xbox Live    user token (RPS ticket "t=" then "d="), XSTS for http://gssv.xboxlive.com/ and for the profile
//   xCloud       gssv login (offering xgpuweb) -> gsToken + regions; titles (/v2/titles, paged), names and posters from
//                displaycatalog; recently played (/v2/titles/mru)
//   session      /v5/sessions/cloud/play -> state polling -> "ReadyToConnect" -> /connect with the transfer token
//                (purpose PURPOSE_XBOX_CLOUD_CONSOLE_TRANSFER_TOKEN) -> "Provisioned"
// Phase 2 (the stream: WebRTC ICE + DTLS-SRTP + SCTP data channels, H.264 + Opus, input packets) needs libdatachannel.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/i18n.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sys/stat.h>
#include <map>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{
namespace xc
{

static const char *kClientId = "000000004c20a908";
static const char *kScope = "service::user.auth.xboxlive.com::MBI_SSL";
static const char *kTransferScope = "service::http://Passport.NET/purpose::PURPOSE_XBOX_CLOUD_CONSOLE_TRANSFER_TOKEN";
static const char *kOffering = "xgpuweb";

struct State
{
    std::mutex mx;
    std::string access, gs_token, base_uri, market, region, gamertag, session_path;
    long access_until = 0, gs_until = 0;
};
inline State &st() { static State s; return s; }

inline std::string form_enc(const std::string &v) { return urlenc(v); }
inline int post_form(const char *url, const std::string &form, std::string &body)
{
    return api_req("POST", url, "Content-Type: application/x-www-form-urlencoded\r\n", form, body, 1 << 20);
}
inline std::string device_info()
{
    // as PSBox: "Windows" with a 1080p display is what gets a 1080p stream
    return "{\"appInfo\":{\"env\":{\"clientAppId\":\"Microsoft.GamingApp\",\"clientAppType\":\"native\",\"clientAppVersion\":\"2203.1001.4.0\","
           "\"clientSdkVersion\":\"8.5.2\",\"httpEnvironment\":\"prod\",\"sdkInstallId\":\"\"}},\"dev\":{\"hw\":{\"make\":\"Microsoft\",\"model\":"
           "\"Surface Pro\",\"sdktype\":\"native\"},\"os\":{\"name\":\"Windows 11\",\"ver\":\"22631.2715\",\"platform\":\"desktop\"},\"displayInfo\":"
           "{\"dimensions\":{\"widthInPixels\":1920,\"heightInPixels\":1080},\"pixelDensity\":{\"dpiX\":1,\"dpiY\":1}}}}";
}
inline std::string gs_headers()
{
    std::lock_guard<std::mutex> lk(st().mx);
    return "Authorization: Bearer " + st().gs_token + "\r\nx-gssv-client: XboxComBrowser\r\nX-MS-Device-Info: " + device_info() +
           "\r\nContent-Type: application/json\r\n";
}

// ------------------------------------------------------------------ Microsoft account
inline bool msa_refresh(const char *scope, std::string &access, std::string &err)
{
    auto c = cfg_load("xcloud");
    if (c["refresh_token"].empty()) { err = L("not signed in"); return false; }
    std::string body;
    const int s = post_form("https://login.live.com/oauth20_token.srf",
                            "client_id=" + std::string(kClientId) + "&grant_type=refresh_token&refresh_token=" + form_enc(c["refresh_token"]) +
                                "&scope=" + form_enc(scope), body);
    cJSON *r = cJSON_Parse(body.c_str());
    access = js(r, "access_token");
    if (access.empty()) access = js(r, "lpt"); // the transfer purpose answers with "lpt"
    const std::string rt = js(r, "refresh_token"), e = js(r, "error");
    cJSON_Delete(r);
    if (access.empty()) { err = "Microsoft HTTP " + std::to_string(s) + (e.empty() ? "" : " " + e); return false; }
    if (!rt.empty() && rt != c["refresh_token"]) { c["refresh_token"] = rt; cfg_save("xcloud", c); log::rescan_secrets(); }
    return true;
}
inline bool xbl_post(const char *url, const std::string &json, std::string &token, std::string &uhs, std::string &gtg, std::string &err)
{
    std::string body;
    const int s = api_req("POST", url, "Content-Type: application/json\r\nx-xbl-contract-version: 1\r\n", json, body, 1 << 20);
    cJSON *r = cJSON_Parse(body.c_str());
    token = js(r, "Token");
    const cJSON *xui = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "DisplayClaims"), "xui"), 0);
    uhs = js(xui, "uhs");
    gtg = js(xui, "gtg");
    const std::string xerr = js(r, "XErr");
    cJSON_Delete(r);
    if (token.empty())
    {
        err = "Xbox Live HTTP " + std::to_string(s) + (xerr.empty() ? "" : " XErr " + xerr);
        if (xerr == "2148916233") err += L(" (no Xbox profile yet: sign in once at xbox.com to create a gamertag)");
        if (xerr == "2148916235") err += L(" (Xbox Live is not offered in this account's country)");
        if (xerr == "2148916238") err += L(" (child account: an adult must add it to a Microsoft family)");
        return false;
    }
    return true;
}
// the whole chain: refresh -> Xbox user token -> XSTS gssv -> xCloud login (gsToken, default region)
inline bool login(std::string &err)
{
    {
        std::lock_guard<std::mutex> lk(st().mx);
        if (!st().gs_token.empty() && st().gs_until > std::time(nullptr) + 120) return true;
    }
    std::string access;
    if (!msa_refresh(kScope, access, err)) return false;
    std::string user, uhs, gtg;
    bool ok = false;
    for (const char *pre : {"t=", "d="})
    {
        ok = xbl_post("https://user.auth.xboxlive.com/user/authenticate",
                      "{\"RelyingParty\":\"http://auth.xboxlive.com\",\"TokenType\":\"JWT\",\"Properties\":{\"AuthMethod\":\"RPS\",\"SiteName\":"
                      "\"user.auth.xboxlive.com\",\"RpsTicket\":\"" + std::string(pre) + access + "\"}}",
                      user, uhs, gtg, err);
        if (ok) break;
    }
    if (!ok) return false;
    std::string xsts, gamertag;
    if (!xbl_post("https://xsts.auth.xboxlive.com/xsts/authorize",
                  "{\"RelyingParty\":\"http://gssv.xboxlive.com/\",\"TokenType\":\"JWT\",\"Properties\":{\"SandboxId\":\"RETAIL\",\"UserTokens\":[\"" + user + "\"]}}",
                  xsts, uhs, gamertag, err))
        return false;
    std::string body;
    int s = 0;
    for (int attempt = 0; attempt < 4; ++attempt) // the service answers 5xx now and then
    {
        s = api_req("POST", std::string("https://") + kOffering + ".gssv-play-prod.xboxlive.com/v2/login/user",
                    "Content-Type: application/json\r\nx-gssv-client: XboxComBrowser\r\n",
                    "{\"token\":\"" + xsts + "\",\"offeringId\":\"" + kOffering + "\"}", body, 1 << 20);
        if (s == 200 || (s >= 400 && s < 500)) break;
        ::sleep(1u << attempt);
    }
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string gs = js(r, "gsToken");
    if (gs.empty())
    {
        cJSON_Delete(r);
        err = "xCloud HTTP " + std::to_string(s) + (s == 403 ? L(" (no Game Pass plan with cloud gaming, or not offered in this region)") : "");
        return false;
    }
    std::lock_guard<std::mutex> lk(st().mx);
    st().gs_token = gs;
    st().market = js(r, "market");
    st().gs_until = static_cast<long>(std::time(nullptr)) + std::atol(js(r, "durationInSeconds").c_str());
    const cJSON *regions = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "offeringSettings"), "regions");
    for (int i = 0; cJSON_IsArray(regions) && i < cJSON_GetArraySize(regions); ++i)
    {
        const cJSON *g = cJSON_GetArrayItem(regions, i);
        if (st().base_uri.empty() || cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(g, "isDefault")))
        {
            st().base_uri = js(g, "baseUri");
            st().region = js(g, "name");
        }
    }
    st().gamertag = gamertag;
    cJSON_Delete(r);
    log::add_secret(gs);
    PPL_I("xcloud", "login ok: market %s, region %s", st().market.c_str(), st().region.c_str());
    return !st().base_uri.empty();
}
inline std::string base()
{
    std::lock_guard<std::mutex> lk(st().mx);
    return st().base_uri;
}

// ------------------------------------------------------------------ library
// v10.02: the full library took 91 s to build (log #60: ~1600 titles + their catalogue pages) - it is kept 12 h on disk
inline std::string titles_cache(bool recent) { return std::string(dp("/data/ps_play/cache")) + (recent ? "/xcloud_recent.txt" : "/xcloud_all.txt"); }
inline bool titles_from_cache(bool recent, std::vector<Item> &out)
{
    struct stat st{};
    if (::stat(titles_cache(recent).c_str(), &st) != 0 || std::time(nullptr) - st.st_mtime > 12 * 3600) return false;
    FILE *f = std::fopen(titles_cache(recent).c_str(), "rb");
    if (!f) return false;
    char line[2048];
    while (std::fgets(line, sizeof line, f))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        const std::size_t a = l.find('\t'), b = a == std::string::npos ? a : l.find('\t', a + 1);
        if (b == std::string::npos) continue;
        Item it;
        it.id = l.substr(0, a);
        // v10.03 (log #70: games from the cache still opened the "Play / Test" page): every game plays directly
        if (it.id.rfind("xcstream:", 0) != 0) { const std::size_t c = it.id.rfind(':'); it.id = "xcstream:" + (c == std::string::npos ? it.id : it.id.substr(c + 1)); }
        it.title = l.substr(a + 1, b - a - 1);
        it.image = l.substr(b + 1);
        it.type = "Movie";
        it.section = recent ? L("Recently played") : L("Your games");
        it.folder = false;
        out.push_back(std::move(it));
    }
    std::fclose(f);
    return !out.empty();
}
inline bool titles(bool recent, std::vector<Item> &out, std::string &err)
{
    if (titles_from_cache(recent, out)) return true;
    std::vector<std::pair<std::string, std::string>> ids; // titleId, productId
    std::string ct, body;
    for (int page = 0; page < (recent ? 1 : 8); ++page)
    {
        std::string path = recent ? "/v2/titles/mru?mr=25" : "/v2/titles?mr=200";
        if (!ct.empty()) path += "&ct=" + urlenc(ct);
        const int s = api_req("GET", base() + path, gs_headers(), "", body, 8 << 20);
        if (s != 200) { err = "xCloud titles HTTP " + std::to_string(s); return false; }
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "results");
        for (int i = 0; cJSON_IsArray(res) && i < cJSON_GetArraySize(res); ++i)
        {
            const cJSON *t = cJSON_GetArrayItem(res, i);
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(t, "details");
            std::string pid = js(d, "productId");
            if (pid.empty()) { const cJSON *alt = cJSON_GetObjectItemCaseSensitive(d, "alternateProductIds"); if (cJSON_IsArray(alt) && cJSON_IsString(cJSON_GetArrayItem(alt, 0))) pid = cJSON_GetArrayItem(alt, 0)->valuestring; }
            if (!js(t, "titleId").empty()) ids.push_back({js(t, "titleId"), pid});
        }
        const std::string next = recent ? "" : js(r, "continuationToken");
        cJSON_Delete(r);
        if (next.empty() || next == ct) break;
        ct = next;
    }
    // names and posters from the store catalogue, 20 products a request
    std::map<std::string, std::pair<std::string, std::string>> meta; // productId -> name, image
    std::string market;
    { std::lock_guard<std::mutex> lk(st().mx); market = st().market.empty() ? "US" : st().market; }
    for (std::size_t i = 0; i < ids.size(); i += 20)
    {
        std::string list;
        for (std::size_t k = i; k < ids.size() && k < i + 20; ++k)
            if (!ids[k].second.empty()) list += (list.empty() ? "" : ",") + ids[k].second;
        if (list.empty()) continue;
        if (api_req("GET", "https://displaycatalog.mp.microsoft.com/v7.0/products?bigIds=" + list + "&market=" + market + "&languages=en-US", "", "", body, 8 << 20) != 200)
            continue;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *ps = cJSON_GetObjectItemCaseSensitive(r, "Products");
        for (int p = 0; cJSON_IsArray(ps) && p < cJSON_GetArraySize(ps); ++p)
        {
            const cJSON *pr = cJSON_GetArrayItem(ps, p);
            const cJSON *loc = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(pr, "LocalizedProperties"), 0);
            std::string img;
            for (const char *purpose : {"Poster", "BoxArt", "Tile"})
            {
                const cJSON *ims = cJSON_GetObjectItemCaseSensitive(loc, "Images");
                for (int m = 0; cJSON_IsArray(ims) && m < cJSON_GetArraySize(ims) && img.empty(); ++m)
                    if (js(cJSON_GetArrayItem(ims, m), "ImagePurpose") == purpose) img = js(cJSON_GetArrayItem(ims, m), "Uri");
                if (!img.empty()) break;
            }
            if (img.rfind("//", 0) == 0) img = "https:" + img;
            meta[js(pr, "ProductId")] = {js(loc, "ProductTitle"), img};
        }
        cJSON_Delete(r);
    }
    for (const auto &t : ids)
    {
        const auto m = meta.find(t.second);
        Item it;
        it.id = "xcstream:" + t.first; // v10.03: direct play - no intermediate page
        it.title = m != meta.end() && !m->second.first.empty() ? m->second.first : t.first;
        it.image = m != meta.end() ? m->second.second : "";
        it.type = "Movie"; // poster rows
        it.section = recent ? L("Recently played") : L("Your games"); // v10.02: grid like Shop
        it.folder = false; // v10.03: direct -> xcstream handler, no intermediate page
        out.push_back(std::move(it));
    }
    if (out.empty()) err = L("no games");
    else
    {
        ::mkdir(dp("/data/ps_play/cache"), 0777);
        if (FILE *f = std::fopen(titles_cache(recent).c_str(), "wb"))
        {
            for (const Item &it : out) std::fprintf(f, "%s\t%s\t%s\n", it.id.c_str(), it.title.c_str(), it.image.c_str());
            std::fclose(f);
        }
    }
    return !out.empty();
}

// ------------------------------------------------------------------ session (provisioning; the stream is phase 2)
inline std::string uuid4()
{
    unsigned char b[16];
    for (unsigned char &x : b) x = static_cast<unsigned char>(std::rand() & 0xFF);
    b[6] = static_cast<unsigned char>((b[6] & 0x0f) | 0x40);
    b[8] = static_cast<unsigned char>((b[8] & 0x3f) | 0x80);
    char id[40];
    std::snprintf(id, sizeof id, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                  b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return id;
}
// starts a cloud session for a title and waits until it is provisioned. keep = leave it running for the stream
// (session_url gets https://<region>/<sessionPath>); otherwise it is released. Returns "" when provisioned, else the error.
inline std::string provision_session(const std::string &title_id, bool keep, std::string *session_url = nullptr);
inline std::string provision(const std::string &title_id)
{
    const std::string e = provision_session(title_id, false);
    return e.empty() ? std::string(L("The cloud console is ready (provisioned): the video stream arrives with phase 2 of the native client")) : e;
}
inline void stop_session(const std::string &surl)
{
    std::string body;
    api_req("DELETE", surl, gs_headers(), "", body, 1 << 16);
}
inline std::string provision_session(const std::string &title_id, bool keep, std::string *session_url)
{
    std::string err;
    if (!login(err)) return err;
    std::string body;
    const std::string req = "{\"clientSessionId\":\"" + uuid4() + "\",\"titleId\":\"" + title_id + "\",\"systemUpdateGroup\":\"\","
                            "\"settings\":{\"nanoVersion\":\"V3;WebrtcTransport.dll\",\"enableTextToSpeech\":false,\"magnifier\":false,"
                            "\"highContrast\":0,\"locale\":\"en-US\",\"useIceConnection\":false,\"timezoneOffsetMinutes\":0,\"sdkType\":\"web\","
                            "\"osName\":\"windows\",\"enableOptionalDataCollection\":false},\"serverId\":\"\",\"fallbackRegionNames\":[]}";
    int s = api_req("POST", base() + "/v5/sessions/cloud/play", gs_headers(), req, body, 1 << 20);
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string path = js(r, "sessionPath");
    cJSON_Delete(r);
    if (path.empty()) return "xCloud session HTTP " + std::to_string(s);
    { std::lock_guard<std::mutex> lk(st().mx); st().session_path = path; }
    const std::string surl = base() + (path[0] == '/' ? "" : "/") + path;
    std::string state;
    bool connected = false;
    for (int i = 0; i < 180; ++i) // up to ~3 minutes (queues)
    {
        if (api_req("GET", surl + "/state", gs_headers(), "", body, 1 << 20) == 200)
        {
            cJSON *j = cJSON_Parse(body.c_str());
            state = js(j, "state");
            const std::string em = js(cJSON_GetObjectItemCaseSensitive(j, "errorDetails"), "message");
            cJSON_Delete(j);
            if (state == "Failed") { api_req("DELETE", surl, gs_headers(), "", body, 1 << 16); return "xCloud: " + (em.empty() ? state : em); }
            if (state == "ReadyToConnect" && !connected) // the transfer token lets the session use this account
            {
                std::string lpt, e2;
                if (!msa_refresh(kTransferScope, lpt, e2)) { api_req("DELETE", surl, gs_headers(), "", body, 1 << 16); return e2; }
                log::add_secret(lpt);
                api_req("POST", surl + "/connect", gs_headers(), "{\"userToken\":\"" + lpt + "\"}", body, 1 << 16);
                connected = true;
            }
            if (state == "Provisioned") break;
        }
        ::sleep(1);
    }
    PPL_I("xcloud", "session for %s: %s", title_id.c_str(), state.c_str());
    if (state != "Provisioned" || !keep)
    {
        api_req("DELETE", surl, gs_headers(), "", body, 1 << 16);
        std::lock_guard<std::mutex> lk(st().mx);
        st().session_path.clear();
    }
    if (state != "Provisioned") return "xCloud: " + (state.empty() ? std::string("no answer") : state);
    if (session_url) *session_url = surl;
    return "";
}

// ------------------------------------------------------------------ the tree
inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("xcloud");
    std::string body;
    if (node == "xc:signout") { cfg_save("xcloud", {}); std::lock_guard<std::mutex> lk(st().mx); st().gs_token.clear(); st().base_uri.clear(); return list("", out, err); }
    if (c["refresh_token"].empty())
    {
        if (node == "xc:poll" && !c["device_code"].empty())
        {
            post_form("https://login.live.com/oauth20_token.srf",
                      "client_id=" + std::string(kClientId) + "&device_code=" + form_enc(c["device_code"]) +
                          "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code", body);
            cJSON *r = cJSON_Parse(body.c_str());
            const std::string rt = js(r, "refresh_token"), e = js(r, "error");
            cJSON_Delete(r);
            if (rt.empty()) { err = e == "authorization_pending" ? L("code not entered yet: try again in a few seconds") : "Microsoft: " + e; return false; }
            c["refresh_token"] = rt;
            c.erase("device_code");
            cfg_save("xcloud", c);
            log::rescan_secrets();
            return list("", out, err);
        }
        post_form("https://login.live.com/oauth20_connect.srf",
                  "client_id=" + std::string(kClientId) + "&scope=" + form_enc(kScope) + "&response_type=device_code", body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string uc = js(r, "user_code"), dc = js(r, "device_code");
        std::string uri = js(r, "verification_uri");
        cJSON_Delete(r);
        if (dc.empty()) { err = L("could not get a code"); return false; }
        if (uri.empty()) uri = "https://www.microsoft.com/link";
        c["device_code"] = dc;
        cfg_save("xcloud", c);
        Item k = act_item("xc:poll", uc, uri); // v10.03: the full-screen sign-in (LoginCode)
        k.type = "LoginCode"; k.play = uri; k.image = "Xbox Cloud Gaming";
        out.push_back(std::move(k));
        return true;
    }
    if (!login(err)) return false;
    if (node.empty())
    {
        std::string gt, rg;
        { std::lock_guard<std::mutex> lk(st().mx); gt = st().gamertag; rg = st().region; }
        // v10.03: one Xbox-style page - Recently played and All your games as sections (L1/R1), the account at the end
        titles(true, out, err);
        std::string e2;
        titles(false, out, e2);
        for (Item &it : out) if (it.section.empty()) it.section = L("Your games");
        Item so = act_item("xc:signout", L("Sign out of Xbox"), gt.empty() ? rg : gt + "  \xC2\xB7  " + rg);
        so.section = L("Account");
        out.push_back(std::move(so));
        if (out.size() > 1) err.clear();
        return true;
    }
    if (node == "xc:recent" || node == "xc:all") return titles(node == "xc:recent", out, err);
    if (node.rfind("xc:title:", 0) == 0)
    {
        const std::string tid = node.substr(9);
        out.push_back(act_item("xcstream:" + tid, L("Play"), L("Starts a console in the cloud and streams it here")));
        out.push_back(act_item("xc:play:" + tid, L("Test the cloud console only"), L("Provisions it and releases it, without the stream")));
        return true;
    }
    if (node.rfind("xc:play:", 0) == 0)
    {
        out.push_back(act_item("", provision(node.substr(8))));
        return true;
    }
    err = "unknown node";
    return false;
}

} // namespace xc
} // namespace ms
} // namespace psplay
