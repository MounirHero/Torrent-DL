// PS Play v10.02 - Trakt.tv
//  * login with the device flow (code shown on the console, entered at trakt.tv/activate on the phone)
//  * a built-in Stremio "addon" (base "trakt:") whose catalogs are the user's watchlists, recommendations
//    and the trending/popular lists, answered locally in Stremio format: the PS Play Stremio page shows
//    them like any other addon, and the sources come from the user's source addons (IMDb ids)
//  * scrobbling: start / stop with the progress, so Trakt marks movies and episodes as watched (>= 80%)
// The Trakt API needs an API app of the user's own (trakt.tv/oauth/applications, redirect uri
// urn:ietf:wg:oauth:2.0:oob): its client id and secret are entered once as "ID:SECRET".
// Config: /data/ps_play/config/trakt.cfg
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/app_keys.hpp"
#include "psplay/net.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace psplay
{
namespace trakt
{

inline const char *cfg_path() { return "/data/ps_play/config/trakt.cfg"; }
static const char *kApi = "https://api.trakt.tv";

struct Config
{
    std::string client_id, client_secret, access, refresh;
    bool has_app() const { return !client_id.empty(); } // v10.02: PKCE apps have no secret
    bool logged() const { return has_app() && !access.empty(); }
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
            const std::size_t eq = s.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string k = s.substr(0, eq), v = s.substr(eq + 1);
            if (k == "client_id") c.client_id = v;
            else if (k == "client_secret") c.client_secret = v;
            else if (k == "access_token") c.access = v;
            else if (k == "refresh_token") c.refresh = v;
        }
        std::fclose(f);
    }
    if (c.client_id.empty()) c.client_id = keys::kTraktClientId; // v10.02: PS Play's own app
    return c;
}

inline bool save(const Config &c)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    FILE *f = std::fopen(dp(cfg_path()), "wb");
    if (!f)
        return false;
    std::fprintf(f, "client_id=%s\nclient_secret=%s\naccess_token=%s\nrefresh_token=%s\n", c.client_id.c_str(),
                 c.client_secret.c_str(), c.access.c_str(), c.refresh.c_str());
    std::fclose(f);
    return true;
}

inline std::string headers(const Config &c, bool auth)
{
    std::string h = "Content-Type: application/json\r\ntrakt-api-version: 2\r\ntrakt-api-key: " + c.client_id + "\r\n";
    if (auth && !c.access.empty())
        h += "Authorization: Bearer " + c.access + "\r\n";
    return h;
}

inline std::string js(const cJSON *o, const char *k)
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

// new access token from the refresh token (Trakt tokens last 3 months)
inline bool refresh(Config &c)
{
    if (c.refresh.empty())
        return false;
    std::string body;
    const std::string pl = "{\"refresh_token\":\"" + c.refresh + "\",\"client_id\":\"" + c.client_id + "\"" +
                           (c.client_secret.empty() ? std::string() : ",\"client_secret\":\"" + c.client_secret + "\"") +
                           ",\"redirect_uri\":\"urn:ietf:wg:oauth:2.0:oob\",\"grant_type\":\"refresh_token\"}";
    if (api_req("POST", std::string(kApi) + "/oauth/token", headers(c, false), pl, body) != 200)
        return false;
    cJSON *r = cJSON_Parse(body.c_str());
    const std::string a = js(r, "access_token"), rf = js(r, "refresh_token");
    cJSON_Delete(r);
    if (a.empty())
        return false;
    c.access = a;
    if (!rf.empty())
        c.refresh = rf;
    save(c);
    PPL_I("trakt", "token refreshed");
    return true;
}

// authenticated request, refreshing the token once on 401
inline int call(Config &c, const char *method, const std::string &path, const std::string &payload, std::string &body)
{
    int st = api_req(method, std::string(kApi) + path, headers(c, true), payload, body, 8 << 20);
    if (st == 401 && refresh(c))
        st = api_req(method, std::string(kApi) + path, headers(c, true), payload, body, 8 << 20);
    return st;
}

