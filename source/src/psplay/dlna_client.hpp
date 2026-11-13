// PS Play v10.02 - DLNA / UPnP media server browser on the media-server framework (kind "dlna").
// Account: url = the device description (SSDP LOCATION), no login. The ContentDirectory control URL is read from
// the description once and cached. Browse pages through every child (200 per request, up to 3000), the DIDL-Lite
// answer gives title, class, artist, album, date, duration, the stream and the album art / thumbnail.
// Nodes: "" = root ("0"), "dl:<objectId>" = a container, "dl:search" / "dl:q:<text>" = Search (when the server has it).
#pragma once

#include "psplay/i18n.hpp"

#include "psplay/apireq.hpp"
#include "psplay/plog.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{

inline std::string dl_base(const std::string &loc) // "http://host:port"
{
    const std::size_t s = loc.find("://");
    const std::size_t e = s == std::string::npos ? std::string::npos : loc.find('/', s + 3);
    return e == std::string::npos ? loc : loc.substr(0, e);
}
inline std::string dl_abs(const std::string &loc, const std::string &url_base, const std::string &u)
{
    if (u.rfind("http", 0) == 0) return u;
    std::string b = url_base.empty() ? dl_base(loc) : url_base;
    while (!b.empty() && b.back() == '/') b.pop_back();
    return u.empty() ? b : b + (u[0] == '/' ? "" : "/") + u;
}

// ContentDirectory control URL of a device (cached per description URL)
inline std::string dl_control(const std::string &loc, std::string &err)
{
    static std::mutex mx;
    static std::map<std::string, std::string> cache;
    {
        std::lock_guard<std::mutex> lk(mx);
        const auto it = cache.find(loc);
        if (it != cache.end()) return it->second;
    }
    std::string d;
    if (http_get(loc, d, 512 << 10) != 200) { err = L("device description not reachable"); return ""; }
    const std::string url_base = xml_tag(d, "URLBase");
    for (std::size_t p = d.find("<service>"); p != std::string::npos; p = d.find("<service>", p + 9))
    {
        const std::size_t e = d.find("</service>", p);
        if (xml_tag(d, "serviceType", p, e).find("ContentDirectory") == std::string::npos) continue;
        const std::string ctl = dl_abs(loc, url_base, xml_tag(d, "controlURL", p, e));
        std::lock_guard<std::mutex> lk(mx);
        cache[loc] = ctl;
        return ctl;
    }
    err = L("the device shares no content (is it a renderer?)");
    return "";
}

