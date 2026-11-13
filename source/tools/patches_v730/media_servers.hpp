// PS Play Native GL v7.30 - client dei media server: Jellyfin, Emby, Xtream Codes, Kodi.
// Tutto il lavoro di rete gira in un thread di background: l'interfaccia chiede "login" o
// "elenca questo nodo" e riceve i risultati senza mai attendere.
// Ogni servizio espone un albero uniforme di cartelle (librerie, categorie, serie, stagioni)
// e voci riproducibili (URL diretto per il player).
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{

struct Account
{
    std::string kind, url, user, pass, token, uid;
};

struct Item
{
    std::string id, title, sub, image, play;
    bool folder = false;
};

struct Result
{
    int kind = 0; // 1 login, 2 elenco
    int gen = 0;
    bool ok = false;
    std::string err, node;
    Account acct;
    std::vector<Item> items;
};

// ------------------------------------------------------------------ utilita'
inline std::string norm_url(std::string u)
{
    while (!u.empty() && (u.back() == '/' || u.back() == ' '))
        u.pop_back();
    while (!u.empty() && u.front() == ' ')
        u.erase(u.begin());
    if (!u.empty() && u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0)
        u = "http://" + u;
    return u;
}

inline std::string urlenc(const std::string &s)
{
    static const char *kHex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            o += static_cast<char>(c);
        else
        {
            o += '%';
            o += kHex[c >> 4];
            o += kHex[c & 15];
        }
    }
    return o;
}

inline std::string b64(const std::string &in)
{
    static const char *k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    std::size_t i = 0;
    while (i + 2 < in.size())
    {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                           static_cast<unsigned char>(in[i + 2]);
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += k[(v >> 6) & 63];
        o += k[v & 63];
        i += 3;
    }
    if (i + 1 == in.size())
    {
        const unsigned v = static_cast<unsigned char>(in[i]) << 16;
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += "==";
    }
    else if (i + 2 == in.size())
    {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += k[(v >> 6) & 63];
        o += '=';
    }
    return o;
}

// stringa o numero di un campo JSON
inline std::string js(const cJSON *o, const char *key)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, key) : nullptr;
    if (cJSON_IsString(v) && v->valuestring)
        return v->valuestring;
    if (cJSON_IsNumber(v))
    {
        char b[32];
        std::snprintf(b, sizeof(b), "%.0f", v->valuedouble);
        return b;
    }
    return "";
}

// ------------------------------------------------------------------ account salvati
inline std::string acct_dir()
{
    return std::string(dp("/data/ps_play")) + "/services";
}
inline std::string acct_path(const std::string &kind)
{
    return acct_dir() + "/" + kind + ".cfg";
}
inline bool load_account(const std::string &kind, Account &a)
{
    a = Account{};
    a.kind = kind;
    FILE *f = std::fopen(acct_path(kind).c_str(), "rb");
    if (!f)
        return false;
    char line[2048];
    while (std::fgets(line, sizeof(line), f))
    {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        const std::size_t eq = s.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = s.substr(0, eq), v = s.substr(eq + 1);
        if (k == "url")
            a.url = v;
        else if (k == "user")
            a.user = v;
        else if (k == "pass")
            a.pass = v;
        else if (k == "token")
            a.token = v;
        else if (k == "uid")
            a.uid = v;
    }
    std::fclose(f);
    return !a.url.empty();
}
inline bool save_account(const Account &a)
{
    ::mkdir(acct_dir().c_str(), 0755);
    FILE *f = std::fopen(acct_path(a.kind).c_str(), "wb");
    if (!f)
        return false;
    std::fprintf(f, "url=%s\nuser=%s\npass=%s\ntoken=%s\nuid=%s\n", a.url.c_str(), a.user.c_str(), a.pass.c_str(),
                 a.token.c_str(), a.uid.c_str());
    std::fclose(f);
    return true;
}
inline void forget_account(const std::string &kind)
{
    ::unlink(acct_path(kind).c_str());
}

// ------------------------------------------------------------------ Jellyfin / Emby
inline const char *emby_auth()
{
    return "X-Emby-Authorization: MediaBrowser Client=\"PS Play\", Device=\"PS5\", "
           "DeviceId=\"psplay-ppsa01475\", Version=\"7.30\"\r\nContent-Type: application/json\r\n";
}

