// PS Play v10.02 - IP cameras (kind "cams", no account) on the media-server framework.
//  * saved cameras: /data/ps_play/cameras.txt, one "Name|rtsp://user:pass@ip:554/path" per line, played by FFmpeg
//    (RTSP over TCP, see video_engine_ps5.hpp)
//  * ONVIF discovery: WS-Discovery probe on 239.255.255.250:3702, then for every device GetCapabilities ->
//    GetProfiles -> GetStreamUri with a WS-Security UsernameToken (PasswordDigest = Base64(SHA1(nonce + created +
//    password))) using the ONVIF credentials typed once ("user:password", /data/ps_play/config/onvif.cfg).
#pragma once

#include "psplay/i18n.hpp"

#include "psplay/apireq.hpp"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <netinet/in.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

extern "C" int mbedtls_sha1_ret(const unsigned char *input, size_t ilen, unsigned char output[20]);

namespace psplay
{
namespace ms
{

inline std::string cams_path() { return std::string(dp("/data/ps_play")) + "/cameras.txt"; }
inline std::vector<std::pair<std::string, std::string>> cams_load()
{
    std::vector<std::pair<std::string, std::string>> v;
    if (FILE *f = std::fopen(cams_path().c_str(), "rb"))
    {
        char ln[1200];
        while (std::fgets(ln, sizeof ln, f))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.empty() || s[0] == '#') continue;
            const std::size_t bar = s.find('|');
            if (bar == std::string::npos) v.push_back({s.substr(s.find("://") == std::string::npos ? 0 : s.find("://") + 3), s});
            else v.push_back({s.substr(0, bar), s.substr(bar + 1)});
        }
        std::fclose(f);
    }
    return v;
}
inline void cams_save(const std::vector<std::pair<std::string, std::string>> &v)
{
    if (FILE *f = std::fopen(cams_path().c_str(), "wb"))
    {
        std::fputs("# PS Play cameras: Name|rtsp://user:password@address:554/path\n", f);
        for (const auto &c : v) std::fprintf(f, "%s|%s\n", c.first.c_str(), c.second.c_str());
        std::fclose(f);
    }
}
// "rtsp://user:pass@host/x" -> "rtsp://host/x" for the screen
inline std::string cam_safe(const std::string &u)
{
    const std::size_t s = u.find("://"), at = u.find('@');
    if (s == std::string::npos || at == std::string::npos || at < s) return u;
    return u.substr(0, s + 3) + u.substr(at + 1);
}
inline std::string cam_with_creds(const std::string &uri, const std::string &user, const std::string &pass)
{
    if (user.empty() || uri.find('@') != std::string::npos) return uri;
    const std::size_t s = uri.find("://");
    if (s == std::string::npos) return uri;
    return uri.substr(0, s + 3) + urlenc(user) + ":" + urlenc(pass) + "@" + uri.substr(s + 3);
}

