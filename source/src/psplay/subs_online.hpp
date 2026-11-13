// PS Play v10.02 - more subtitle sources as built-in Stremio "addons" (answered locally in the Stremio worker):
//   "subdl:"  Subdl.com (free API key, /data/ps_play/config/subdl.key) - by IMDb id, season and episode
//   "podn:"   Podnapisi.net (no key) - by title + year from Cinemeta, season and episode
// The subtitle files come as ZIP archives: "subzip:<url>" downloads one and returns the first .srt inside, so the
// player's SRT parser gets plain text. Language codes are ISO 639-1 ("it", "en"...), which the picker accepts.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <zlib.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <string>
#include <vector>

namespace psplay
{
namespace subs
{

inline std::string key()
{
    std::string k;
    if (FILE *f = std::fopen(dp("/data/ps_play/config/subdl.key"), "rb"))
    {
        char ln[128] = {0};
        if (std::fgets(ln, sizeof ln, f)) k = ln;
        std::fclose(f);
    }
    while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
    return k;
}
inline bool podn_on() { return ::access(dp("/data/ps_play/config/podnapisi.on"), F_OK) == 0; }

inline std::string enc(const std::string &s)
{
    std::string o;
    char b[4];
    for (unsigned char c : s)
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
        else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
    return o;
}
inline std::string jstr(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
    if (cJSON_IsNumber(v)) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v->valuedouble); return b; }
    return "";
}
inline std::string lower2(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s.substr(0, 2);
}

// the first .srt (else any file) inside a ZIP held in memory
inline bool zip_first_srt(const std::string &zip, std::string &out)
{
    const unsigned char *p = reinterpret_cast<const unsigned char *>(zip.data());
    auto le16 = [&](std::size_t o) { return static_cast<unsigned>(p[o] | (p[o + 1] << 8)); };
    auto le32 = [&](std::size_t o) { return static_cast<std::uint32_t>(p[o] | (p[o + 1] << 8) | (p[o + 2] << 16) | (std::uint32_t(p[o + 3]) << 24)); };
    std::string any;
    for (std::size_t o = 0; o + 30 <= zip.size();)
    {
        if (le32(o) != 0x04034b50u) break;
        const unsigned method = le16(o + 8), nlen = le16(o + 26), xlen = le16(o + 28);
        const std::uint32_t csize = le32(o + 18), usize = le32(o + 22);
        const std::string name = zip.substr(o + 30, nlen);
        const std::size_t data = o + 30 + nlen + xlen;
        if (data + csize > zip.size() || (csize == 0 && (le16(o + 6) & 8))) break; // streamed entries: not handled
        std::string body;
        if (method == 0) body = zip.substr(data, csize);
        else if (method == 8 && usize < (16u << 20))
        {
            body.resize(usize);
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) == Z_OK)
            {
                zs.next_in = const_cast<Bytef *>(p + data);
                zs.avail_in = csize;
                zs.next_out = reinterpret_cast<Bytef *>(&body[0]);
                zs.avail_out = usize;
                const int r = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (r != Z_STREAM_END) body.clear();
            }
        }
        std::string ln = name;
        for (char &c : ln) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!body.empty() && ln.size() > 4 && ln.compare(ln.size() - 4, 4, ".srt") == 0) { out = body; return true; }
        if (!body.empty() && any.empty()) any = body;
        o = data + csize;
    }
    if (any.empty()) return false;
    out = any;
    return true;
}

// "subdl:/subtitles/<type>/<tt..[:S:E]>.json" and the same for "podn:"
inline bool parse_req(const std::string &path, std::string &type, std::string &imdb, int &season, int &episode)
{
    const std::string pre = "/subtitles/";
    if (path.rfind(pre, 0) != 0) return false;
    std::string rest = path.substr(pre.size());
    if (rest.size() > 5 && rest.compare(rest.size() - 5, 5, ".json") == 0) rest.resize(rest.size() - 5);
    const std::size_t sl = rest.find('/');
    if (sl == std::string::npos) return false;
    type = rest.substr(0, sl);
    std::string id = rest.substr(sl + 1);
    const std::size_t extra = id.find('/');
    if (extra != std::string::npos) id.resize(extra); // "/videoHash=..." extras
    const std::size_t c1 = id.find(':');
    imdb = id.substr(0, c1);
    season = episode = 0;
    if (c1 != std::string::npos) std::sscanf(id.c_str() + c1 + 1, "%d:%d", &season, &episode);
    return imdb.rfind("tt", 0) == 0;
}