// ------------------------------------------------------------------ v10.02: sign-in with PKCE (the app has no secret)
// authorize_url() -> QR on the console; the user approves on the phone and Trakt shows a code; exchange(code).
extern "C" int mbedtls_sha256_ret(const unsigned char *input, size_t ilen, unsigned char output[32], int is224);
inline std::string pkce_b64url(const unsigned char *d, std::size_t n)
{
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o;
    int val = 0, bits = -6;
    for (std::size_t i = 0; i < n; ++i) { val = (val << 8) + d[i]; bits += 8; while (bits >= 0) { o += t[(val >> bits) & 63]; bits -= 6; } }
    if (bits > -6) o += t[((val << 8) >> (bits + 8)) & 63];
    return o;
}
inline std::string verifier_path() { return std::string(dp("/data/ps_play/config")) + "/trakt.pkce"; }
inline std::string authorize_url()
{
    static const char *al = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    std::srand(static_cast<unsigned>(std::time(nullptr)) * 2246822519u);
    std::string v;
    for (int i = 0; i < 64; ++i) v += al[std::rand() % 66];
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen(verifier_path().c_str(), "wb")) { std::fputs(v.c_str(), f); std::fclose(f); }
    unsigned char h[32];
    mbedtls_sha256_ret(reinterpret_cast<const unsigned char *>(v.data()), v.size(), h, 0);
    return "https://trakt.tv/oauth/authorize?response_type=code&client_id=" + load().client_id +
           "&redirect_uri=urn%3Aietf%3Awg%3Aoauth%3A2.0%3Aoob&code_challenge_method=S256&code_challenge=" + pkce_b64url(h, 32);
}
// returns "" on success, else the error
inline std::string exchange(const std::string &code)
{
    Config c = load();
    std::string v;
    if (FILE *f = std::fopen(verifier_path().c_str(), "rb")) { char b[128] = {0}; std::fgets(b, sizeof b, f); v = b; std::fclose(f); }
    if (v.empty()) return L("open the sign-in QR first");
    std::string code_t = code;
    while (!code_t.empty() && code_t.back() == ' ') code_t.pop_back();
    std::string body;
    const std::string pl = "{\"code\":\"" + code_t + "\",\"client_id\":\"" + c.client_id + "\"" +
                           (c.client_secret.empty() ? std::string() : ",\"client_secret\":\"" + c.client_secret + "\"") +
                           ",\"redirect_uri\":\"urn:ietf:wg:oauth:2.0:oob\",\"grant_type\":\"authorization_code\",\"code_verifier\":\"" + v + "\"}";
    const int st = api_req("POST", std::string(kApi) + "/oauth/token", headers(c, false), pl, body);
    cJSON *r = cJSON_Parse(body.c_str());
    c.access = js(r, "access_token");
    c.refresh = js(r, "refresh_token");
    const std::string e = js(r, "error_description");
    cJSON_Delete(r);
    if (c.access.empty()) return e.empty() ? L("invalid code (HTTP ") + std::to_string(st) + ")" : e;
    save(c);
    ::unlink(verifier_path().c_str());
    PPL_I("trakt", "signed in (PKCE)");
    return "";
}
// the exchange runs on a worker; the UI polls state()
class Login
{
  public:
    enum : int { idle = 0, asking = 1, code = 2, ok = 3, failed = 4 };
    Login() { ::pthread_mutex_init(&mx_, nullptr); }
    void start_code(const std::string &c)
    {
        if (state_ == asking) return;
        code_ = c;
        state_ = asking;
        if (!spawn_worker("trakt_login", &Login::thunk, this)) fail(L("thread not started"));
    }
    int state() const { return state_; }
    std::string user_code() const { return ""; }
    std::string url() const { return ""; }
    std::string error() const { ::pthread_mutex_lock(&mx_); std::string s = err_; ::pthread_mutex_unlock(&mx_); return s; }
    void reset() { if (state_ == ok || state_ == failed) state_ = idle; }

