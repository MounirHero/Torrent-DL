// PS Play v10.02 - music scrobbling to Last.fm and ListenBrainz.
//  * Last.fm: the user's own API account (last.fm/api/account/create) "API_KEY:SECRET", then a mobile session
//    from "user:password" (auth.getMobileSession). Config: /data/ps_play/config/lastfm.cfg
//  * ListenBrainz: the user token from listenbrainz.org/settings. Config: /data/ps_play/config/listenbrainz.cfg
// now_playing() at the start of a track, scrobble() once it has played long enough (half of it or 4 minutes).
// Every call runs on its own short worker thread.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/app_keys.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <sys/stat.h>

extern "C" int mbedtls_md5_ret(const unsigned char *input, size_t ilen, unsigned char output[16]);

namespace psplay
{
namespace scrobble
{

inline std::string read_cfg_raw(const char *path, const char *key);
inline std::string read_cfg(const char *path, const char *key)
{
    std::string v = read_cfg_raw(path, key);
    if (v.empty() && std::strstr(path, "lastfm.cfg")) // v10.02: PS Play's own Last.fm API account
    {
        if (std::strcmp(key, "api_key") == 0) return keys::kLastfmApiKey;
        if (std::strcmp(key, "secret") == 0) return keys::kLastfmSecret;
    }
    return v;
}
inline std::string read_cfg_raw(const char *path, const char *key)
{
    std::string v;
    if (FILE *f = std::fopen(dp(path), "rb"))
    {
        char ln[512];
        const std::string k = std::string(key) + "=";
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.rfind(k, 0) == 0) v = s.substr(k.size());
        }
        std::fclose(f);
    }
    return v;
}
inline void write_cfg(const char *path, const std::map<std::string, std::string> &kv)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen(dp(path), "wb"))
    {
        for (const auto &e : kv) std::fprintf(f, "%s=%s\n", e.first.c_str(), e.second.c_str());
        std::fclose(f);
    }
}
inline std::string enc(const std::string &s)
{
    std::string o;
    char b[4];
    for (unsigned char c : s)
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
        else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
    return o;
}
inline std::string jesc(const std::string &s)
{
    std::string o;
    for (char c : s)
    {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o;
}

// ------------------------------------------------------------------ Last.fm
static const char *kLfmCfg = "/data/ps_play/config/lastfm.cfg";
inline bool lfm_ready() { return !read_cfg(kLfmCfg, "session").empty(); }

inline std::string md5_hex(const std::string &s)
{
    unsigned char d[16];
    mbedtls_md5_ret(reinterpret_cast<const unsigned char *>(s.data()), s.size(), d);
    static const char *h = "0123456789abcdef";
    std::string o;
    for (unsigned char c : d) { o += h[c >> 4]; o += h[c & 15]; }
    return o;
}
// signed POST (params sorted by name, api_sig = md5(k1v1k2v2...secret))
inline int lfm_call(std::map<std::string, std::string> p, const std::string &secret, std::string &body)
{
    std::string sig;
    for (const auto &e : p) sig += e.first + e.second;
    p["api_sig"] = md5_hex(sig + secret);
    p["format"] = "json";
    std::string form;
    for (const auto &e : p) form += (form.empty() ? "" : "&") + e.first + "=" + enc(e.second);
    return api_req("POST", "https://ws.audioscrobbler.com/2.0/", "Content-Type: application/x-www-form-urlencoded\r\n", form, body);
}
// "user:password" -> session key; returns an error message or ""
inline std::string lfm_login(const std::string &user, const std::string &pass)
{
    const std::string key = read_cfg(kLfmCfg, "api_key"), secret = read_cfg(kLfmCfg, "secret");
    if (key.empty() || secret.empty()) return "manca API_KEY:SECRET";
    std::string body;
    const int st = lfm_call({{"method", "auth.getMobileSession"}, {"api_key", key}, {"username", user}, {"password", pass}}, secret, body);
    cJSON *r = cJSON_Parse(body.c_str());
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "session"), "key");
    const std::string sk = cJSON_IsString(s) ? s->valuestring : "";
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(r, "message");
    const std::string msg = cJSON_IsString(m) ? m->valuestring : "";
    cJSON_Delete(r);
    if (sk.empty()) return msg.empty() ? "HTTP " + std::to_string(st) : msg;
    write_cfg(kLfmCfg, {{"api_key", key}, {"secret", secret}, {"session", sk}, {"user", user}});
    return "";
}

