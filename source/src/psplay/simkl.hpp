// PS Play v10.02 - Simkl: PIN login, built-in Stremio addon "simkl:" (Plan to watch / Watching / Completed),
// scrobbling (same body format as Trakt). Needs the user's own Simkl app (simkl.com/settings/developer):
// only its client id is entered. Config: /data/ps_play/config/simkl.cfg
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
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace psplay
{
namespace simkl
{

inline const char *cfg_path() { return "/data/ps_play/config/simkl.cfg"; }
static const char *kApi = "https://api.simkl.com";

struct Config
{
    std::string client_id, access;
    bool logged() const { return !client_id.empty() && !access.empty(); }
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
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
            if (s.rfind("client_id=", 0) == 0) c.client_id = s.substr(10);
            else if (s.rfind("access_token=", 0) == 0) c.access = s.substr(13);
        }
        std::fclose(f);
    }
    if (c.client_id.empty()) c.client_id = keys::kSimklClientId; // v10.02: PS Play's own app
    return c;
}
inline bool save(const Config &c)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    FILE *f = std::fopen(dp(cfg_path()), "wb");
    if (!f) return false;
    std::fprintf(f, "client_id=%s\naccess_token=%s\n", c.client_id.c_str(), c.access.c_str());
    std::fclose(f);
    return true;
}
inline std::string headers(const Config &c)
{
    std::string h = "Content-Type: application/json\r\nsimkl-api-key: " + c.client_id + "\r\n";
    if (!c.access.empty()) h += "Authorization: Bearer " + c.access + "\r\n";
    return h;
}
inline std::string js(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
    if (cJSON_IsNumber(v)) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v->valuedouble); return b; }
    return "";
}

class Login
{
  public:
    enum : int { idle = 0, asking = 1, code = 2, ok = 3, failed = 4 };
    Login() { ::pthread_mutex_init(&mx_, nullptr); }
    void start(const Config &c)
    {
        if (state_ == asking || state_ == code) return;
        cfg_ = c;
        state_ = asking;
        if (!spawn_worker("simkl_login", &Login::thunk, this)) fail(L("thread not started"));
    }
    int state() const { return state_; }
    std::string user_code() const { ::pthread_mutex_lock(&mx_); std::string s = code_; ::pthread_mutex_unlock(&mx_); return s; }
    std::string url() const { ::pthread_mutex_lock(&mx_); std::string s = url_; ::pthread_mutex_unlock(&mx_); return s; }
    std::string error() const { ::pthread_mutex_lock(&mx_); std::string s = err_; ::pthread_mutex_unlock(&mx_); return s; }
    void reset() { if (state_ == ok || state_ == failed) state_ = idle; }

  private:
    void fail(const std::string &e) { ::pthread_mutex_lock(&mx_); err_ = e; ::pthread_mutex_unlock(&mx_); state_ = failed; }
    static void *thunk(void *p) { static_cast<Login *>(p)->run(); return nullptr; }
    // v10.02: AUTH V2 - OAuth 2.0 device authorization (POST /oauth2/device, then poll POST /oauth2/token)
    void run()
    {
        std::string body;
        const std::string form = "Content-Type: application/x-www-form-urlencoded\r\nsimkl-api-key: " + cfg_.client_id + "\r\n";
        const int st = api_req("POST", std::string(kApi) + "/oauth2/device", form, "client_id=" + cfg_.client_id, body);
        cJSON *r = cJSON_Parse(body.c_str());
        const std::string uc = js(r, "user_code"), dc = js(r, "device_code");
        int interval = std::atoi(js(r, "interval").c_str()), expires = std::atoi(js(r, "expires_in").c_str());
        ::pthread_mutex_lock(&mx_);
        code_ = uc;
        url_ = js(r, "verification_uri_complete").empty() ? (js(r, "verification_uri").empty() ? std::string("https://simkl.com/pin") : js(r, "verification_uri"))
                                                           : js(r, "verification_uri_complete");
        ::pthread_mutex_unlock(&mx_);
        cJSON_Delete(r);
        if (uc.empty() || dc.empty()) { fail(L("could not get a code (HTTP ") + std::to_string(st) + ")"); return; }
        state_ = code;
        if (interval < 1) interval = 5;
        if (expires < 60) expires = 900;
        for (int w = 0; w < expires; w += interval)
        {
            ::sleep(static_cast<unsigned>(interval));
            api_req("POST", std::string(kApi) + "/oauth2/token", form,
                    "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code=" + dc + "&client_id=" + cfg_.client_id, body);
            cJSON *k = cJSON_Parse(body.c_str());
            const std::string tok = js(k, "access_token"), e = js(k, "error");
            cJSON_Delete(k);
            if (!tok.empty())
            {
                cfg_.access = tok;
                if (save(cfg_)) { PPL_I("simkl", "signed in"); state_ = ok; }
                else fail(L("could not save"));
                return;
            }
            if (e == "slow_down") interval += 5;
            else if (e == "expired_token" || e == "access_denied") { fail(e == "access_denied" ? L("access denied") : L("code expired")); return; }
        }
        fail(L("code expired"));
    }
    Config cfg_;
    mutable pthread_mutex_t mx_;
    volatile int state_ = idle;
    std::string code_, url_, err_;
};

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
    "{\"id\":\"psplay.simkl\",\"version\":\"1.0.0\",\"name\":\"Simkl\",\"resources\":[\"catalog\"],"
    "\"types\":[\"movie\",\"series\"],\"idPrefixes\":[\"tt\"],\"catalogs\":["
    "{\"type\":\"movie\",\"id\":\"simkl_plantowatch\",\"name\":\"Plan to watch\"},"
    "{\"type\":\"series\",\"id\":\"simkl_plantowatch\",\"name\":\"Plan to watch\"},"
    "{\"type\":\"series\",\"id\":\"simkl_watching\",\"name\":\"Watching\"},"
    "{\"type\":\"movie\",\"id\":\"simkl_completed\",\"name\":\"Completed\"},"
    "{\"type\":\"series\",\"id\":\"simkl_completed\",\"name\":\"Completed\"}]}";

