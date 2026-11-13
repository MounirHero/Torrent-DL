// PS Play v10.02 - synced lyrics from LRCLIB (lrclib.net, free, no key).
// /api/get with artist + title (+ album, duration) and, when that misses, /api/search; "[mm:ss.xx] text" lines are
// parsed into (seconds, text). Plain lyrics (no timing) are kept as untimed lines (time < 0).
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#include <string>
#include <utility>
#include <vector>

namespace psplay
{
namespace lyrics
{

using Lines = std::vector<std::pair<double, std::string>>;

inline std::string enc(const std::string &s)
{
    std::string o;
    char b[4];
    for (unsigned char c : s)
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
        else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
    return o;
}

inline Lines parse(const std::string &synced, const std::string &plain)
{
    Lines out;
    std::size_t p = 0;
    while (p < synced.size())
    {
        std::size_t e = synced.find('\n', p);
        if (e == std::string::npos) e = synced.size();
        std::string ln = synced.substr(p, e - p);
        p = e + 1;
        int mm = 0;
        double ss = 0.0;
        if (ln.size() > 9 && ln[0] == '[' && std::sscanf(ln.c_str(), "[%d:%lf]", &mm, &ss) == 2)
        {
            const std::size_t rb = ln.find(']');
            std::string text = ln.substr(rb + 1);
            while (!text.empty() && (text.front() == ' ')) text.erase(text.begin());
            while (!text.empty() && (text.back() == '\r' || text.back() == ' ')) text.pop_back();
            out.push_back({mm * 60.0 + ss, text});
        }
    }
    if (out.empty())
    {
        p = 0;
        while (p < plain.size())
        {
            std::size_t e = plain.find('\n', p);
            if (e == std::string::npos) e = plain.size();
            std::string t = plain.substr(p, e - p);
            while (!t.empty() && t.back() == '\r') t.pop_back();
            out.push_back({-1.0, t});
            p = e + 1;
        }
    }
    return out;
}

class Fetcher
{
  public:
    Fetcher() { ::pthread_mutex_init(&mx_, nullptr); }
    // a new request replaces the previous one (its late answer is dropped)
    void start(const std::string &artist, const std::string &title, const std::string &album, double duration)
    {
        ::pthread_mutex_lock(&mx_);
        ++gen_;
        lines_.clear();
        ready_ = false;
        ::pthread_mutex_unlock(&mx_);
        if (title.empty()) return;
        auto *j = new Job{this, artist, title, album, duration, gen_};
        if (!spawn_worker("lyrics", &Fetcher::thunk, j)) delete j;
    }
    void clear() { start("", "", "", 0.0); }
    // copy of the lines once they arrived (true = changed since the last call)
    bool take(Lines &out)
    {
        ::pthread_mutex_lock(&mx_);
        const bool r = ready_;
        if (r) { out = lines_; ready_ = false; }
        ::pthread_mutex_unlock(&mx_);
        return r;
    }

  private:
    struct Job { Fetcher *self; std::string artist, title, album; double duration; int gen; };
    static void *thunk(void *p)
    {
        Job *j = static_cast<Job *>(p);
        std::string body, synced, plain;
        std::string url = "https://lrclib.net/api/get?track_name=" + enc(j->title) + "&artist_name=" + enc(j->artist);
        if (!j->album.empty()) url += "&album_name=" + enc(j->album);
        if (j->duration > 1.0) url += "&duration=" + std::to_string(static_cast<int>(j->duration + 0.5));
        if (!j->artist.empty() && http_get(url, body, 1 << 20) == 200)
        {
            cJSON *r = cJSON_Parse(body.c_str());
            const cJSON *s = cJSON_GetObjectItemCaseSensitive(r, "syncedLyrics"), *pl = cJSON_GetObjectItemCaseSensitive(r, "plainLyrics");
            if (cJSON_IsString(s)) synced = s->valuestring;
            if (cJSON_IsString(pl)) plain = pl->valuestring;
            cJSON_Delete(r);
        }
        if (synced.empty() && plain.empty()) // fuzzy search: the first result with synced lyrics wins
        {
            body.clear();
            if (http_get("https://lrclib.net/api/search?q=" + enc(j->artist + " " + j->title), body, 2 << 20) == 200)
            {
                cJSON *arr = cJSON_Parse(body.c_str());
                for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && synced.empty(); ++i)
                {
                    const cJSON *x = cJSON_GetArrayItem(arr, i);
                    const cJSON *s = cJSON_GetObjectItemCaseSensitive(x, "syncedLyrics"), *pl = cJSON_GetObjectItemCaseSensitive(x, "plainLyrics");
                    if (cJSON_IsString(s)) synced = s->valuestring;
                    if (plain.empty() && cJSON_IsString(pl)) plain = pl->valuestring;
                }
                cJSON_Delete(arr);
            }
        }
        Lines lines = parse(synced, plain);
        PPL_I("lyrics", "%s - %s: %zu lines (%s)", j->artist.c_str(), j->title.c_str(), lines.size(),
              synced.empty() ? (plain.empty() ? "none" : "plain") : "synced");
        ::pthread_mutex_lock(&j->self->mx_);
        if (j->gen == j->self->gen_)
        {
            j->self->lines_ = std::move(lines);
            j->self->ready_ = true;
        }
        ::pthread_mutex_unlock(&j->self->mx_);
        delete j;
        return nullptr;
    }
    pthread_mutex_t mx_;
    int gen_ = 0;
    bool ready_ = false;
    Lines lines_;
};

} // namespace lyrics
} // namespace psplay
