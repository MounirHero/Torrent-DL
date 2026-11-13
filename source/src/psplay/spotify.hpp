// PS Play v10.02 - Spotify (kind "spotify"): Spot5's engine behind a plain interface (third_party/spot5/psplay_spotify.*).
// Spotify Connect: the first time choose "PS Play" in the phone's Spotify devices list (needs the ELF loader, port 9021,
// for the pairing helper); then the saved login is used. Music plays through cspot's own audio output.
#pragma once

#include "psplay/i18n.hpp"
#include "../../third_party/spot5/psplay_spotify.hpp"

#include <string>
#include <vector>

namespace psplay
{
namespace ms
{
namespace spotify
{
inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    static bool tr_set = false;
    if (!tr_set)
    {
        psplay_spotify::set_translator([](const char *s) { return L(s); });
        psplay_spotify::set_logger([](const char *s) { PPL_I("spotify", "%s", s); }); // v10.03: every step in the log
        tr_set = true;
    }
    std::vector<psplay_spotify::SpItem> v;
    const bool ok = psplay_spotify::list(node, v, err);
    for (const auto &x : v)
    {
        Item it;
        it.id = x.id; it.title = x.title; it.sub = x.sub; it.image = x.image; it.section = x.section; it.folder = x.folder;
        if (x.id.rfind("sp:open:", 0) == 0) it.type = "Movie";
        if (!x.type.empty()) it.type = x.type; // v10.03: the pairing guide (LoginSteps)
        out.push_back(std::move(it));
    }
    return ok;
}
} // namespace spotify
} // namespace ms
} // namespace psplay