// "simkl:/manifest.json", "simkl:/catalog/<type>/simkl_<status>[/skip=N].json"
inline bool serve(const std::string &url, std::string &out)
{
    const std::string path = url.substr(url.find(':') + 1);
    if (path == "/manifest.json") { out = kManifest; return true; }
    if (path.rfind("/catalog/", 0) != 0) return false;
    if (path.find("/skip=") != std::string::npos) { out = "{\"metas\":[]}"; return true; } // one page holds the whole list
    const bool movie = path.rfind("/catalog/movie/", 0) == 0;
    const std::size_t a = path.find("simkl_");
    if (a == std::string::npos) return false;
    std::string status = path.substr(a + 6);
    if (status.size() > 5) status.resize(status.size() - 5); // ".json"
    const Config c = load();
    if (!c.logged()) { out = "{\"metas\":[]}"; return true; }
    std::string body;
    const int st = api_req("GET", std::string(kApi) + "/sync/all-items/" + (movie ? "movies/" : "shows/") + status,
                           headers(c), "", body, 16 << 20);
    if (st != 200) { PPL_W("simkl", "all-items %s -> HTTP %d", status.c_str(), st); return false; }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, movie ? "movies" : "shows");
    out = "{\"metas\":[";
    int n = 0;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(arr, i), movie ? "movie" : "show");
        const std::string imdb = js(cJSON_GetObjectItemCaseSensitive(m, "ids"), "imdb");
        if (imdb.rfind("tt", 0) != 0) continue;
        out += std::string(n++ ? "," : "") + "{\"id\":\"" + imdb + "\",\"type\":\"" + (movie ? "movie" : "series") +
               "\",\"name\":\"" + esc(js(m, "title")) + "\",\"releaseInfo\":\"" + js(m, "year") +
               "\",\"poster\":\"https://images.metahub.space/poster/medium/" + imdb + "/img\"}";
    }
    cJSON_Delete(root);
    out += "]}";
    return true;
}

struct ScrobbleJob { std::string action, id, type; double progress; };
inline void *scrobble_thunk(void *p)
{
    ScrobbleJob *j = static_cast<ScrobbleJob *>(p);
    const Config c = load();
    if (c.logged())
    {
        char prog[32];
        std::snprintf(prog, sizeof prog, "%.2f", j->progress < 0 ? 0.0 : j->progress > 100 ? 100.0 : j->progress);
        const std::size_t a = j->id.find(':');
        std::string pl;
        if (j->type == "series" && a != std::string::npos)
        {
            const std::size_t b = j->id.find(':', a + 1);
            const int se = std::atoi(j->id.c_str() + a + 1), ep = b == std::string::npos ? 1 : std::atoi(j->id.c_str() + b + 1);
            pl = "{\"show\":{\"ids\":{\"imdb\":\"" + j->id.substr(0, a) + "\"}},\"episode\":{\"season\":" + std::to_string(se) +
                 ",\"number\":" + std::to_string(ep) + "},\"progress\":" + prog + "}";
        }
        else
            pl = "{\"movie\":{\"ids\":{\"imdb\":\"" + j->id.substr(0, a) + "\"}},\"progress\":" + prog + "}";
        std::string body;
        const int st = api_req("POST", std::string(kApi) + "/scrobble/" + j->action, headers(c), pl, body);
        PPL_I("simkl", "scrobble %s %s %s%% -> HTTP %d", j->action.c_str(), j->id.c_str(), prog, st);
    }
    delete j;
    return nullptr;
}
inline void scrobble(const std::string &action, const std::string &id, const std::string &type, double progress)
{
    if (id.rfind("tt", 0) != 0 || !load().logged()) return;
    auto *j = new ScrobbleJob{action, id, type, progress};
    if (!spawn_worker("simkl_scrobble", &scrobble_thunk, j)) delete j;
}

} // namespace simkl
} // namespace psplay