  private:
    void fail(const std::string &e) { ::pthread_mutex_lock(&mx_); err_ = e; ::pthread_mutex_unlock(&mx_); state_ = failed; }
    static void *thunk(void *p) { static_cast<Login *>(p)->run(); return nullptr; }
    void run()
    {
        const std::string e = exchange(code_);
        if (e.empty()) state_ = ok;
        else fail(e);
    }
    std::string code_;
    mutable pthread_mutex_t mx_;
    volatile int state_ = idle;
    std::string err_;
};

// ------------------------------------------------------------------ built-in Stremio addon
inline std::string esc(const std::string &s)
{
    std::string o;
    for (char ch : s)
    {
        if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
        else if (static_cast<unsigned char>(ch) < 0x20) o += ' ';
        else o += ch;
    }
    return o;
}

inline const char *kManifest =
    "{\"id\":\"psplay.trakt\",\"version\":\"1.0.0\",\"name\":\"Trakt\",\"resources\":[\"catalog\"],"
    "\"types\":[\"movie\",\"series\"],\"idPrefixes\":[\"tt\"],\"catalogs\":["
    "{\"type\":\"movie\",\"id\":\"trakt_watchlist\",\"name\":\"Watchlist\"},"
    "{\"type\":\"series\",\"id\":\"trakt_watchlist\",\"name\":\"Watchlist\"},"
    "{\"type\":\"movie\",\"id\":\"trakt_recommended\",\"name\":\"Recommended\"},"
    "{\"type\":\"series\",\"id\":\"trakt_recommended\",\"name\":\"Recommended\"},"
    "{\"type\":\"movie\",\"id\":\"trakt_trending\",\"name\":\"Trending\"},"
    "{\"type\":\"series\",\"id\":\"trakt_trending\",\"name\":\"Trending\"},"
    "{\"type\":\"movie\",\"id\":\"trakt_popular\",\"name\":\"Popular\"},"
    "{\"type\":\"series\",\"id\":\"trakt_popular\",\"name\":\"Popular\"},"
    "{\"type\":\"movie\",\"id\":\"trakt_anticipated\",\"name\":\"Anticipated\"},"
    "{\"type\":\"series\",\"id\":\"trakt_anticipated\",\"name\":\"Anticipated\"}]}";

