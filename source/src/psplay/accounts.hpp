// PS Play v10.02 - "Accounts and services" (kind "accounts"): every integration with its state in one place, and a
// "disconnect" for each (the saved account, token or key is deleted). Status only reads the saved files.
#pragma once

#include "psplay/i18n.hpp"

#include "psplay/paths.hpp"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace ms
{

struct AccEntry
{
    const char *kind, *name, *group;
    const char *files[3]; // config files under /data/ps_play/config (or "" for media-server accounts)
};
inline const std::vector<AccEntry> &acc_table()
{
    static const std::vector<AccEntry> t = {
        {"plex", "Plex", "Media server", {"plex.cfg"}},
        {"jellyfin", "Jellyfin", "Media server", {""}},
        {"emby", "Emby", "Media server", {""}},
        {"kodi", "Kodi", "Media server", {""}},
        {"subsonic", "Navidrome / Subsonic", "Media server", {""}},
        {"abs", "Audiobookshelf", "Media server", {""}},
        {"xtream", "Xtream Codes", "TV", {""}},
        {"tvh", "Tvheadend", "TV", {""}},
        {"onedrive", "OneDrive", "Cloud", {"onedrive.cfg"}},
        {"mega", "MEGA", "Cloud", {"mega.cfg", "mega_links.txt"}},
        {"webdav", "WebDAV / Nextcloud", "Cloud", {""}},
        {"synology", "Synology", "Cloud", {""}},
        {"immich", "Immich", L("Photos"), {""}},
        {"komga", "Komga", "Reading", {""}},
        {"kavita", "Kavita", "Reading", {""}},
        {"opds", "Calibre-Web / OPDS", "Reading", {""}},
        {"qbit", "qBittorrent", "Download", {""}},
        {"transmission", "Transmission", "Download", {""}},
        {"prowlarr", "Prowlarr", "Download", {""}},
        {"jackett", "Jackett", "Download", {""}},
        {"sonarr", "Sonarr", "Download", {""}},
        {"radarr", "Radarr", "Download", {""}},
        {"xcloud", "Xbox Cloud Gaming", "Cloud gaming", {"xcloud.cfg"}},
        {"debrid", "Real-Debrid / AllDebrid / Premiumize", "Stremio", {"debrid.cfg"}},
        {"trakt", "Trakt", "Stremio", {"trakt.cfg"}},
        {"simkl", "Simkl", "Stremio", {"simkl.cfg"}},
        {"anilist", "AniList", "Stremio", {"anilist.token", "anilist.on"}},
        {"mdblist", "MDBList", "Stremio", {"mdblist.cfg"}},
        {"seerr", "Jellyseerr / Overseerr", "Stremio", {"seerr.cfg"}},
        {"subdl", "Subdl subtitles", "Stremio", {"subdl.key"}},
        {"lastfm", "Last.fm", "Music", {"lastfm.cfg"}},
        {"listenbrainz", "ListenBrainz", "Music", {"listenbrainz.cfg"}},
        {"jamendo", "Jamendo", "Music", {"jamendo.cfg"}},
        {"podcastindex", "Podcast Index", "Music", {"podcastindex.key"}},
        {"gpodder", "gpodder.net / Nextcloud", "Music", {"gpodder.cfg", "gpodder_nc.cfg"}},
        {"unsplash", "Unsplash", L("Photos"), {"unsplash.key"}},
        {"nasa", "NASA (personal key)", L("Photos"), {"nasa.key"}},
        {"onvif", L("ONVIF cameras"), "Home", {"onvif.cfg"}},
        {"invidious", "Invidious (chosen instance)", "Video", {"invidious.txt"}},
    };
    return t;
}
inline std::string acc_path(const char *f) { return std::string(dp("/data/ps_play/config/")) + f; }
inline bool acc_configured(const AccEntry &e)
{
    if (e.files[0][0] == 0) // media-server account (services/<kind>.* saved by save_account)
    {
        Account a;
        return load_account(e.kind, a) && !a.token.empty();
    }
    for (const char *f : e.files)
        if (f && f[0] && ::access(acc_path(f).c_str(), F_OK) == 0) return true;
    return false;
}
// v10.02: what "set up" does for each entry: a key typed here (saved by the worker), or the service opened to sign in
//   "key"  : one value  -> node "acck_<kind>:q:<value>"
//   "pair" : two values -> the UI asks them one at a time (ms_fields_of) and joins them
//   "open" : the service's own sign-in (media servers, cloud...) -> UI action "accopen:<kind>"
//   "web"  : only from the phone (AniList token)
inline const char *acc_setup(const std::string &kind)
{
    static const char *kKey[] = {"debrid_rd", "debrid_ad", "debrid_pm", "subdl", "mdblist", "listenbrainz", "jamendo", "unsplash", "nasa", "invidious"};
    static const char *kPair[] = {"podcastindex", "seerr", "lastfm", "onvif", "gpodder"};
    for (const char *k : kKey) if (kind == k) return "key";
    for (const char *k : kPair) if (kind == k) return "pair";
    if (kind == "anilist") return "web";
    if (kind == "trakt" || kind == "simkl") return "stremio";
    return "open";
}
inline void acc_write(const char *file, const std::string &content)
{
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen(acc_path(file).c_str(), "wb")) { std::fputs(content.c_str(), f); std::fclose(f); }
}
// saves what was typed for "acck_<kind>:q:<value>"; returns the message for the list
inline std::string acc_save_key(const std::string &kind, const std::string &v)
{
    if (kind.rfind("debrid_", 0) == 0) { acc_write("debrid.cfg", "service=" + kind.substr(7) + "\nkey=" + v + "\n"); return "Debrid"; }
    if (kind == "subdl") { acc_write("subdl.key", v + "\n"); return "Subdl"; }
    if (kind == "mdblist") { acc_write("mdblist.cfg", "key=" + v + "\n"); return "MDBList"; }
    if (kind == "listenbrainz") { acc_write("listenbrainz.cfg", "token=" + v + "\n"); return "ListenBrainz"; }
    if (kind == "jamendo") { acc_write("jamendo.cfg", v + "\n"); return "Jamendo"; }
    if (kind == "unsplash") { acc_write("unsplash.key", v + "\n"); return "Unsplash"; }
    if (kind == "nasa") { acc_write("nasa.key", v + "\n"); return "NASA"; }
    if (kind == "invidious") { acc_write("invidious.txt", v + "\n"); return "Invidious"; }
    if (kind == "podcastindex") { acc_write("podcastindex.key", v + "\n"); return "Podcast Index"; } // "key:secret"
    if (kind == "onvif") { acc_write("onvif.cfg", v + "\n"); return "ONVIF"; }                        // "user:pass"
    if (kind == "gpodder") { acc_write("gpodder.cfg", v + "\n"); return "gpodder.net"; }               // "user:pass"
    if (kind == "seerr") // "address|key"
    {
        const std::size_t b = v.find('|');
        acc_write("seerr.cfg", "url=" + v.substr(0, b) + "\nkey=" + (b == std::string::npos ? "" : v.substr(b + 1)) + "\n");
        return "Jellyseerr";
    }
    if (kind == "lastfm") // "user:pass" -> a session (the password itself is not kept)
    {
        const std::size_t c = v.find(':');
        if (c == std::string::npos) return "";
        const std::string e = scrobble::lfm_login(v.substr(0, c), v.substr(c + 1));
        return e.empty() ? "Last.fm" : std::string("Last.fm: ") + e;
    }
    return "";
}
inline bool acc_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    std::string msg;
    if (node.rfind("acc:off:", 0) == 0)
    {
        const std::string k = node.substr(8);
        for (const AccEntry &e : acc_table())
            if (k == e.kind)
            {
                if (e.files[0][0] == 0) forget_account(e.kind);
                for (const char *f : e.files)
                    if (f && f[0]) ::unlink(acc_path(f).c_str());
                msg = std::string(e.name) + " " + L("disconnected");
            }
    }
    if (node.rfind("acck_", 0) == 0) // a key / credentials typed in the list
    {
        const std::size_t q = node.find(":q:");
        if (q != std::string::npos)
        {
            const std::string r = acc_save_key(node.substr(5, q - 5), node.substr(q + 3));
            msg = r.find(':') == std::string::npos && !r.empty() ? r + " " + L("saved") : r;
        }
    }
    if (!msg.empty()) { Item m; m.title = msg; m.folder = true; m.type = "Virtual"; out.push_back(m); }
    int on = 0;
    for (const AccEntry &e : acc_table()) on += acc_configured(e) ? 1 : 0;
    { Item h; h.title = std::to_string(on) + " " + L("services connected"); h.sub = L("Cross: set up, or disconnect a connected one"); h.folder = true; h.type = "Virtual"; out.push_back(h); }
    for (int pass = 0; pass < 2; ++pass) // the connected ones first
        for (const AccEntry &e : acc_table())
        {
            const bool c = acc_configured(e);
            if (c != (pass == 0)) continue;
            Item it;
            it.title = std::string(c ? "\xE2\x97\x8F " : "\xE2\x97\x8B ") + e.name;
            it.folder = true;
            it.type = "Virtual";
            const std::string how = acc_setup(e.kind);
            if (c)
            {
                it.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L("connected") + "  \xC2\xB7  " + L("Cross to disconnect");
                it.id = std::string("acc:off:") + e.kind;
            }
            else if (std::string(e.kind) == "debrid") // one row per debrid service
            {
                for (const char *d : {"rd", "ad", "pm"})
                {
                    Item r = it;
                    r.title = std::string("\xE2\x97\x8B ") + (d[0] == 'r' ? "Real-Debrid" : d[0] == 'a' ? "AllDebrid" : "Premiumize");
                    r.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L("Cross to enter the API key");
                    r.id = std::string("acck_debrid_") + d + ":search";
                    out.push_back(std::move(r));
                }
                continue;
            }
            else if (how == "key" || how == "pair")
            {
                it.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L(how == "key" ? "Cross to enter the key" : "Cross to sign in");
                it.id = std::string("acck_") + e.kind + ":search";
            }
            else if (how == "web")
                it.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L("Send the token from the phone: web panel /api/anilist");
            else if (how == "stremio")
                it.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L("Sign in from Stremio > Addons > Options");
            else
            {
                it.sub = std::string(L(e.group)) + "  \xC2\xB7  " + L("Cross to open and sign in");
                it.id = std::string("accopen:") + e.kind;
            }
            out.push_back(std::move(it));
        }
    (void)err;
    return true;
}

} // namespace ms
} // namespace psplay
