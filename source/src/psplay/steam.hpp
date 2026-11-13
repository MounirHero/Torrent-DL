// PS Play v10.02 - Steam (kind "steam"), first step of "Steam on the PS5".
// The Steam client itself (x86 Linux/Windows program with its Chromium web helper, games through Proton/DXVK on Vulkan)
// cannot run in the PS5 app sandbox: no Linux system-call layer, no Vulkan driver. What PS Play does instead:
//   - your Steam LIBRARY on the console: owned games (by playtime) and recently played, with the Steam artwork, through
//     the official Steam Web API (your own Web API key from steamcommunity.com/dev/apikey + your SteamID or profile name)
//   - PLAY a game by streaming it from your own PC: Moonlight (built into PS Play) with Sunshine and Steam Big Picture
//     on the PC - the game runs on the PC, picture/sound/controller go over the network.
//   ""                 sign-in rows, or the sections Recently played / Your games
//   steamcred:q:K|ID   save the key and the account (SteamID64, or a profile name resolved with ResolveVanityURL)
//   steam:g:<appid>    a game: play on the PC, its playtime and achievements
//   steam:logout       forget the key and the account
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/i18n.hpp"
#include "psplay/paths.hpp"
#include "psplay/secret.hpp" // v10.03
#include "psplay/region.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{
namespace steam
{
inline std::string cfg_path() { return std::string(dp("/data/ps_play/config")) + "/steam.cfg"; }
inline bool load(std::string &key, std::string &id)
{
    key.clear(); id.clear();
    if (FILE *f = std::fopen(cfg_path().c_str(), "rb"))
    {
        char a[1024] = {0}, b[256] = {0};
        if (std::fgets(a, sizeof a, f)) key = a;
        if (std::fgets(b, sizeof b, f)) id = b;
        std::fclose(f);
    }
    for (std::string *s : {&key, &id}) while (!s->empty() && (s->back() == '\n' || s->back() == '\r' || s->back() == ' ')) s->pop_back();
    key = secret::open(key); // v10.03
    return !key.empty() && !id.empty();
}
inline std::string art(const std::string &appid) { return "https://cdn.cloudflare.steamstatic.com/steam/apps/" + appid + "/library_600x900.jpg"; }
inline std::string hours(long minutes)
{
    char b[48];
    if (minutes < 60) std::snprintf(b, sizeof b, "%ld min", minutes);
    else std::snprintf(b, sizeof b, "%.1f h", minutes / 60.0);
    return b;
}
inline bool get_json(const std::string &url, cJSON *&root, std::string &err)
{
    std::string body;
    const int st = api_req("GET", url, "", "", body, 16 << 20);
    if (st != 200) { err = st == 401 || st == 403 ? L("Steam refused the key (check it at steamcommunity.com/dev/apikey)") : "Steam HTTP " + std::to_string(st); return false; }
    root = cJSON_Parse(body.c_str());
    return root != nullptr;
}
inline void games(const std::string &url, const char *section, std::vector<Item> &out, std::string &err, bool by_playtime)
{
    cJSON *r = nullptr;
    if (!get_json(url, r, err)) return;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "response"), "games");
    struct G { std::string id, name; long play; };
    std::vector<G> v;
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *g = cJSON_GetArrayItem(arr, i);
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(g, "appid"), *t = cJSON_GetObjectItemCaseSensitive(g, "playtime_forever");
        if (!cJSON_IsNumber(a)) continue;
        v.push_back({std::to_string(static_cast<long long>(a->valuedouble)), js(g, "name"), cJSON_IsNumber(t) ? static_cast<long>(t->valuedouble) : 0});
    }
    cJSON_Delete(r);
    if (by_playtime) std::stable_sort(v.begin(), v.end(), [](const G &x, const G &y) { return x.play > y.play; });
    for (const G &g : v)
    {
        Item it;
        it.id = "steam:g:" + g.id;
        it.title = g.name.empty() ? "App " + g.id : g.name;
        it.sub = g.play > 0 ? hours(g.play) : std::string(L("Not played yet"));
        it.image = art(g.id);
        it.type = "Movie"; // poster rows
        it.folder = true;
        it.section = L(section);
        out.push_back(std::move(it));
    }
}
inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string key, id;
    if (node.rfind("steamcred:q:", 0) == 0)
    {
        const std::string v = node.substr(12);
        const std::size_t bar = v.find('|');
        key = v.substr(0, bar);
        id = bar == std::string::npos ? std::string() : v.substr(bar + 1);
        while (!id.empty() && id.back() == ' ') id.pop_back();
        if (id.find("steamcommunity.com/") != std::string::npos) // a pasted profile link
        {
            id = id.substr(id.find("steamcommunity.com/") + 19);
            if (id.rfind("profiles/", 0) == 0) id = id.substr(9);
            else if (id.rfind("id/", 0) == 0) id = id.substr(3);
            if (const std::size_t sl = id.find('/'); sl != std::string::npos) id.erase(sl);
        }
        const bool numeric = !id.empty() && std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; });
        if (!numeric && !id.empty()) // a profile name -> SteamID64
        {
            cJSON *r = nullptr;
            if (get_json("https://api.steampowered.com/ISteamUser/ResolveVanityURL/v1/?key=" + key + "&vanityurl=" + urlenc(id), r, err))
            {
                id = js(cJSON_GetObjectItemCaseSensitive(r, "response"), "steamid");
                cJSON_Delete(r);
            }
            if (id.empty()) { err = L("profile name not found on Steam"); return false; }
        }
        ::mkdir(dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(cfg_path().c_str(), "wb")) { std::fprintf(f, "%s\n%s\n", secret::seal(key).c_str(), id.c_str()); std::fclose(f); }
        return list("", out, err);
    }
    if (node == "steam:logout") { ::unlink(cfg_path().c_str()); return list("", out, err); }
    if (node.rfind("steam:g:", 0) == 0) // a game: play on the PC, playtime, achievements
    {
        if (!load(key, id)) return list("", out, err);
        const std::string appid = node.substr(8);
        out.push_back(act_item("cg:moonlight", L("Play on your PC (Moonlight)"), L("Start it on the PC from Steam Big Picture through Sunshine")));
        cJSON *r = nullptr;
        std::string e2;
        if (get_json("https://api.steampowered.com/ISteamUserStats/GetPlayerAchievements/v1/?key=" + key + "&steamid=" + id + "&appid=" + appid + "&l=" +
                         region::lang(), r, e2))
        {
            const cJSON *ach = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "playerstats"), "achievements");
            int got = 0, n = 0;
            for (int i = 0; cJSON_IsArray(ach) && i < cJSON_GetArraySize(ach); ++i, ++n)
            {
                const cJSON *a = cJSON_GetArrayItem(ach, i);
                const cJSON *done = cJSON_GetObjectItemCaseSensitive(a, "achieved");
                const bool ok = cJSON_IsNumber(done) && done->valuedouble > 0;
                got += ok;
                Item it;
                it.title = (ok ? "\xE2\x9C\x93 " : "\xE2\x97\x8B ") + (js(a, "name").empty() ? js(a, "apiname") : js(a, "name"));
                it.sub = js(a, "description");
                it.folder = true; // an information row
                out.push_back(std::move(it));
            }
            cJSON_Delete(r);
            if (n > 0)
            {
                Item h;
                h.title = std::string(L("Achievements: ")) + std::to_string(got) + " / " + std::to_string(n);
                h.folder = true;
                out.insert(out.begin() + 1, std::move(h));
            }
        }
        return true;
    }
    if (!load(key, id))
    {
        Item k = act_item("steamcred:search", L("Sign in with your Steam Web API key and your account"),
                          L("Key: steamcommunity.com/dev/apikey (free). Account: SteamID64, profile name or profile link"));
        k.type = "LoginPage"; k.image = "Steam"; // v10.03: full-screen sign-in
        out.push_back(std::move(k));
        out.push_back(act_item("cg:moonlight", L("Play Steam games from your PC (Moonlight)"),
                               L("Sunshine + Steam Big Picture on the PC: the game runs there, you play here")));
        return true;
    }
    const std::string base = "https://api.steampowered.com/IPlayerService/";
    games(base + "GetRecentlyPlayedGames/v1/?key=" + key + "&steamid=" + id + "&count=30", "Recently played", out, err, false);
    games(base + "GetOwnedGames/v1/?key=" + key + "&steamid=" + id + "&include_appinfo=1&include_played_free_games=1", "Your games", out, err, true);
    out.push_back(act_item("cg:moonlight", L("Play on your PC (Moonlight)"), L("Sunshine + Steam Big Picture on the PC")));
    out.push_back(act_item("steam:logout", L("Sign out of Steam")));
    if (out.size() <= 2 && err.empty()) err = L("no games: is the profile's Game details set to Public on Steam?");
    return true;
}
} // namespace steam
} // namespace ms
} // namespace psplay
