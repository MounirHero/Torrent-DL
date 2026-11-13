// PS Play b101: Spotify in PS Play - Spot5's engine (cspot: Spotify Connect; GPL-3.0-or-later) behind the Spotify tile.
// The engine is in third_party/prebuilt/spot5/libspot5svc.a (tools/spot5/build_spot5_svc.sh) + libspot5core.a.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace psplay_spotify
{
struct SpItem
{
    std::string id, title, sub, image, section, type;
    bool folder = false;
};
inline std::function<const char *(const char *)> &sp_tr() { static std::function<const char *(const char *)> f; return f; }
inline std::function<void(const char *)> &sp_log() { static std::function<void(const char *)> f; return f; }
template <class F> inline void set_translator(F f) { sp_tr() = f; }
template <class F> inline void set_logger(F f) { sp_log() = f; }
// a page of the tile: "" (now playing + commands), "sp:home", "sp:lib", "sp:page:<uri>" (a playlist / album / artist)
bool list(const std::string &node, std::vector<SpItem> &out, std::string &err);
// a command (an item whose id starts with "sp:act:"): play, pause, next... - runs on the engine, waits for it briefly
bool act(const std::string &id, std::string &err);
} // namespace psplay_spotify
