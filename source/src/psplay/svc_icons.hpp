// PS Play v10.02 - a service's icon source, shared by the MediaHub grid, the Music page and the Cloud gaming tiles:
// the shipped asset when there is one, else a web URL fetched once and kept by the CoverCache (memory + disk).
// Homelab apps come from the dashboard-icons collection, the others from the site's icon.
#pragma once

#include "psplay/paths.hpp"

#include <cstring>
#include <string>
#include <unistd.h>

namespace psplay
{
inline std::string svc_icon_url(const char *kind)
{
    std::string src = std::string("/app0/assets/icons/svc_") + kind + ".jpg";
    if (::access(src.c_str(), F_OK) == 0) return src;
    static const struct { const char *kind, *dash, *site; } kIcons[] = {
        {"plex", "plex", ""}, {"youtube", "youtube", ""}, {"twitch", "twitch", ""}, {"peertube", "peertube", ""}, {"vimeo", "", "vimeo.com"},
        {"onedrive", "microsoft-onedrive", ""}, {"gdrive", "google-drive", ""}, {"dropbox", "dropbox", ""}, {"mega", "mega-nz", ""},
        {"webdav", "nextcloud", ""}, {"synology", "synology", ""}, {"immich", "immich", ""}, {"komga", "komga", ""}, {"kavita", "kavita", ""},
        {"opds", "calibre-web", ""}, {"qbit", "qbittorrent", ""}, {"transmission", "transmission", ""}, {"prowlarr", "prowlarr", ""},
        {"jackett", "jackett", ""}, {"sonarr", "sonarr", ""}, {"radarr", "radarr", ""}, {"subsonic", "navidrome", ""},
        {"abs", "audiobookshelf", ""}, {"ytmusic", "youtube-music", ""}, {"lastfm", "", "last.fm"}, {"stremio", "stremio", ""},
        {"dailymotion", "", "dailymotion.com"}, {"odysee", "", "odysee.com"}, {"kick", "", "kick.com"}, {"ted", "", "ted.com"},
        {"archive", "", "archive.org"}, {"archive_music", "", "archive.org"}, {"raisound", "", "raiplaysound.it"},
        {"jamendo", "", "jamendo.com"}, {"audius", "", "audius.co"}, {"spreaker", "", "spreaker.com"}, {"librivox", "", "librivox.org"},
        {"radio", "", "radio-browser.info"}, {"podcast", "", "podcastindex.org"}, {"photos", "", "unsplash.com"},
        {"iptv", "", "iptv-org.github.io"}, {"xcloud", "", "xbox.com"}, {"geforcenow", "", "nvidia.com"},
        {"luna", "amazon-luna", ""}, {"boosteroid", "", "boosteroid.com"}, {"moonlight", "", "moonlight-stream.org"}, {"cloudgaming", "", "xbox.com"}, {"manga", "", "mangadex.org"}, {"steam", "steam", ""}, {"spotify", "spotify", ""}, {"vnc", "", "realvnc.com"}, {"retroachievements", "", "retroachievements.org"}};
    for (const auto &e : kIcons)
        if (std::strcmp(e.kind, kind) == 0)
            return e.dash[0] ? std::string("https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png/") + e.dash + ".png"
                             : std::string("https://www.google.com/s2/favicons?sz=256&domain=") + e.site;
    return std::string();
}
} // namespace psplay