inline bool emby_login(Account &a, std::string &err)
{
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "Username", a.user.c_str());
    cJSON_AddStringToObject(req, "Pw", a.pass.c_str());
    char *pl = cJSON_PrintUnformatted(req);
    const std::string payload = pl ? pl : "{}";
    std::free(pl);
    cJSON_Delete(req);
    std::string body;
    int st = http_post(a.url + "/Users/AuthenticateByName", emby_auth(), payload, body, 1 << 20);
    if (st == 404 && a.kind == "emby") // alcuni server Emby rispondono solo sotto /emby
    {
        st = http_post(a.url + "/emby/Users/AuthenticateByName", emby_auth(), payload, body, 1 << 20);
        if (st == 200)
            a.url += "/emby";
    }
    if (st != 200)
    {
        err = st == 401 ? "credenziali rifiutate" : st <= 0 ? "server non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    a.token = js(root, "AccessToken");
    a.uid = js(cJSON_GetObjectItemCaseSensitive(root, "User"), "Id");
    cJSON_Delete(root);
    if (a.token.empty() || a.uid.empty())
    {
        err = "risposta di login non valida";
        return false;
    }
    return true;
}

inline bool emby_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const std::string key = "api_key=" + a.token;
    const std::string url = node.empty()
                                ? a.url + "/Users/" + a.uid + "/Views?" + key
                                : a.url + "/Users/" + a.uid + "/Items?ParentId=" + urlenc(node) +
                                      "&SortBy=SortName&SortOrder=Ascending&Fields=ProductionYear&Limit=600&" + key;
    std::string body;
    const int st = http_get(url, body, 16 << 20);
    if (st != 200)
    {
        err = st == 401 ? "sessione scaduta: accedi di nuovo" : st <= 0 ? "server non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "Items");
    static const char *kPlay[] = {"Movie", "Episode", "Video", "MusicVideo", "Audio", "Trailer", "TvChannel"};
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        it.id = js(x, "Id");
        it.title = js(x, "Name");
        const std::string type = js(x, "Type");
        bool play = false;
        for (const char *p : kPlay)
            play |= type == p;
        it.folder = !play;
        if (type == "Episode")
        {
            const std::string s = js(x, "ParentIndexNumber"), e = js(x, "IndexNumber");
            if (!e.empty())
                it.sub = "S" + (s.empty() ? std::string("?") : s) + " E" + e;
        }
        else
            it.sub = js(x, "ProductionYear");
        const cJSON *tags = cJSON_GetObjectItemCaseSensitive(x, "ImageTags");
        if (tags && cJSON_GetObjectItemCaseSensitive(tags, "Primary"))
            it.image = a.url + "/Items/" + it.id + "/Images/Primary?maxHeight=300&quality=80&" + key;
        if (play)
            it.play = type == "Audio" ? a.url + "/Audio/" + it.id + "/stream?static=true&" + key
                                      : a.url + "/Videos/" + it.id + "/stream?static=true&MediaSourceId=" + it.id + "&" + key;
        if (!it.id.empty())
            out.push_back(std::move(it));
    }
    cJSON_Delete(root);
    return true;
}

// ------------------------------------------------------------------ Xtream Codes
inline std::string xt_q(const Account &a)
{
    return a.url + "/player_api.php?username=" + urlenc(a.user) + "&password=" + urlenc(a.pass);
}