inline std::string dl_esc(const std::string &s)
{
    std::string o;
    for (char c : s)
    {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

// one SOAP call; returns the unescaped DIDL-Lite document and the total count
inline bool dl_soap(const std::string &ctl, const char *action, const std::string &args, std::string &didl, int &total,
                    int &returned, std::string &err)
{
    const std::string soap = "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
                             std::string(action) + " xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\">" + args + "</u:" + action +
                             "></s:Body></s:Envelope>";
    std::string resp;
    const int st = api_req("POST", ctl,
                           std::string("Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"urn:schemas-upnp-org:service:ContentDirectory:1#") +
                               action + "\"\r\n",
                           soap, resp, 16 << 20);
    if (st != 200) { err = st <= 0 ? L("server not reachable") : std::string(action) + " HTTP " + std::to_string(st); return false; }
    didl = xml_tag(resp, "Result"); // xml_tag unescapes the entities once: the DIDL-Lite document itself
    total = std::atoi(xml_tag(resp, "TotalMatches").c_str());
    returned = std::atoi(xml_tag(resp, "NumberReturned").c_str());
    return true;
}

inline double dl_hms(const std::string &t) // "1:23:45.678"
{
    int h = 0, m = 0;
    double s = 0;
    if (std::sscanf(t.c_str(), "%d:%d:%lf", &h, &m, &s) == 3) return h * 3600.0 + m * 60.0 + s;
    return 0.0;
}

inline void dl_parse(const std::string &x, std::vector<Item> &out)
{
    std::size_t p = 0;
    for (;;)
    {
        const std::size_t c = x.find("<container", p), i = x.find("<item", p);
        if (c == std::string::npos && i == std::string::npos) break;
        const bool cont = c != std::string::npos && (i == std::string::npos || c < i);
        const std::size_t s = cont ? c : i;
        const std::size_t e = x.find(cont ? "</container>" : "</item>", s);
        if (e == std::string::npos) break;
        p = e + 1;
        Item it;
        it.title = xml_tag(x, "dc:title", s, e);
        const std::string id = xml_attr(x, cont ? "container" : "item", "id", s, e);
        const std::string cls = xml_tag(x, "upnp:class", s, e);
        it.image = xml_tag(x, "upnp:albumArtURI", s, e);
        it.artist = xml_tag(x, "upnp:artist", s, e);
        if (it.artist.empty()) it.artist = xml_tag(x, "dc:creator", s, e);
        it.album = xml_tag(x, "upnp:album", s, e);
        it.genres = xml_tag(x, "upnp:genre", s, e);
        it.overview = strip_tags(xml_tag(x, "dc:description", s, e));
        std::string date = xml_tag(x, "dc:date", s, e);
        if (date.size() > 10) date.resize(10);
        it.year = date.substr(0, 4);
        if (cont)
        {
            it.folder = true;
            it.id = "dl:" + id;
            it.type = cls.find("musicAlbum") != std::string::npos ? "Album" : cls.find("person") != std::string::npos ? "Artist" : "Folder";
            const std::string n = xml_attr(x, "container", "childCount", s, e);
            it.sub = n.empty() ? it.artist : n + L(" items");
        }
        else
        {
            it.type = cls.find("audioItem") != std::string::npos ? "Audio" : cls.find("imageItem") != std::string::npos ? "Photo" : "Video";
            // the first <res> is the original; a JPEG_TN <res> is a thumbnail for videos
            for (std::size_t r = x.find("<res", s); r != std::string::npos && r < e; r = x.find("<res", r + 4))
            {
                const std::size_t gt = x.find('>', r), re = x.find("</res>", r);
                if (gt == std::string::npos || re == std::string::npos || re > e) break;
                const std::string url = xml_unescape(x.substr(gt + 1, re - gt - 1));
                const std::string pi = xml_attr(x, "res", "protocolInfo", r, gt + 1);
                if (pi.find("image/") != std::string::npos && it.type != "Photo")
                {
                    if (it.image.empty()) it.image = url;
                    continue;
                }
                if (it.play.empty())
                {
                    it.play = url;
                    it.runtime_s = dl_hms(xml_attr(x, "res", "duration", r, gt + 1));
                    const std::string res = xml_attr(x, "res", "resolution", r, gt + 1);
                    if (!res.empty()) it.genres += (it.genres.empty() ? "" : "  \xC2\xB7  ") + res;
                }
            }
            if (it.type == "Photo" && it.image.empty()) it.image = it.play;
            it.id = it.play.empty() ? id : it.play;
            char d[24] = "";
            if (it.runtime_s > 1.0)
            {
                const int t = static_cast<int>(it.runtime_s);
                if (t >= 3600) std::snprintf(d, sizeof d, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
                else std::snprintf(d, sizeof d, "%d:%02d", t / 60, t % 60);
            }
            it.sub = it.artist;
            if (!it.album.empty()) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + it.album;
            if (!date.empty() && it.type != "Audio") it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + date;
            if (d[0]) it.sub += (it.sub.empty() ? "" : "  \xC2\xB7  ") + std::string(d);
            if (it.play.empty()) continue;
        }
        if (!it.image.empty() && it.image.rfind("http", 0) != 0) it.image.clear();
        out.push_back(std::move(it));
    }
}

inline bool dlna_list(const Account &a, const std::string &node, std::vector<Item> &out, std::string &err)
{
    const std::string ctl = dl_control(a.url, err);
    if (ctl.empty()) return false;
    std::string didl;
    int total = 0, got = 0;
    if (node.rfind("dl:q:", 0) == 0)
    {
        const std::string args = "<ContainerID>0</ContainerID><SearchCriteria>dc:title contains &quot;" + dl_esc(node.substr(5)) +
                                 "&quot;</SearchCriteria><Filter>*</Filter><StartingIndex>0</StartingIndex>"
                                 "<RequestedCount>300</RequestedCount><SortCriteria></SortCriteria>";
        if (!dl_soap(ctl, "Search", args, didl, total, got, err)) { err = L("this server does not support search"); return false; }
        dl_parse(didl, out);
        if (out.empty()) err = L("no results");
        return !out.empty();
    }
    const std::string obj = node.empty() ? "0" : node.substr(3);
    for (int start = 0; start < 3000;)
    {
        const std::string args = "<ObjectID>" + dl_esc(obj) + "</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter>"
                                 "<StartingIndex>" + std::to_string(start) + "</StartingIndex><RequestedCount>200</RequestedCount>"
                                 "<SortCriteria></SortCriteria>";
        if (!dl_soap(ctl, "Browse", args, didl, total, got, err)) return start > 0;
        const std::size_t before = out.size();
        dl_parse(didl, out);
        if (got <= 0) got = static_cast<int>(out.size() - before);
        start += got;
        if (got <= 0 || (total > 0 && start >= total)) break;
    }
    if (node.empty())
    {
        Item s;
        s.id = "dl:search";
        s.title = L("Search");
        s.folder = true;
        s.type = "Virtual";
        out.push_back(std::move(s));
    }
    return true;
}

} // namespace ms
} // namespace psplay