// ------------------------------------------------------------------ ListenBrainz
static const char *kLbCfg = "/data/ps_play/config/listenbrainz.cfg";
inline bool lb_ready() { return !read_cfg(kLbCfg, "token").empty(); }

// ------------------------------------------------------------------ both
struct Job
{
    bool now; // true = now playing, false = scrobble
    std::string artist, title, album;
    long when;
};
inline void *thunk(void *p)
{
    Job *j = static_cast<Job *>(p);
    std::string body;
    const std::string sk = read_cfg(kLfmCfg, "session");
    if (!sk.empty())
    {
        std::map<std::string, std::string> q = {{"api_key", read_cfg(kLfmCfg, "api_key")}, {"sk", sk}, {"artist", j->artist}, {"track", j->title}};
        if (!j->album.empty()) q["album"] = j->album;
        if (j->now) q["method"] = "track.updateNowPlaying";
        else { q["method"] = "track.scrobble"; q["timestamp"] = std::to_string(j->when); }
        const int st = lfm_call(q, read_cfg(kLfmCfg, "secret"), body);
        PPL_I("scrobble", "last.fm %s %s - %s -> HTTP %d", j->now ? "now" : "scrobble", j->artist.c_str(), j->title.c_str(), st);
    }
    const std::string tok = read_cfg(kLbCfg, "token");
    if (!tok.empty())
    {
        std::string meta = "{\"artist_name\":\"" + jesc(j->artist) + "\",\"track_name\":\"" + jesc(j->title) + "\"" +
                           (j->album.empty() ? "" : ",\"release_name\":\"" + jesc(j->album) + "\"") +
                           ",\"additional_info\":{\"media_player\":\"PS Play\",\"submission_client\":\"PS Play\"}}";
        const std::string pl = j->now ? "{\"listen_type\":\"playing_now\",\"payload\":[{\"track_metadata\":" + meta + "}]}"
                                      : "{\"listen_type\":\"single\",\"payload\":[{\"listened_at\":" + std::to_string(j->when) +
                                            ",\"track_metadata\":" + meta + "}]}";
        const int st = api_req("POST", "https://api.listenbrainz.org/1/submit-listens",
                               "Content-Type: application/json\r\nAuthorization: Token " + tok + "\r\n", pl, body);
        PPL_I("scrobble", "listenbrainz %s %s - %s -> HTTP %d", j->now ? "now" : "listen", j->artist.c_str(), j->title.c_str(), st);
    }
    delete j;
    return nullptr;
}
inline void send(bool now, const std::string &artist, const std::string &title, const std::string &album, long when)
{
    if (artist.empty() || title.empty() || (!lfm_ready() && !lb_ready())) return;
    auto *j = new Job{now, artist, title, album, when};
    if (!spawn_worker("scrobble", &thunk, j)) delete j;
}

// tracks what plays: start() when a track begins, tick() every frame with the position, stop() when it ends
class Tracker
{
  public:
    void start(const std::string &artist, const std::string &title, const std::string &album)
    {
        stop();
        artist_ = artist; title_ = title; album_ = album;
        started_ = static_cast<long>(std::time(nullptr));
        max_pos_ = dur_ = 0.0;
        sent_ = false;
        send(true, artist_, title_, album_, started_);
    }
    void tick(double pos, double dur)
    {
        if (title_.empty()) return;
        max_pos_ = std::max(max_pos_, pos);
        if (dur > 1.0) dur_ = dur;
        if (!sent_ && dur_ > 30.0 && max_pos_ >= std::min(dur_ * 0.5, 240.0))
        {
            sent_ = true;
            send(false, artist_, title_, album_, started_);
        }
    }
    void stop() { title_.clear(); }
    bool active() const { return !title_.empty(); }

  private:
    std::string artist_, title_, album_;
    long started_ = 0;
    double max_pos_ = 0.0, dur_ = 0.0;
    bool sent_ = false;
};

} // namespace scrobble
} // namespace psplay