inline bool xt_login(Account &a, std::string &err)
{
    std::string body;
    const int st = http_get(xt_q(a), body, 1 << 20);
    if (st != 200)
    {
        err = st <= 0 ? "server non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const std::string auth = js(cJSON_GetObjectItemCaseSensitive(root, "user_info"), "auth");
    const std::string status = js(cJSON_GetObjectItemCaseSensitive(root, "user_info"), "status");
    cJSON_Delete(root);
    if (auth != "1")
    {
        err = "credenziali rifiutate";
        return false;
    }
    a.token = status.empty() ? "ok" : status;
    return true;
}

inline bool xt_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        out.push_back({"live", "Live TV", "", "", "", true});
        out.push_back({"vod", "Movies", "", "", "", true});
        out.push_back({"series", "Series", "", "", "", true});
        return true;
    }
    std::string action, prefix;
    const std::size_t colon = node.find(':');
    const std::string type = node.substr(0, colon), arg = colon == std::string::npos ? "" : node.substr(colon + 1);
    if (type == "live")
        action = "get_live_categories", prefix = "livecat:";
    else if (type == "vod")
        action = "get_vod_categories", prefix = "vodcat:";
    else if (type == "series")
        action = "get_series_categories", prefix = "sercat:";
    else if (type == "livecat")
        action = "get_live_streams&category_id=" + urlenc(arg);
    else if (type == "vodcat")
        action = "get_vod_streams&category_id=" + urlenc(arg);
    else if (type == "sercat")
        action = "get_series&category_id=" + urlenc(arg);
    else if (type == "ser")
        action = "get_series_info&series_id=" + urlenc(arg);
    std::string body;
    const int st = http_get(xt_q(a) + "&action=" + action, body, 32 << 20);
    if (st != 200)
    {
        err = st <= 0 ? "server non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const std::string u = urlenc(a.user), p = urlenc(a.pass);
    if (!prefix.empty())
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            out.push_back({prefix + js(x, "category_id"), js(x, "category_name"), "", "", "", true});
        }
    }
    else if (type == "livecat" || type == "vodcat")
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root) && out.size() < 3000; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            Item it;
            it.id = js(x, "stream_id");
            it.title = js(x, "name");
            it.image = js(x, "stream_icon");
            if (type == "livecat")
                it.play = a.url + "/live/" + u + "/" + p + "/" + it.id + ".ts";
            else
            {
                std::string ext = js(x, "container_extension");
                it.play = a.url + "/movie/" + u + "/" + p + "/" + it.id + "." + (ext.empty() ? "mp4" : ext);
                it.sub = js(x, "year");
            }
            out.push_back(std::move(it));
        }
    }
    else if (type == "sercat")
    {
        for (int i = 0; cJSON_IsArray(root) && i < cJSON_GetArraySize(root) && out.size() < 3000; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(root, i);
            out.push_back({"ser:" + js(x, "series_id"), js(x, "name"), js(x, "releaseDate").substr(0, 4),
                           js(x, "cover"), "", true});
        }
    }
    else if (type == "ser")
    {
        const std::string img = js(cJSON_GetObjectItemCaseSensitive(root, "info"), "cover");
        const cJSON *eps = cJSON_GetObjectItemCaseSensitive(root, "episodes");
        for (const cJSON *season = eps ? eps->child : nullptr; season; season = season->next)
            for (int i = 0; cJSON_IsArray(season) && i < cJSON_GetArraySize(season); ++i)
            {
                const cJSON *x = cJSON_GetArrayItem(season, i);
                Item it;
                it.id = js(x, "id");
                it.title = js(x, "title");
                it.sub = "S" + std::string(season->string ? season->string : "?") + " E" + js(x, "episode_num");
                std::string ext = js(x, "container_extension");
                it.play = a.url + "/series/" + u + "/" + p + "/" + it.id + "." + (ext.empty() ? "mp4" : ext);
                it.image = js(cJSON_GetObjectItemCaseSensitive(x, "info"), "movie_image");
                if (it.image.empty())
                    it.image = img;
                out.push_back(std::move(it));
            }
    }
    cJSON_Delete(root);
    return true;
}

// ------------------------------------------------------------------ Kodi (JSON-RPC)
inline int kodi_rpc(const Account &a, const std::string &method, const std::string &params, std::string &body)
{
    std::string hdr = "Content-Type: application/json\r\n";
    if (!a.user.empty())
        hdr += "Authorization: Basic " + b64(a.user + ":" + a.pass) + "\r\n";
    const std::string req = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"" + method + "\",\"params\":" + params + "}";
    return http_post(a.url + "/jsonrpc", hdr, req, body, 16 << 20);
}

// URL del server web di Kodi con le credenziali (per il player, che le passa a FFmpeg)
inline std::string kodi_auth_base(const Account &a)
{
    if (a.user.empty())
        return a.url;
    const std::size_t s = a.url.find("://");
    return a.url.substr(0, s + 3) + urlenc(a.user) + ":" + urlenc(a.pass) + "@" + a.url.substr(s + 3);
}

inline bool kodi_login(Account &a, std::string &err)
{
    std::string body;
    const int st = kodi_rpc(a, "JSONRPC.Ping", "{}", body);
    if (st == 200 && body.find("pong") != std::string::npos)
    {
        a.token = "ok";
        return true;
    }
    err = st == 401 ? "credenziali rifiutate" : st <= 0 ? "Kodi non raggiungibile (server web attivo?)" : "HTTP " + std::to_string(st);
    return false;
}