inline bool serve(const std::string &url, std::string &out)
{
    if (url.rfind("subzip:", 0) == 0)
    {
        std::string zip;
        const int st = api_req("GET", url.substr(7), "", "", zip, 8 << 20);
        if (st != 200) { PPL_W("subs", "zip HTTP %d", st); return false; }
        return zip_first_srt(zip, out);
    }
    const bool subdl = url.rfind("subdl:", 0) == 0;
    const std::string path = url.substr(url.find(':') + 1);
    if (path == "/manifest.json")
    {
        out = std::string("{\"id\":\"psplay.") + (subdl ? "subdl" : "podnapisi") + "\",\"version\":\"1.0.0\",\"name\":\"" +
              (subdl ? "Subdl" : "Podnapisi") + "\",\"resources\":[\"subtitles\"],\"types\":[\"movie\",\"series\"],\"catalogs\":[],\"idPrefixes\":[\"tt\"]}";
        return true;
    }
    std::string type, imdb;
    int season = 0, episode = 0;
    if (!parse_req(path, type, imdb, season, episode)) return false;
    std::string body;
    out = "{\"subtitles\":[";
    int n = 0;
    if (subdl)
    {
        const std::string k = key();
        if (k.empty()) { out += "]}"; return true; }
        std::string q = "https://api.subdl.com/api/v1/subtitles?api_key=" + enc(k) + "&imdb_id=" + imdb + "&subs_per_page=30" +
                        "&languages=IT,EN,ES,FR,DE,PT" + "&type=" + (type == "series" ? "tv" : "movie");
        if (season > 0) q += "&season_number=" + std::to_string(season) + "&episode_number=" + std::to_string(episode);
        if (api_req("GET", q, "", "", body, 4 << 20) != 200) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "subtitles");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const std::string u = jstr(x, "url"), lang = lower2(jstr(x, "language"));
            if (u.empty() || lang.empty()) continue;
            out += std::string(n++ ? "," : "") + "{\"id\":\"subdl" + std::to_string(i) + "\",\"lang\":\"" + lang + "\",\"url\":\"subzip:https://dl.subdl.com" + u + "\"}";
        }
        cJSON_Delete(r);
    }
    else // Podnapisi: title and year from Cinemeta, then their JSON search
    {
        if (api_req("GET", "https://v3-cinemeta.strem.io/meta/" + type + "/" + imdb + ".json", "", "", body, 4 << 20) != 200) return false;
        cJSON *m = cJSON_Parse(body.c_str());
        const cJSON *meta = cJSON_GetObjectItemCaseSensitive(m, "meta");
        const std::string name = jstr(meta, "name");
        std::string year = jstr(meta, "year");
        if (year.empty()) year = jstr(meta, "releaseInfo");
        cJSON_Delete(m);
        if (name.empty()) { out += "]}"; return true; }
        std::string q = "https://www.podnapisi.net/subtitles/search/advanced?keywords=" + enc(name) + "&language=it&language=en" +
                        "&movie_type=" + (type == "series" ? "tv-series" : "movie");
        if (year.size() >= 4 && type != "series") q += "&year=" + year.substr(0, 4);
        if (season > 0) q += "&seasons=" + std::to_string(season) + "&episodes=" + std::to_string(episode);
        if (api_req("GET", q, "Accept: application/json\r\n", "", body, 4 << 20) != 200) return false;
        cJSON *r = cJSON_Parse(body.c_str());
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "data");
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && n < 30; ++i)
        {
            const cJSON *x = cJSON_GetArrayItem(arr, i);
            const std::string id = jstr(x, "id"), lang = lower2(jstr(x, "language"));
            if (id.empty() || lang.empty()) continue;
            out += std::string(n++ ? "," : "") + "{\"id\":\"podn" + id + "\",\"lang\":\"" + lang +
                   "\",\"url\":\"subzip:https://www.podnapisi.net/subtitles/" + id + "/download\"}";
        }
        if (n == 0) PPL_W("subs", "podnapisi: nothing parsed for %s (%zu B)", name.c_str(), body.size());
        cJSON_Delete(r);
    }
    out += "]}";
    return true;
}

} // namespace subs
} // namespace psplay