// "trakt:/manifest.json", "trakt:/catalog/<type>/<id>.json", "trakt:/catalog/<type>/<id>/skip=N.json"
inline bool serve(const std::string &url, std::string &out)
{
    const std::string path = url.substr(url.find(':') + 1);
    if (path == "/manifest.json")
    {
        out = kManifest;
        return true;
    }
    if (path.rfind("/catalog/", 0) != 0)
        return false;
    std::string rest = path.substr(9); // <type>/<id>[/skip=N].json
    if (rest.size() > 5 && rest.compare(rest.size() - 5, 5, ".json") == 0)
        rest.resize(rest.size() - 5);
    const std::size_t s1 = rest.find('/');
    if (s1 == std::string::npos)
        return false;
    const std::string type = rest.substr(0, s1);
    std::string id = rest.substr(s1 + 1);
    int skip = 0;
    if (const std::size_t sk = id.find("/skip="); sk != std::string::npos)
    {
        skip = std::atoi(id.c_str() + sk + 6);
        id.resize(sk);
    }
    const bool movie = type == "movie";
    const std::string plural = movie ? "movies" : "shows", key = movie ? "movie" : "show";
    const int page = skip / 50 + 1;
    std::string api;
    bool needs_auth = false;
    if (id == "trakt_watchlist") { api = "/sync/watchlist/" + plural + "/added?limit=100&page=" + std::to_string(page); needs_auth = true; }
    else if (id == "trakt_recommended") { api = "/recommendations/" + plural + "?limit=50&ignore_collected=true"; needs_auth = true; if (page > 1) { out = "{\"metas\":[]}"; return true; } }
    else if (id == "trakt_trending") api = "/" + plural + "/trending?limit=50&page=" + std::to_string(page);
    else if (id == "trakt_popular") api = "/" + plural + "/popular?limit=50&page=" + std::to_string(page);
    else if (id == "trakt_anticipated") api = "/" + plural + "/anticipated?limit=50&page=" + std::to_string(page);
    else return false;
    Config c = load();
    if (needs_auth && !c.logged())
    {
        out = "{\"metas\":[]}";
        return true;
    }
    std::string body;
    const int st = call(c, "GET", api, "", body);
    if (st != 200)
    {
        PPL_W("trakt", "%s -> HTTP %d", api.c_str(), st);
        return false;
    }
    cJSON *arr = cJSON_Parse(body.c_str());
    out = "{\"metas\":[";
    int n = 0;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(x, key.c_str()); // wrapped (watchlist, trending, anticipated)
        if (!m) m = x;                                                      // plain (popular, recommendations)
        const std::string imdb = js(cJSON_GetObjectItemCaseSensitive(m, "ids"), "imdb");
        if (imdb.rfind("tt", 0) != 0)
            continue; // no IMDb id: the source addons could not find it
        const std::string title = js(m, "title"), year = js(m, "year");
        out += std::string(n++ ? "," : "") + "{\"id\":\"" + imdb + "\",\"type\":\"" + type + "\",\"name\":\"" + esc(title) +
               "\",\"releaseInfo\":\"" + year + "\",\"poster\":\"https://images.metahub.space/poster/medium/" + imdb +
               "/img\",\"background\":\"https://images.metahub.space/background/medium/" + imdb + "/img\"}";
    }
    cJSON_Delete(arr);
    out += "]}";
    return true;
}

// ------------------------------------------------------------------ scrobble (fire and forget)
// video id: "tt123" (movie) or "tt123:S:E" (episode); action: "start" | "pause" | "stop"; progress 0..100
struct ScrobbleJob
{
    std::string action, id, type;
    double progress;
};
inline void *scrobble_thunk(void *p)
{
    ScrobbleJob *j = static_cast<ScrobbleJob *>(p);
    Config c = load();
    if (c.logged())
    {
        std::string body, pl;
        char prog[32];
        std::snprintf(prog, sizeof prog, "%.2f", j->progress < 0 ? 0.0 : j->progress > 100 ? 100.0 : j->progress);
        const std::size_t a = j->id.find(':');
        if (j->type == "series" && a != std::string::npos)
        {
            const std::size_t b = j->id.find(':', a + 1);
            const std::string show = j->id.substr(0, a);
            const std::string se = j->id.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
            const std::string ep = b == std::string::npos ? "1" : j->id.substr(b + 1);
            pl = "{\"show\":{\"ids\":{\"imdb\":\"" + show + "\"}},\"episode\":{\"season\":" + std::to_string(std::atoi(se.c_str())) +
                 ",\"number\":" + std::to_string(std::atoi(ep.c_str())) + "},\"progress\":" + prog + "}";
        }
        else
            pl = "{\"movie\":{\"ids\":{\"imdb\":\"" + j->id.substr(0, a) + "\"}},\"progress\":" + prog + "}";
        const int st = call(c, "POST", "/scrobble/" + j->action, pl, body);
        PPL_I("trakt", "scrobble %s %s %s%% -> HTTP %d", j->action.c_str(), j->id.c_str(), prog, st);
    }
    delete j;
    return nullptr;
}
inline void scrobble(const std::string &action, const std::string &id, const std::string &type, double progress)
{
    if (id.rfind("tt", 0) != 0 || !load().logged())
        return;
    auto *j = new ScrobbleJob{action, id, type, progress};
    if (!spawn_worker("trakt_scrobble", &scrobble_thunk, j))
        delete j;
}

} // namespace trakt
} // namespace psplay