inline bool kodi_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (node.empty())
    {
        out.push_back({"movies", "Movies", "", "", "", true});
        out.push_back({"tv", "TV Shows", "", "", "", true});
        return true;
    }
    std::string method, params, key;
    if (node == "movies")
        method = "VideoLibrary.GetMovies", key = "movies",
        params = "{\"properties\":[\"title\",\"year\",\"thumbnail\",\"file\"],\"sort\":{\"method\":\"title\"}}";
    else if (node == "tv")
        method = "VideoLibrary.GetTVShows", key = "tvshows",
        params = "{\"properties\":[\"title\",\"year\",\"thumbnail\"],\"sort\":{\"method\":\"title\"}}";
    else if (node.rfind("tv:", 0) == 0)
        method = "VideoLibrary.GetEpisodes", key = "episodes",
        params = "{\"tvshowid\":" + std::to_string(std::atoi(node.c_str() + 3)) +
                 ",\"properties\":[\"title\",\"season\",\"episode\",\"file\",\"thumbnail\"]}";
    else
        return true;
    std::string body;
    const int st = kodi_rpc(a, method, params, body);
    if (st != 200)
    {
        err = st <= 0 ? "Kodi non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "result"), key.c_str());
    const std::string base = kodi_auth_base(a);
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Item it;
        it.title = js(x, "title");
        const std::string thumb = js(x, "thumbnail");
        if (!thumb.empty())
            it.image = a.url + "/image/" + urlenc(thumb);
        if (key == "tvshows")
        {
            it.id = "tv:" + js(x, "tvshowid");
            it.folder = true;
            it.sub = js(x, "year");
        }
        else
        {
            const std::string file = js(x, "file");
            it.id = file;
            it.play = base + "/vfs/" + urlenc(file);
            it.sub = key == "episodes" ? "S" + js(x, "season") + " E" + js(x, "episode") : js(x, "year");
        }
        out.push_back(std::move(it));
    }
    cJSON_Delete(root);
    return true;
}

// ------------------------------------------------------------------ worker
class Client
{
  public:
    Client()
    {
        ::pthread_mutex_init(&mx_, nullptr);
        ::pthread_cond_init(&cv_, nullptr);
    }
    void login(const Account &a, int gen) { push({1, gen, a, ""}); }
    void list(const Account &a, const std::string &node, int gen) { push({2, gen, a, node}); }
    bool take(Result &out)
    {
        ::pthread_mutex_lock(&mx_);
        const bool any = !results_.empty();
        if (any)
        {
            out = std::move(results_.front());
            results_.pop_front();
        }
        ::pthread_mutex_unlock(&mx_);
        return any;
    }
    bool busy() const { return busy_; }

  private:
    struct Job
    {
        int kind, gen;
        Account acct;
        std::string node;
    };
    void push(Job j)
    {
        ::pthread_mutex_lock(&mx_);
        jobs_.push_back(std::move(j));
        if (!started_)
        {
            started_ = true;
            spawn_worker("media_servers", &Client::main_thunk, this);
        }
        ::pthread_cond_signal(&cv_);
        ::pthread_mutex_unlock(&mx_);
    }
    static void *main_thunk(void *self)
    {
        static_cast<Client *>(self)->main();
        return nullptr;
    }
    void main()
    {
        for (;;)
        {
            ::pthread_mutex_lock(&mx_);
            while (jobs_.empty())
                ::pthread_cond_wait(&cv_, &mx_);
            Job j = std::move(jobs_.front());
            jobs_.pop_front();
            busy_ = true;
            ::pthread_mutex_unlock(&mx_);
            Result r;
            r.kind = j.kind;
            r.gen = j.gen;
            r.node = j.node;
            r.acct = j.acct;
            r.acct.url = norm_url(r.acct.url);
            const std::string &k = r.acct.kind;
            if (j.kind == 1)
            {
                r.ok = k == "xtream" ? xt_login(r.acct, r.err)
                       : k == "kodi" ? kodi_login(r.acct, r.err)
                                     : emby_login(r.acct, r.err);
                PPL_I("services", "login %s su %s: %s", k.c_str(), redact_url(r.acct.url).c_str(),
                      r.ok ? "ok" : r.err.c_str());
            }
            else
            {
                r.ok = k == "xtream" ? xt_list(r.acct, j.node, r.items, r.err)
                       : k == "kodi" ? kodi_list(r.acct, j.node, r.items, r.err)
                                     : emby_list(r.acct, j.node, r.items, r.err);
                PPL_I("services", "%s: nodo '%s' -> %zu voci%s%s", k.c_str(), j.node.c_str(), r.items.size(),
                      r.ok ? "" : ", errore: ", r.ok ? "" : r.err.c_str());
            }
            ::pthread_mutex_lock(&mx_);
            results_.push_back(std::move(r));
            busy_ = false;
            ::pthread_mutex_unlock(&mx_);
        }
    }

    pthread_mutex_t mx_;
    pthread_cond_t cv_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    bool started_ = false;
    volatile bool busy_ = false;
};

} // namespace ms
} // namespace psplay
