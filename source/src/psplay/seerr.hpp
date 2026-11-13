// PS Play v10.02 - Jellyseerr / Overseerr: from a Stremio title page, ask the user's media server to add it.
// Config: /data/ps_play/config/seerr.cfg  (url=http://server:5055, key=<Settings > General > API key>)
// The title is found with /api/v1/search (name), matched by year and type, then POST /api/v1/request.
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#include <string>
#include <sys/stat.h>

namespace psplay
{
namespace seerr
{

inline const char *cfg_path() { return "/data/ps_play/config/seerr.cfg"; }
struct Config
{
    std::string url, key;
    bool ok() const { return !url.empty() && !key.empty(); }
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
            if (s.rfind("url=", 0) == 0) c.url = s.substr(4);
            else if (s.rfind("key=", 0) == 0) c.key = s.substr(4);
        }
        std::fclose(f);
    }
    while (!c.url.empty() && c.url.back() == '/') c.url.pop_back();
    if (!c.url.empty() && c.url.rfind("http", 0) != 0) c.url = "http://" + c.url;
    return c;
}
inline bool save(const Config &c)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    FILE *f = std::fopen(dp(cfg_path()), "wb");
    if (!f) return false;
    std::fprintf(f, "url=%s\nkey=%s\n", c.url.c_str(), c.key.c_str());
    std::fclose(f);
    return true;
}
inline std::string enc(const std::string &s)
{
    std::string o;
    char b[4];
    for (unsigned char ch : s)
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') o += static_cast<char>(ch);
        else { std::snprintf(b, sizeof b, "%%%02X", ch); o += b; }
    return o;
}
inline std::string js(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
    if (cJSON_IsNumber(v)) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v->valuedouble); return b; }
    return "";
}

// result message for the UI (empty while running)
class Requester
{
  public:
    Requester() { ::pthread_mutex_init(&mx_, nullptr); }
    void start(const std::string &name, const std::string &year, bool series)
    {
        if (busy_) return;
        busy_ = true;
        auto *j = new Job{this, name, year, series};
        if (!spawn_worker("seerr", &Requester::thunk, j)) { delete j; busy_ = false; }
    }
    bool busy() const { return busy_; }
    bool take(std::string &msg)
    {
        ::pthread_mutex_lock(&mx_);
        const bool has = !msg_.empty();
        if (has) { msg = msg_; msg_.clear(); }
        ::pthread_mutex_unlock(&mx_);
        return has;
    }

  private:
    struct Job { Requester *self; std::string name, year; bool series; };
    static void *thunk(void *p)
    {
        Job *j = static_cast<Job *>(p);
        const std::string m = run(j->name, j->year, j->series);
        ::pthread_mutex_lock(&j->self->mx_);
        j->self->msg_ = m;
        j->self->busy_ = false;
        ::pthread_mutex_unlock(&j->self->mx_);
        delete j;
        return nullptr;
    }
    static std::string run(const std::string &name, const std::string &year, bool series)
    {
        const Config c = load();
        if (!c.ok()) return L("Jellyseerr not set up");
        const std::string hdr = "Content-Type: application/json\r\nX-Api-Key: " + c.key + "\r\n";
        std::string body;
        int st = api_req("GET", c.url + "/api/v1/search?page=1&query=" + enc(name), hdr, "", body);
        if (st == 401 || st == 403) return L("API key rejected");
        if (st != 200) return st <= 0 ? L("server not reachable") : "ricerca HTTP " + std::to_string(st);
        cJSON *root = cJSON_Parse(body.c_str());
        const cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "results");
        std::string id, title, status;
        const std::string want = series ? "tv" : "movie";
        for (int pass = 0; pass < 2 && id.empty(); ++pass) // first an exact year match, then the first of the right type
            for (int i = 0; cJSON_IsArray(res) && i < cJSON_GetArraySize(res); ++i)
            {
                const cJSON *x = cJSON_GetArrayItem(res, i);
                if (js(x, "mediaType") != want) continue;
                const std::string date = js(x, series ? "firstAirDate" : "releaseDate");
                if (pass == 0 && !year.empty() && date.rfind(year.substr(0, 4), 0) != 0) continue;
                id = js(x, "id");
                title = js(x, series ? "name" : "title");
                status = js(cJSON_GetObjectItemCaseSensitive(x, "mediaInfo"), "status");
                break;
            }
        cJSON_Delete(root);
        if (id.empty()) return "\"" + name + L("\" not found on Jellyseerr");
        if (status == "5") return title + L(" is already on the server");
        if (status == "2" || status == "3") return title + L(" was already requested");
        const std::string pl = series ? "{\"mediaType\":\"tv\",\"mediaId\":" + id + ",\"seasons\":\"all\"}"
                                      : "{\"mediaType\":\"movie\",\"mediaId\":" + id + "}";
        st = api_req("POST", c.url + "/api/v1/request", hdr, pl, body);
        PPL_I("seerr", "request %s %s -> HTTP %d", want.c_str(), id.c_str(), st);
        if (st == 201 || st == 200) return "Richiesta inviata: " + title;
        if (st == 409) return title + L(" was already requested");
        return L("request not accepted (HTTP ") + std::to_string(st) + ")";
    }
    pthread_mutex_t mx_;
    volatile bool busy_ = false;
    std::string msg_;
};

} // namespace seerr
} // namespace psplay
