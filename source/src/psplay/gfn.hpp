// PS Play v10.02 - GeForce NOW (kind "gfn"), step 1: NVIDIA sign-in and the catalog, with the endpoints and identifiers
// OpenNOW-PS5 uses (third_party/opennow, GPL-3.0-or-later). Streaming (session + WebRTC) is step 2.
//   ""            sign-in rows, or the catalog (Your library first, then the whole catalog)
//   gfn:login     ask NVIDIA for a code (device authorization): go to the address on a phone and enter the code
//   gfn:poll      after signing in on the phone: get the tokens
//   gfn:logout    forget the tokens
//   gfn:g:<id>    a game (variant id)
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/i18n.hpp"
#include "psplay/paths.hpp"
#include "psplay/secret.hpp" // v10.03

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <ctime>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{
namespace gfn
{
inline constexpr const char *kClientId = "q61ddeJrVt7O90Nl-P-N7I36yctih4Ml6FyXLrb6j-U";
inline constexpr const char *kIdp = "PDiAhv2kJTFeQ7WOPqiQ2tRZ7lGhR2X11dXvM4TZSxg";

struct Cfg { std::string device, device_code, access, refresh, id; };
inline std::string cfg_path() { return std::string(dp("/data/ps_play/config")) + "/gfn.cfg"; }
inline Cfg load()
{
    Cfg c;
    if (FILE *f = std::fopen(cfg_path().c_str(), "rb"))
    {
        // v1.004 (log #72: signed out at every start): NVIDIA's tokens are long JWTs and, sealed, a line can pass 16 KB -
        // a fixed fgets buffer cut it, the integrity check failed, open() gave "" and every field after it shifted.
        // Whole lines now, any length.
        std::string *slot[] = {&c.device, &c.device_code, &c.access, &c.refresh, &c.id};
        for (std::string *s : slot)
        {
            s->clear();
            int ch;
            bool any = false;
            while ((ch = std::fgetc(f)) != EOF) { any = true; if (ch == '\n') break; if (ch != '\r') s->push_back(static_cast<char>(ch)); }
            if (!any) break;
        }
        std::fclose(f);
        const std::size_t sealed_access = c.access.size();
        for (std::string *x : {&c.device_code, &c.access, &c.refresh, &c.id}) *x = secret::open(*x); // v10.03
        static bool told = false;
        if (!told) { told = true; PPL_I("gfn", "saved sign-in: access %zu B (sealed %zu B), refresh %zu B, id %zu B", c.access.size(), sealed_access, c.refresh.size(), c.id.size()); }
    }
    if (c.device.size() != 36) // a random UUID, kept: NVIDIA ties the login to the device
    {
        char u[40];
        std::srand(static_cast<unsigned>(std::time(nullptr)) ^ static_cast<unsigned>(::getpid()));
        std::snprintf(u, sizeof u, "%08x-%04x-4%03x-%04x-%04x%08x", std::rand(), std::rand() & 0xffff, std::rand() & 0xfff,
                      (std::rand() & 0x3fff) | 0x8000, std::rand() & 0xffff, std::rand());
        c.device = u;
    }
    return c;
}
inline void save(const Cfg &c)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen(cfg_path().c_str(), "wb"))
    {
        std::fprintf(f, "%s\n%s\n%s\n%s\n%s\n", c.device.c_str(), secret::seal(c.device_code).c_str(), secret::seal(c.access).c_str(),
                     secret::seal(c.refresh).c_str(), secret::seal(c.id).c_str()); // v10.03: encrypted
        std::fclose(f);
    }
}
inline std::string form(const std::string &s) { return urlenc(s); }
// v1.005 b39: since NVIDIA's 2026-10-27 CloudMatch change the streamer is chosen from these HEADERS (not the body's
// GSStreamerType): a NATIVE / NVIDIA-CLASSIC identity is given a legacy RTSP endpoint (rtsps://host:322/...) that a WebRTC
// client cannot use. The web client's identity (as OpenNOW's fix) gets a WebRTC signaling endpoint.
inline std::string cloud_headers(const Cfg &c)
{
    return "Authorization: GFNJWT " + c.id + "\r\nnv-client-id: ec7e38d4-03af-4b58-b131-cfb0495903ab\r\nnv-client-type: BROWSER\r\n"
           "nv-client-streamer: WEBRTC\r\nnv-client-version: 2.0.89.154\r\n"
           "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130.0.0.0 Safari/537.36\r\n"
           "Origin: https://play.geforcenow.com\r\nx-device-id: " + c.device + "\r\n";
    // b42 (OpenNOW-Switch issue 47, working on a real Switch): a plain Chrome UA and no native client identity
    // (x-nv-client-identity GFN-PC/BifrostClientSDK), or no WebRTC streamer joins the signaling (our 504s)
}
inline bool take_tokens(Cfg &c, const std::string &body)
{
    cJSON *j = cJSON_Parse(body.c_str());
    const std::string access = js(j, "access_token"), refresh = js(j, "refresh_token"), id = js(j, "id_token");
    cJSON_Delete(j);
    if (access.empty()) return false;
    c.access = access;
    if (!refresh.empty()) c.refresh = refresh;
    c.id = id.empty() ? access : id;
    c.device_code.clear();
    save(c);
    return true;
}
inline bool refresh_tokens(Cfg &c)
{
    if (c.refresh.empty()) return false;
    std::string body;
    const int st = api_req("POST", "https://login.nvidia.com/token", "Content-Type: application/x-www-form-urlencoded\r\n",
                           "grant_type=refresh_token&refresh_token=" + form(c.refresh) + "&client_id=" + kClientId, body, 1 << 20);
    return st == 200 && take_tokens(c, body);
}
inline bool catalog(Cfg &c, std::vector<Item> &out, std::string &err, bool retried = false)
{
    std::string body, base;
    if (api_req("GET", "https://pcs.geforcenow.com/v1/serviceUrls", "", "", body, 1 << 20) == 200)
    {
        cJSON *j = cJSON_Parse(body.c_str());
        const cJSON *eps = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "gfnServiceInfo"), "gfnServiceEndpoints");
        const cJSON *e;
        cJSON_ArrayForEach(e, eps) if (js(e, "idpId") == kIdp) { base = js(e, "streamingServiceUrl"); break; }
        cJSON_Delete(j);
    }
    if (base.empty()) { err = L("GeForce NOW servers not reachable"); return false; }
    if (base.back() != '/') base += '/';
    std::string vpc = "GFN-PC";
    const int si = api_req("GET", base + "v2/serverInfo", cloud_headers(c), "", body, 1 << 20);
    if (si == 401 && !retried && refresh_tokens(c)) return catalog(c, out, err, true);
    if (si == 200)
    {
        cJSON *j = cJSON_Parse(body.c_str());
        const std::string v = js(cJSON_GetObjectItemCaseSensitive(j, "requestStatus"), "serverId");
        cJSON_Delete(j);
        if (!v.empty()) vpc = v;
    }
    static const char *kFields = "pageInfo{hasNextPage endCursor}items{id title images{GAME_BOX_ART KEY_ART HERO_IMAGE TV_BANNER} variants{id appStore gfn{status library{status}}}}";
    auto query = [&](const char *order, bool library, const char *section) {
        std::string q = std::string("query GetFilterBrowseResults($vpcId:String!,$locale:String!,$fetchCount:Int!,$cursor:String!,$filters:AppFilterFields!)"
                                    "{apps(vpcId:$vpcId,language:$locale,orderBy:\\\"") + order + "\\\",first:$fetchCount,after:$cursor,filters:$filters){" + kFields + "}}";
        const std::string filters = library ? "{\"variants\":{\"gfn\":{\"library\":{\"status\":{\"notEquals\":\"NOT_OWNED\"}}}}}" : "{}";
        const std::string payload = "{\"query\":\"" + q + "\",\"variables\":{\"vpcId\":\"" + vpc + "\",\"locale\":\"en_US\",\"fetchCount\":80,\"cursor\":\"\",\"filters\":" + filters + "}}";
        std::string b;
        const int st = api_req("POST", "https://games.geforce.com/graphql", cloud_headers(c) + "Content-Type: application/json\r\n", payload, b, 8 << 20);
        if (st != 200) return st;
        cJSON *j = cJSON_Parse(b.c_str());
        const cJSON *items = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "data"), "apps"), "items");
        for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i)
        {
            const cJSON *a = cJSON_GetArrayItem(items, i);
            const cJSON *img = cJSON_GetObjectItemCaseSensitive(a, "images");
            const cJSON *v0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(a, "variants"), 0);
            Item it;
            const cJSON *vid = cJSON_GetObjectItemCaseSensitive(v0, "id");
            it.id = "gfn:g:" + (cJSON_IsString(vid) ? std::string(vid->valuestring) : std::to_string(static_cast<long long>(cJSON_IsNumber(vid) ? vid->valuedouble : 0)));
            it.title = js(a, "title");
            it.sub = js(v0, "appStore");
            it.image = js(img, "GAME_BOX_ART");
            if (it.image.empty()) it.image = js(img, "TV_BANNER");
            if (!it.image.empty() && it.image.rfind("http", 0) != 0) it.image = "https://img.nvidiagrid.net/apps/" + it.image;
            it.type = "Movie";
            it.folder = true;
            it.section = L(section);
            out.push_back(std::move(it));
        }
        cJSON_Delete(j);
        return 200;
    };
    const int s1 = query("variants.gfn.library.lastPlayedDate:DESC,computedValues.libraryAddedDate:DESC,sortName:ASC", true, "Your library");
    if (s1 == 401 && !retried && refresh_tokens(c)) { out.clear(); return catalog(c, out, err, true); }
    const int s2 = query("itemMetadata.relevance:DESC,sortName:ASC", false, "Catalog");
    if (out.empty() && !retried && refresh_tokens(c)) return catalog(c, out, err, true); // v10.03: an expired sign-in (log #65:
                                                                                       // only "Sign out", the token was hours old)
    if (out.empty()) // still nothing: the sign-in is no longer valid - sign in again
    {
        out.push_back(act_item("gfn:login", L("Sign in to GeForce NOW again"), "GeForce NOW HTTP " + std::to_string(s1) + " / " + std::to_string(s2)));
        return true;
    }
    Item lo = act_item("gfn:logout", L("Sign out of GeForce NOW"));
    lo.section = L("Account");
    out.push_back(std::move(lo));
    return true;
}