// ------------------------------------------------------------------ ONVIF
inline std::string onvif_security(const std::string &user, const std::string &pass)
{
    if (user.empty()) return "";
    unsigned char nonce[16];
    std::srand(static_cast<unsigned>(std::time(nullptr)) ^ 0x5a17u);
    for (unsigned char &b : nonce) b = static_cast<unsigned char>(std::rand() & 0xFF);
    char created[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(created, sizeof created, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
    std::string buf(reinterpret_cast<char *>(nonce), 16);
    buf += created;
    buf += pass;
    unsigned char dg[20];
    mbedtls_sha1_ret(reinterpret_cast<const unsigned char *>(buf.data()), buf.size(), dg);
    return "<s:Header><Security s:mustUnderstand=\"1\" xmlns=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd\">"
           "<UsernameToken><Username>" + user + "</Username>"
           "<Password Type=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest\">" +
           b64(std::string(reinterpret_cast<char *>(dg), 20)) + "</Password>"
           "<Nonce EncodingType=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary\">" +
           b64(std::string(reinterpret_cast<char *>(nonce), 16)) + "</Nonce>"
           "<Created xmlns=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd\">" + created +
           "</Created></UsernameToken></Security></s:Header>";
}
inline bool onvif_call(const std::string &url, const std::string &body_xml, const std::string &user, const std::string &pass, std::string &out)
{
    const std::string env = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
                            "xmlns:tds=\"http://www.onvif.org/ver10/device/wsdl\" xmlns:trt=\"http://www.onvif.org/ver10/media/wsdl\" "
                            "xmlns:tt=\"http://www.onvif.org/ver10/schema\">" + onvif_security(user, pass) + "<s:Body>" + body_xml + "</s:Body></s:Envelope>";
    std::string raw;
    const int st = api_req("POST", url, "Content-Type: application/soap+xml; charset=utf-8\r\n", env, raw, 1 << 20);
    out = dav_strip_ns(raw);
    return st == 200;
}
// rtsp URI of the first profile of an ONVIF device, "" with err set
inline std::string onvif_stream(const std::string &device_url, const std::string &user, const std::string &pass, std::string &err)
{
    std::string x;
    if (!onvif_call(device_url, "<tds:GetCapabilities><tds:Category>Media</tds:Category></tds:GetCapabilities>", user, pass, x))
    {
        err = x.find("NotAuthorized") != std::string::npos || x.find("Sender") != std::string::npos ? L("ONVIF credentials rejected") : L("GetCapabilities failed");
        return "";
    }
    const std::size_t m = x.find("<Media");
    std::string media = m == std::string::npos ? "" : xml_tag(x, "XAddr", m);
    if (media.empty()) media = device_url;
    if (!onvif_call(media, "<trt:GetProfiles/>", user, pass, x)) { err = L("GetProfiles failed"); return ""; }
    const std::string token = xml_attr(x, "Profiles", "token");
    if (token.empty()) { err = L("no video profile"); return ""; }
    if (!onvif_call(media, "<trt:GetStreamUri><trt:StreamSetup><tt:Stream>RTP-Unicast</tt:Stream><tt:Transport><tt:Protocol>RTSP</tt:Protocol>"
                           "</tt:Transport></trt:StreamSetup><trt:ProfileToken>" + token + "</trt:ProfileToken></trt:GetStreamUri>",
                    user, pass, x))
    { err = L("GetStreamUri failed"); return ""; }
    return xml_tag(x, "Uri");
}
struct OnvifDev { std::string name, xaddr; };
inline std::vector<OnvifDev> onvif_discover(int wait_ms = 3000)
{
    std::vector<OnvifDev> found;
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return found;
    char uuid[48];
    std::snprintf(uuid, sizeof uuid, "%08x-%04x-4%03x-a%03x-%012lx", static_cast<unsigned>(std::time(nullptr)), std::rand() & 0xffff,
                  std::rand() & 0xfff, std::rand() & 0xfff, static_cast<unsigned long>(std::rand()));
    const std::string probe =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><e:Envelope xmlns:e=\"http://www.w3.org/2003/05/soap-envelope\" "
        "xmlns:w=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
        "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\"><e:Header><w:MessageID>uuid:" + std::string(uuid) +
        "</w:MessageID><w:To e:mustUnderstand=\"true\">urn:schemas-xmlsoap-org:ws:2005:04:discovery</w:To>"
        "<w:Action e:mustUnderstand=\"true\">http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</w:Action></e:Header>"
        "<e:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></e:Body></e:Envelope>";
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(3702);
    to.sin_addr.s_addr = inet_addr("239.255.255.250");
    for (int k = 0; k < 2; ++k) ::sendto(fd, probe.data(), probe.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
    timeval end{};
    ::gettimeofday(&end, nullptr);
    const long long deadline = end.tv_sec * 1000LL + end.tv_usec / 1000 + wait_ms;
    char buf[16384];
    for (;;)
    {
        timeval now{};
        ::gettimeofday(&now, nullptr);
        const long long left = deadline - (now.tv_sec * 1000LL + now.tv_usec / 1000);
        if (left <= 0) break;
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        timeval tv{static_cast<long>(left / 1000), static_cast<long>((left % 1000) * 1000)};
        if (::select(fd + 1, &rs, nullptr, nullptr, &tv) <= 0) break;
        const ssize_t n = ::recv(fd, buf, sizeof buf - 1, 0);
        if (n <= 0) continue;
        const std::string x = dav_strip_ns(std::string(buf, static_cast<std::size_t>(n)));
        std::string xaddr = xml_tag(x, "XAddrs");
        xaddr = xaddr.substr(0, xaddr.find(' ')); // several addresses: the first
        if (xaddr.empty()) continue;
        bool dup = false;
        for (const auto &d : found) dup |= d.xaddr == xaddr;
        if (dup) continue;
        std::string name;
        const std::string scopes = xml_tag(x, "Scopes");
        const std::size_t np = scopes.find("onvif://www.onvif.org/name/");
        if (np != std::string::npos) name = url_decode(scopes.substr(np + 27, scopes.find(' ', np) - np - 27));
        const std::size_t hw = scopes.find("onvif://www.onvif.org/hardware/");
        if (hw != std::string::npos) name += (name.empty() ? "" : " ") + url_decode(scopes.substr(hw + 31, scopes.find(' ', hw) - hw - 31));
        if (name.empty()) name = dav_origin(xaddr);
        found.push_back({name, xaddr});
    }
    ::close(fd);
    return found;
}

inline bool cams_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto saved = cams_load();
    if (node.rfind("camadd:q:", 0) == 0) // "Name|rtsp://..." or just the URL
    {
        std::string v = node.substr(9);
        const std::size_t bar = v.find('|');
        std::string name = bar == std::string::npos ? cam_safe(v) : v.substr(0, bar), url = bar == std::string::npos ? v : v.substr(bar + 1);
        if (url.rfind("rtsp", 0) != 0 && url.rfind("http", 0) != 0) { err = L("the address must start with rtsp:// or http://"); return false; }
        saved.push_back({name, url});
        cams_save(saved);
        return cams_list("", out, err);
    }
    if (node.rfind("onvifcred:q:", 0) == 0)
    {
        ::mkdir(dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(dp("/data/ps_play/config/onvif.cfg"), "wb")) { std::fprintf(f, "%s\n", node.substr(12).c_str()); std::fclose(f); }
        return cams_list("cams:discover", out, err);
    }
    if (node.rfind("cams:save:", 0) == 0) // "cams:save:<name>|<url>"
    {
        const std::string v = node.substr(10);
        const std::size_t bar = v.find('|');
        saved.push_back({v.substr(0, bar), v.substr(bar + 1)});
        cams_save(saved);
        return cams_list("", out, err);
    }
    if (node.rfind("cams:del:", 0) == 0)
    {
        const std::size_t i = static_cast<std::size_t>(std::atoi(node.c_str() + 9));
        if (i < saved.size()) { saved.erase(saved.begin() + static_cast<long>(i)); cams_save(saved); }
        return cams_list("cams:manage", out, err);
    }
    if (node == "cams:manage")
    {
        for (std::size_t i = 0; i < saved.size(); ++i)
            out.push_back(act_item("cams:del:" + std::to_string(i), L("Remove: ") + saved[i].first, cam_safe(saved[i].second)));
        if (out.empty()) err = L("no saved cameras");
        return !out.empty();
    }
    if (node == "cams:discover")
    {
        std::string cred;
        if (FILE *f = std::fopen(dp("/data/ps_play/config/onvif.cfg"), "rb")) { char ln[256] = {0}; if (std::fgets(ln, sizeof ln, f)) cred = ln; std::fclose(f); }
        while (!cred.empty() && (cred.back() == '\n' || cred.back() == '\r')) cred.pop_back();
        const std::size_t c = cred.find(':');
        const std::string user = c == std::string::npos ? cred : cred.substr(0, c), pass = c == std::string::npos ? "" : cred.substr(c + 1);
        const auto devs = onvif_discover();
        for (const auto &d : devs)
        {
            std::string e;
            const std::string uri = onvif_stream(d.xaddr, user, pass, e);
            if (uri.empty())
            {
                out.push_back(act_item("onvifcred:search", d.name, e + L("  \xC2\xB7  Cross to enter username and password")));
                continue;
            }
            const std::string full = cam_with_creds(uri, user, pass);
            Item it;
            it.title = d.name;
            it.sub = cam_safe(uri);
            it.play = full;
            it.id = "cam:" + d.name; // never the URL: it carries the password (Recents, logs)
            it.type = "Camera";
            out.push_back(std::move(it));
            out.push_back(act_item("cams:save:" + d.name + "|" + full, L("  + Save ") + d.name));
        }
        if (out.empty()) err = L("no ONVIF camera answered (same network? ONVIF on in the camera?)");
        return !out.empty();
    }
    if (!node.empty()) { err = "unknown node"; return false; }
    for (const auto &c : saved)
    {
        Item it;
        it.title = c.first;
        it.sub = cam_safe(c.second);
        it.play = c.second;
        it.id = "cam:" + c.first;
        it.type = "Camera";
        out.push_back(std::move(it));
    }
    out.push_back(act_item("cams:discover", L("Find ONVIF cameras on the network"), "Circa 3 secondi"));
    out.push_back(act_item("camadd:search", L("+ Add manually"), L("Name|rtsp://user:password@address:554/path")));
    out.push_back(act_item("onvifcred:search", L("ONVIF credentials"), L("username and password of the cameras")));
    if (!saved.empty()) out.push_back(act_item("cams:manage", L("Remove cameras")));
    return true;
}

} // namespace ms
} // namespace psplay
