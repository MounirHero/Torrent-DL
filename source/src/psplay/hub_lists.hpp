// PS Play v10.02 - small service hubs opened from Home tiles: "gallery" (photo services) and "books" (reading services).
// Each row opens that service's own browser (accopen:<kind>), so sign-in and state stay per service, like the
// Accounts & keys manager. The console's own photo albums keep their dedicated Gallery page; this hub adds the online
// photo services next to it.
#pragma once

#include "psplay/i18n.hpp"
#include "psplay/media_servers.hpp"

#include <string>
#include <vector>

namespace psplay
{
namespace ms
{
inline Item hub_entry(const char *kind, const char *name, const char *icon, const std::string &sub)
{
    Item it;
    it.id = std::string("accopen:") + kind;
    it.title = name;
    it.image = svc_icon_url(icon);
    it.sub = sub;
    it.type = "Virtual";
    it.folder = true;
    return it;
}
inline bool gallery_hub_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (!node.empty()) { err = "unknown node"; return false; }
    out.push_back(hub_entry("photos", "Online Photos", "photos", L("NASA and Unsplash, also for the screensaver")));
    out.push_back(hub_entry("immich", "Immich", "immich", L("Your photo server")));
    out.push_back(hub_entry("cams", "Cameras", "cams", L("IP cameras: RTSP and ONVIF")));
    return true;
}
inline bool books_hub_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    if (!node.empty()) { err = "unknown node"; return false; }
    out.push_back(hub_entry("manga", "Manga (MangaDex)", "manga", L("Thousands of free manga - no account needed")));
    out.push_back(hub_entry("komga", "Komga", "komga", L("Comics and manga server")));
    out.push_back(hub_entry("kavita", "Kavita", "kavita", L("Comics, manga and books")));
    out.push_back(hub_entry("opds", "Calibre-Web / OPDS", "opds", L("Ebooks and comics catalogues")));
    for (auto &it : out) it.section = L("Books"); // v10.02: the Books page as a grid of its sources
    return true;
}
} // namespace ms
} // namespace psplay