// ---- v10.02 step 2a: the game session (as OpenNOW cloud.cpp): request a seat, follow the queue, stop it
// v10.03: the session as data, for the in-page flow (no list pages while the server is searched / queued / prepared)
struct SessState { int status = -1, queue = -1; std::string id, sig; };
inline std::mutex &sess_mx() { static std::mutex m; return m; }
inline SessState &sess_state() { static SessState s; return s; }
inline std::string sess_path() { return std::string(dp("/data/ps_play/config")) + "/gfn_session.cfg"; } // base \n id \n signaling
inline std::string service_base()
{
    std::string body, base;
    if (api_req("GET", "https://pcs.geforcenow.com/v1/serviceUrls", "", "", body, 1 << 20) == 200)
    {
        cJSON *j = cJSON_Parse(body.c_str());
        const cJSON *e;
        cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "gfnServiceInfo"), "gfnServiceEndpoints"))
            if (js(e, "idpId") == kIdp) { base = js(e, "streamingServiceUrl"); break; }
        cJSON_Delete(j);
    }
    if (!base.empty() && base.back() != '/') base += '/';
    return base;
}
inline int session_status(const cJSON *s)
{
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(s, "status");
    if (cJSON_IsNumber(st)) return static_cast<int>(st->valuedouble);
    const std::string t = cJSON_IsString(st) ? st->valuestring : "";
    if (t == "queued") return 0;
    if (t == "provisioning" || t == "initializing" || t == "setup" || t == "launching") return 1;
    if (t == "ready" || t == "active") return 2;
    if (t == "streaming" || t == "playing") return 3;
    if (t == "resuming") return 6;
    if (t == "finished") return 7;
    return -1;
}
inline void session_items(const std::string &body, const std::string &base, std::vector<Item> &out, std::string &err)
{
    cJSON *j = cJSON_Parse(body.c_str());
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(j, "session");
    if (!s) s = j;
    const std::string id = js(s, "sessionId");
    const int st = session_status(s);
    int queue = -1;
    for (const cJSON *q : {cJSON_GetObjectItemCaseSensitive(s, "queuePosition"),
                           cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(s, "seatSetupInfo"), "queuePosition")})
        if (cJSON_IsNumber(q)) { queue = static_cast<int>(q->valuedouble); break; }
    std::string sig = js(s, "signalingUrl");
    std::string media_ip = js(s, "serverIp");
    if (sig.empty())
    {
        const cJSON *c;
        cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(s, "connectionInfo"))
        {
            const cJSON *u = cJSON_GetObjectItemCaseSensitive(c, "usage");
            if (cJSON_IsNumber(u) && static_cast<int>(u->valuedouble) == 14)
            {
                const std::string res = js(c, "resourcePath"), ip = js(c, "ip");
                const cJSON *pt = cJSON_GetObjectItemCaseSensitive(c, "port");   // v1.005 b41: the entry's own port (OpenNOW: keep it)
                const std::string port = cJSON_IsNumber(pt) && pt->valuedouble > 0 ? std::to_string(static_cast<int>(pt->valuedouble)) : "443";
                if (res.rfind("rtsp", 0) == 0 || res.rfind("wss", 0) == 0) sig = res;
                else if (!ip.empty()) sig = "wss://" + ip + ":" + port + "/nvst/";
                break;
            }
        }
    }
    // v10.03 (log #69: ready with "rtsps://77-111-249-146.cloudmatchbeta.nvidiagrid.net:322" - our stream wants a WebSocket):
    // as OpenNOW's signalingAddress(), rtsp(s)://<host>[:port] -> wss://<host>/nvst/, https:// -> wss://
    if (sig.rfind("rtsps://", 0) == 0 || sig.rfind("rtsp://", 0) == 0)
    {
        std::string host = sig.substr(sig.find("://") + 3);
        host = host.substr(0, host.find_first_of(":/"));
        if (!host.empty()) sig = "wss://" + host + "/nvst/";
    }
    else if (sig.rfind("https://", 0) == 0) sig = "wss://" + sig.substr(8);
    PPL_I("gfn", "session %s: status %d, queue %d, signaling %s", id.c_str(), st, queue, sig.empty() ? "-" : sig.c_str()); // v10.03
    {   // v1.005 b41: every connectionInfo entry once ready (phase 1 got "504 Gateway Time-out": which entry is the signaling one)
        static std::string logged;
        const cJSON *ci = cJSON_GetObjectItemCaseSensitive(s, "connectionInfo");
        if (st == 2 && ci && logged != id)
        {
            logged = id;
            char *txt = cJSON_PrintUnformatted(ci);
            if (txt) { PPL_I("gfn", "connectionInfo: %.1800s", txt); cJSON_free(txt); }
        }
    }
    { std::lock_guard<std::mutex> lk(sess_mx()); sess_state() = SessState{st, queue, id, sig}; }
    cJSON_Delete(j);
    if (id.empty()) { err = L("GeForce NOW did not start a session"); return; }
    if (FILE *f = std::fopen(sess_path().c_str(), "wb")) { std::fprintf(f, "%s\n%s\n%s\n%s\n", base.c_str(), id.c_str(), sig.c_str(), media_ip.c_str()); std::fclose(f); }
    std::string line;
    if (st == 7) line = L("The session ended");
    else if (st == 2 || st == 3) line = L("Your game is ready on NVIDIA's server");
    else if (queue > 0) line = std::string(L("In the queue: position ")) + std::to_string(queue);
    else line = L("Preparing the server...");
    out.push_back(act_item("gfn:st", line, L("Choose to refresh")));
    if ((st == 2 || st == 3) && !sig.empty())
        out.push_back(act_item("gfn:stream", L("PLAY NOW: connect the stream"), L("Hold the touchpad for a second to leave")));
    out.push_back(act_item("gfn:stop", L("End the session (free the server)")));
}
inline bool session_start(Cfg &c, const std::string &variant, const std::string &title, std::vector<Item> &out, std::string &err)
{
    const std::string base = service_base();
    if (base.empty()) { err = L("GeForce NOW servers not reachable"); return false; }
    cJSON *root = cJSON_CreateObject();
    cJSON *req = cJSON_AddObjectToObject(root, "sessionRequestData");
    cJSON_AddNumberToObject(req, "userAge", 25);
    cJSON_AddNumberToObject(req, "appId", std::atof(variant.c_str()));
    cJSON_AddStringToObject(req, "internalTitle", title.c_str());
    for (const char *k : {"parentSessionId", "clientDisplayHdrCapabilities", "partnerCustomData", "networkTestSessionId"}) cJSON_AddNullToObject(req, k);
    cJSON_AddStringToObject(req, "clientIdentification", "GFN-PC");
    cJSON_AddStringToObject(req, "deviceHashId", c.device.c_str());
    cJSON_AddStringToObject(req, "clientVersion", "30.0");
    cJSON_AddStringToObject(req, "clientPlatformName", "browser");   // b42: the web client (issue 47)
    cJSON_AddStringToObject(req, "sdkVersion", "1.0");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(req, "availableSupportedControllers"), cJSON_CreateNumber(2));
    cJSON_AddNumberToObject(req, "preferredController", 2);
    cJSON_AddBoolToObject(req, "useOps", 1);
    cJSON_AddBoolToObject(req, "accountLinked", 1);
    cJSON_AddBoolToObject(req, "secureRTSPSupported", 0);
    cJSON_AddBoolToObject(req, "enablePersistingInGameSettings", 1);
    cJSON_AddNumberToObject(req, "streamerVersion", 1);
    cJSON_AddNumberToObject(req, "audioMode", 2);
    cJSON_AddNumberToObject(req, "sdrHdrMode", 0);
    cJSON_AddNumberToObject(req, "surroundAudioInfo", 0);
    cJSON_AddNumberToObject(req, "remoteControllersBitmap", 1);
    cJSON_AddNumberToObject(req, "enhancedStreamMode", 1);
    cJSON_AddNumberToObject(req, "appLaunchMode", 1);   // b42: 1 = the web client (2 untested with BROWSER)
    cJSON_AddNumberToObject(req, "clientTimezoneOffset", 0);
    cJSON *f = cJSON_AddObjectToObject(req, "requestedStreamingFeatures");
    for (const char *k : {"reflex", "cloudGsync", "enabledL4S", "trueHdr", "fallbackToLogicalResolution", "vsync"}) cJSON_AddBoolToObject(f, k, 0);
    for (const char *k : {"mouseMovementFlags", "supportedHidDevices", "profile", "chromaFormat", "prefilterMode", "prefilterSharpness",
                          "prefilterNoiseReduction", "hudStreamingMode", "hdrColorSpace", "bitDepth"}) cJSON_AddNumberToObject(f, k, 0);
    cJSON_AddNullToObject(f, "hidDevices");
    cJSON_AddNumberToObject(f, "sdrColorSpace", 2);
    cJSON_AddNumberToObject(f, "maxBitrateKbps", 25000);
    cJSON_AddNumberToObject(f, "codec", 1); // H.264
    cJSON_AddNumberToObject(f, "audioChannelCount", 2);
    cJSON *dl = cJSON_AddObjectToObject(f, "dlssOverrides");
    for (const char *k : {"srMode", "srModel", "rrModel", "fgMode", "fgModel"}) cJSON_AddNumberToObject(dl, k, 0);
    cJSON_AddNumberToObject(dl, "srScale", 100);
    cJSON *meta = cJSON_AddArrayToObject(req, "metaData");
    char sub[40];
    std::snprintf(sub, sizeof sub, "%08x-%04x-4%03x-a%03x-%012llx", std::rand(), std::rand() & 0xffff, std::rand() & 0xfff, std::rand() & 0xfff,
                  static_cast<unsigned long long>(std::rand()) * 65536ull + static_cast<unsigned>(std::rand() & 0xffff));
    const char *mk[] = {"SubSessionId", "wssignaling", "GSStreamerType", "surroundAudioInfo"}, *mv[] = {sub, "1", "WebRTC", "2"};
    for (int i = 0; i < 4; ++i) { cJSON *m = cJSON_CreateObject(); cJSON_AddStringToObject(m, "key", mk[i]); cJSON_AddStringToObject(m, "value", mv[i]); cJSON_AddItemToArray(meta, m); }
    cJSON *mon = cJSON_CreateObject();
    cJSON_AddItemToArray(cJSON_AddArrayToObject(req, "clientRequestMonitorSettings"), mon);
    for (const char *k : {"monitorId", "positionX", "positionY"}) cJSON_AddNumberToObject(mon, k, 0);
    cJSON_AddNumberToObject(mon, "widthInPixels", 1920);
    cJSON_AddNumberToObject(mon, "heightInPixels", 1080);
    cJSON_AddNumberToObject(mon, "framesPerSecond", 60);
    cJSON_AddNumberToObject(mon, "dpi", 96);
    cJSON_AddNullToObject(mon, "displayData");
    cJSON_AddNullToObject(mon, "hdr10PlusGamingData");
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    std::string resp;
    const int st = api_req("POST", base + "v2/session?keyboardLayout=en-US_qwerty&languageCode=en_US",
                           cloud_headers(c) + "Content-Type: application/json\r\n", body ? body : "{}", resp, 1 << 20);
    std::free(body);
    if (st == 401 && refresh_tokens(c)) return session_start(c, variant, title, out, err);
    PPL_I("gfn", "new session: HTTP %d %s", st, resp.substr(0, 300).c_str()); // v10.03
    if (st == 403 && ::access(sess_path().c_str(), F_OK) == 0) // v10.03 (log #67): a session of ours is still running
    {
        out.push_back(act_item("gfn:st", L("A GeForce NOW session is already running"), L("Choose to see it (and play it)")));
        out.push_back(act_item("gfn:stop", L("End it, then start this game")));
        return true;
    }
    if (st < 200 || st >= 300) { err = "GeForce NOW HTTP " + std::to_string(st) + (resp.size() < 300 ? ": " + resp : ""); return false; }
    session_items(resp, base, out, err);
    return err.empty();
}
inline bool session_follow(Cfg &c, bool stop, std::vector<Item> &out, std::string &err)
{
    std::string base, id, sig;
    if (FILE *f = std::fopen(sess_path().c_str(), "rb"))
    {
        char ln[2048];
        std::string *slot[] = {&base, &id, &sig};
        for (std::string *x : slot) { if (!std::fgets(ln, sizeof ln, f)) break; *x = ln; while (!x->empty() && (x->back() == '\n' || x->back() == '\r')) x->pop_back(); }
        std::fclose(f);
    }
    if (base.empty() || id.empty()) { err = L("no GeForce NOW session"); return false; }
    std::string resp;
    if (stop)
    {
        api_req("DELETE", base + "v2/session/" + id, cloud_headers(c), "", resp, 1 << 20);
        ::unlink(sess_path().c_str());
        out.push_back(act_item("gfn:home", L("Session ended")));
        return true;
    }
    const int st = api_req("GET", base + "v2/session/" + id, cloud_headers(c), "", resp, 1 << 20);
    if (st == 401 && refresh_tokens(c)) return session_follow(c, false, out, err);
    if (st != 200) { err = "GeForce NOW HTTP " + std::to_string(st); return false; }
    session_items(resp, base, out, err);
    return err.empty();
}
inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    Cfg c = load();
    if (node == "gfn:logout") { ::unlink(cfg_path().c_str()); return list("", out, err); }
    if (node == "gfn:login")
    {
        std::string body;
        const int st = api_req("POST", "https://login.nvidia.com/device/authorize", "Content-Type: application/x-www-form-urlencoded\r\nx-device-id: " + c.device + "\r\n",
                               std::string("client_id=") + kClientId + "&scope=openid%20consent%20email%20tk_client%20age&device_id=" + form(c.device) +
                                   "&display_name=PS%20Play&idp_id=" + kIdp, body, 1 << 20);
        cJSON *j = cJSON_Parse(body.c_str());
        const std::string code = js(j, "user_code"), uri = js(j, "verification_uri"), full = js(j, "verification_uri_complete");
        c.device_code = js(j, "device_code");
        cJSON_Delete(j);
        if (st != 200 || code.empty() || c.device_code.empty()) { err = "NVIDIA HTTP " + std::to_string(st); return false; }
        save(c);
        Item k = act_item("gfn:poll", code, uri); // v10.03: the full-screen sign-in (type LoginCode): code, address, QR
        k.type = "LoginCode";
        k.play = full.empty() ? uri : full;   // what the QR opens
        k.image = "NVIDIA GeForce NOW";
        out.push_back(std::move(k));
        return true;
    }
    if (node == "gfn:poll")
    {
        if (c.device_code.empty()) return list("gfn:login", out, err);
        std::string body;
        const int st = api_req("POST", "https://login.nvidia.com/token", "Content-Type: application/x-www-form-urlencoded\r\n",
                               "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code=" + form(c.device_code) + "&client_id=" + kClientId,
                               body, 1 << 20);
        if (st == 200 && take_tokens(c, body)) return list("", out, err);
        out.push_back(act_item("gfn:poll", L("Not signed in yet: finish on the phone, then choose this row again")));
        out.push_back(act_item("gfn:login", L("Get a new code")));
        return true;
    }
    if (node.rfind("gfn:g:", 0) == 0) // a game: start a session on NVIDIA's servers
    {
        out.push_back(act_item("gfn:play:" + node.substr(6), L("Start on GeForce NOW"), L("Requests a server; you may wait in a queue")));
        return true;
    }
    if (node.rfind("gfn:play:", 0) == 0) return session_start(c, node.substr(9), "", out, err);
    if (node == "gfn:st") return session_follow(c, false, out, err);
    if (node == "gfn:stop") return session_follow(c, true, out, err);
    if (c.access.empty())
    {
        out.push_back(act_item("gfn:login", L("Sign in to GeForce NOW"), L("With a code on your phone (NVIDIA account)")));
        return true;
    }
    return catalog(c, out, err);
}
} // namespace gfn
} // namespace ms
} // namespace psplay

namespace psplay { namespace ms { namespace gfn {
// v10.03: the in-page flow used by the GeForce NOW page (a worker thread calls these; the page shows the state)
inline bool flow_start(const std::string &variant, std::string &err)
{
    Cfg c = load();
    std::vector<Item> o;
    { std::lock_guard<std::mutex> lk(sess_mx()); sess_state() = SessState{}; }
    if (!session_start(c, variant, "", o, err)) return false;
    if (!o.empty() && o.front().id == "gfn:st" && sess_state().id.empty()) // 403: one of ours is still running - end it, start again
    {
        std::vector<Item> o2;
        std::string e2;
        session_follow(c, true, o2, e2);
        o.clear();
        if (!session_start(c, variant, "", o, err)) return false;
    }
    return !sess_state().id.empty();
}
inline bool flow_poll(std::string &err)
{
    Cfg c = load();
    std::vector<Item> o;
    return session_follow(c, false, o, err);
}
inline void flow_stop()
{
    Cfg c = load();
    std::vector<Item> o;
    std::string e;
    session_follow(c, true, o, e);
    std::lock_guard<std::mutex> lk(sess_mx());
    sess_state() = SessState{};
}
}}} // namespace psplay::ms::gfn
