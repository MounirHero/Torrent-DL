// v8.73: PS Play as a DLNA / UPnP Media Renderer - phones and PCs can cast to the PS5 (Windows "Cast to device",
// BubbleUPnP, Web Video Caster, DLNA screen-mirroring apps...). Self-contained (standard C++ and sockets) so it can be
// tested on a PC. HTTP is served by the Web Panel on port 2124 (pp_webui.c hands /dlna/... and SUBSCRIBE here); SSDP
// runs on its own thread. The app takes commands with pop_cmd() and reports its state with set_state().
#pragma once
#include "psplay/netname.hpp"
#include <arpa/inet.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <ctime>
#include <fcntl.h>
#include <sys/select.h>
#include <thread>
#include <vector>
#include "psplay/plog.hpp"

namespace psplay
{
namespace dmr
{
// b100: Settings > Network > Receivers > DLNA: no announce, no answer
inline std::atomic<bool> &enabled() { static std::atomic<bool> e{true}; return e; }
static const char *kUuid = "uuid:50535050-4c41-5944-4d52-000000000875"; // v8.75: new id (controllers kept the v6.2 description)
// b100: the name comes from Settings (psplay::net_name, netname.hpp)
struct State
{
    std::mutex mx;
    std::deque<std::string> cmds;
    std::string uri, meta, title, last;
    int transport = 0; // 0 stopped, 1 playing, 2 paused, 3 transitioning
    double pos = 0, dur = 0;
    int volume = 100;
    bool mute = false;
    unsigned ev_dirty = 0; // v8.93: 1 AVTransport, 2 RenderingControl changed since the last NOTIFY
};
inline State &st() { static State s; return s; }
inline void push_cmd(const std::string &c) { std::lock_guard<std::mutex> lk(st().mx); st().cmds.push_back(c); }
inline bool pop_cmd(std::string &out)
{
    std::lock_guard<std::mutex> lk(st().mx);
    if (st().cmds.empty()) return false;
    out = st().cmds.front();
    st().cmds.pop_front();
    return true;
}
inline void set_state(int transport, double pos, double dur, int volume, bool mute)
{
    std::lock_guard<std::mutex> lk(st().mx);
    if (st().transport != transport) st().ev_dirty |= 1u; // v8.93: evented variables only (not the position)
    if (st().volume != volume || st().mute != mute) st().ev_dirty |= 2u;
    st().transport = transport; st().pos = pos; st().dur = dur; st().volume = volume; st().mute = mute;
}
inline std::string last_controller() { std::lock_guard<std::mutex> lk(st().mx); return st().last; }

// ---------- small XML helpers
inline std::string xml_esc(const std::string &s)
{
    std::string o;
    for (const char c : s)
        o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : std::string(1, c);
    return o;
}
inline std::string xml_unesc(std::string s)
{
    const char *from[] = {"&lt;", "&gt;", "&quot;", "&apos;", "&#39;", "&amp;"};
    const char *to[] = {"<", ">", "\"", "'", "'", "&"};
    for (int i = 0; i < 6; ++i)
        for (std::size_t p = 0; (p = s.find(from[i], p)) != std::string::npos; p += std::strlen(to[i])) s.replace(p, std::strlen(from[i]), to[i]);
    return s;
}
inline std::string tag(const std::string &x, const char *name) // <name>...</name>, any namespace prefix, CDATA unwrapped
{
    for (std::size_t a = 0; (a = x.find(name, a)) != std::string::npos; ++a)
    {
        if (a == 0 || (x[a - 1] != '<' && x[a - 1] != ':')) continue;
        const std::size_t lt = x.rfind('<', a);
        if (lt == std::string::npos || x.compare(lt + 1, 1, "/") == 0) continue;
        const std::size_t gt = x.find('>', a);
        if (gt == std::string::npos) return "";
        if (x[gt - 1] == '/') return "";
        const std::string close_tag = x.substr(lt + 1, a + std::strlen(name) - lt - 1);
        const std::size_t e = x.find("</" + close_tag + ">", gt);
        if (e == std::string::npos) return "";
        std::string v = x.substr(gt + 1, e - gt - 1);
        const std::size_t cd = v.find("<![CDATA[");
        if (cd != std::string::npos) { const std::size_t ce = v.find("]]>", cd); v = v.substr(cd + 9, ce == std::string::npos ? std::string::npos : ce - cd - 9); }
        return v;
    }
    return "";
}
inline std::string hms(double t)
{
    if (t < 0) t = 0;
    const int s = static_cast<int>(t);
    char b[32];
    std::snprintf(b, sizeof(b), "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    return b;
}
inline double parse_hms(const std::string &t)
{
    int h = 0, m = 0;
    double s = 0;
    if (std::sscanf(t.c_str(), "%d:%d:%lf", &h, &m, &s) == 3) return h * 3600.0 + m * 60.0 + s;
    return std::atof(t.c_str());
}

// ---------- descriptions
inline std::string device_xml(const std::string &ip)
{
    auto svc = [](const char *type, const char *id, const char *p) {
        return std::string("<service><serviceType>urn:schemas-upnp-org:service:") + type + ":1</serviceType><serviceId>urn:upnp-org:serviceId:" + id +
               "</serviceId><SCPDURL>/dlna/" + p + ".xml</SCPDURL><controlURL>/dlna/" + p + "/control</controlURL><eventSubURL>/dlna/" + p + "/event</eventSubURL></service>";
    };
    return std::string("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<root xmlns=\"urn:schemas-upnp-org:device-1-0\" xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">"
                       "<specVersion><major>1</major><minor>0</minor></specVersion><URLBase>http://") + ip + ":2124/</URLBase><device>"
           "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>" + psplay::net_name() + "</friendlyName>"
           "<manufacturer>PS Play</manufacturer><manufacturerURL>http://" + ip + ":2124/</manufacturerURL><modelDescription>PS Play media renderer for PS5</modelDescription>"
           "<modelName>PS Play</modelName><modelNumber>8</modelNumber><serialNumber>PSPL47000</serialNumber><UDN>" + kUuid + "</UDN>"
           "<dlna:X_DLNADOC>DMR-1.50</dlna:X_DLNADOC><serviceList>" +
           svc("AVTransport", "AVTransport", "avt") + svc("RenderingControl", "RenderingControl", "rc") + svc("ConnectionManager", "ConnectionManager", "cm") +
           "</serviceList><presentationURL>http://" + ip + ":2124/</presentationURL></device></root>";
}
inline std::string scpd(const char *which)
{
    auto act = [](const char *name, std::initializer_list<const char *> in, std::initializer_list<const char *> out) {
        std::string a = std::string("<action><name>") + name + "</name><argumentList>";
        for (const char *i : in) { const char *b = std::strchr(i, '='); a += "<argument><name>" + std::string(i, b) + "</name><direction>in</direction><relatedStateVariable>" + (b + 1) + "</relatedStateVariable></argument>"; }
        for (const char *o : out) { const char *b = std::strchr(o, '='); a += "<argument><name>" + std::string(o, b) + "</name><direction>out</direction><relatedStateVariable>" + (b + 1) + "</relatedStateVariable></argument>"; }
        return a + "</argumentList></action>";
    };
    auto var = [](const char *name, const char *type, bool ev = false) { return std::string("<stateVariable sendEvents=\"") + (ev ? "yes" : "no") + "\"><name>" + name + "</name><dataType>" + type + "</dataType></stateVariable>"; };
    std::string a, v;
    if (!std::strcmp(which, "avt"))
    {
        const char *I = "InstanceID=A_ARG_TYPE_InstanceID";
        a = act("SetAVTransportURI", {I, "CurrentURI=AVTransportURI", "CurrentURIMetaData=AVTransportURIMetaData"}, {}) +
            act("SetNextAVTransportURI", {I, "NextURI=NextAVTransportURI", "NextURIMetaData=NextAVTransportURIMetaData"}, {}) +
            act("Play", {I, "Speed=TransportPlaySpeed"}, {}) + act("Pause", {I}, {}) + act("Stop", {I}, {}) +
            act("Seek", {I, "Unit=A_ARG_TYPE_SeekMode", "Target=A_ARG_TYPE_SeekTarget"}, {}) +
            act("GetTransportInfo", {I}, {"CurrentTransportState=TransportState", "CurrentTransportStatus=TransportStatus", "CurrentSpeed=TransportPlaySpeed"}) +
            act("GetPositionInfo", {I}, {"Track=CurrentTrack", "TrackDuration=CurrentTrackDuration", "TrackMetaData=CurrentTrackMetaData", "TrackURI=CurrentTrackURI",
                                         "RelTime=RelativeTimePosition", "AbsTime=AbsoluteTimePosition", "RelCount=RelativeCounterPosition", "AbsCount=AbsoluteCounterPosition"}) +
            act("GetMediaInfo", {I}, {"NrTracks=NumberOfTracks", "MediaDuration=CurrentMediaDuration", "CurrentURI=AVTransportURI", "CurrentURIMetaData=AVTransportURIMetaData",
                                      "NextURI=NextAVTransportURI", "NextURIMetaData=NextAVTransportURIMetaData", "PlayMedium=PlaybackStorageMedium",
                                      "RecordMedium=RecordStorageMedium", "WriteStatus=RecordMediumWriteStatus"}) +
            act("GetTransportSettings", {I}, {"PlayMode=CurrentPlayMode", "RecQualityMode=CurrentRecordQualityMode"}) +
            act("GetDeviceCapabilities", {I}, {"PlayMedia=PossiblePlaybackStorageMedia", "RecMedia=PossibleRecordStorageMedia", "RecQualityModes=PossibleRecordQualityModes"}) +
            act("GetCurrentTransportActions", {I}, {"Actions=CurrentTransportActions"});
        for (const char *n : {"TransportState", "TransportStatus", "TransportPlaySpeed", "AVTransportURI", "AVTransportURIMetaData", "NextAVTransportURI",
                              "NextAVTransportURIMetaData", "CurrentTrackDuration", "CurrentTrackMetaData", "CurrentTrackURI", "RelativeTimePosition",
                              "AbsoluteTimePosition", "CurrentMediaDuration", "PlaybackStorageMedium", "RecordStorageMedium", "RecordMediumWriteStatus",
                              "CurrentPlayMode", "CurrentRecordQualityMode", "PossiblePlaybackStorageMedia", "PossibleRecordStorageMedia",
                              "PossibleRecordQualityModes", "CurrentTransportActions", "A_ARG_TYPE_SeekMode", "A_ARG_TYPE_SeekTarget"})
            v += var(n, "string");
        v += var("LastChange", "string", true) + var("A_ARG_TYPE_InstanceID", "ui4") + var("CurrentTrack", "ui4") + var("NumberOfTracks", "ui4") +
             var("RelativeCounterPosition", "i4") + var("AbsoluteCounterPosition", "i4");
    }
    else if (!std::strcmp(which, "rc"))
    {
        const char *I = "InstanceID=A_ARG_TYPE_InstanceID", *C = "Channel=A_ARG_TYPE_Channel";
        a = act("GetVolume", {I, C}, {"CurrentVolume=Volume"}) + act("SetVolume", {I, C, "DesiredVolume=Volume"}, {}) +
            act("GetMute", {I, C}, {"CurrentMute=Mute"}) + act("SetMute", {I, C, "DesiredMute=Mute"}, {}) + act("ListPresets", {I}, {"CurrentPresetNameList=PresetNameList"}) +
            act("SelectPreset", {I, "PresetName=A_ARG_TYPE_PresetName"}, {});
        v = var("LastChange", "string", true) + var("Volume", "ui2") + var("Mute", "boolean") + var("PresetNameList", "string") + var("A_ARG_TYPE_Channel", "string") +
            var("A_ARG_TYPE_InstanceID", "ui4") + var("A_ARG_TYPE_PresetName", "string");
    }
    else
    {
        a = act("GetProtocolInfo", {}, {"Source=SourceProtocolInfo", "Sink=SinkProtocolInfo"}) + act("GetCurrentConnectionIDs", {}, {"ConnectionIDs=CurrentConnectionIDs"}) +
            act("GetCurrentConnectionInfo", {"ConnectionID=A_ARG_TYPE_ConnectionID"},
                {"RcsID=A_ARG_TYPE_RcsID", "AVTransportID=A_ARG_TYPE_AVTransportID", "ProtocolInfo=A_ARG_TYPE_ProtocolInfo", "PeerConnectionManager=A_ARG_TYPE_ConnectionManager",
                 "PeerConnectionID=A_ARG_TYPE_ConnectionID", "Direction=A_ARG_TYPE_Direction", "Status=A_ARG_TYPE_ConnectionStatus"});
        v = var("SourceProtocolInfo", "string", true) + var("SinkProtocolInfo", "string", true) + var("CurrentConnectionIDs", "string", true) +
            var("A_ARG_TYPE_ConnectionStatus", "string") + var("A_ARG_TYPE_ConnectionManager", "string") + var("A_ARG_TYPE_Direction", "string") +
            var("A_ARG_TYPE_ProtocolInfo", "string") + var("A_ARG_TYPE_ConnectionID", "i4") + var("A_ARG_TYPE_AVTransportID", "i4") + var("A_ARG_TYPE_RcsID", "i4");
    }
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion><actionList>" + a +
           "</actionList><serviceStateTable>" + v + "</serviceStateTable></scpd>";
}
inline const char *sink_protocols()
{
    return "http-get:*:video/mp4:*,http-get:*:video/x-matroska:*,http-get:*:video/x-mkv:*,http-get:*:video/webm:*,http-get:*:video/mpeg:*,"
           "http-get:*:video/MP2T:*,http-get:*:video/vnd.dlna.mpeg-tts:*,http-get:*:video/quicktime:*,http-get:*:video/x-msvideo:*,http-get:*:video/avi:*,"
           "http-get:*:video/x-ms-wmv:*,http-get:*:video/x-flv:*,http-get:*:video/3gpp:*,http-get:*:application/vnd.apple.mpegurl:*,"
           "http-get:*:application/x-mpegURL:*,http-get:*:audio/mpeg:*,http-get:*:audio/mp4:*,http-get:*:audio/x-m4a:*,http-get:*:audio/aac:*,"
           "http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:audio/L16:*,http-get:*:audio/ogg:*,"
           "http-get:*:audio/x-ms-wma:*";
}

// ---------- HTTP (called by the Web Panel for /dlna/... and SUBSCRIBE / UNSUBSCRIBE); returns 1 when answered
inline void send_all(int fd, const std::string &s)
{
    std::size_t o = 0;
    while (o < s.size()) { const ssize_t w = ::send(fd, s.data() + o, s.size() - o, MSG_NOSIGNAL); if (w <= 0) break; o += static_cast<std::size_t>(w); }
}
inline void reply(int fd, const char *status, const std::string &body, const char *ctype = "text/xml; charset=\"utf-8\"", const std::string &extra = "")
{
    char h[512];
    std::snprintf(h, sizeof(h), "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nServer: PS5/1.0 UPnP/1.0 PSPlay/8\r\nEXT:\r\n%sConnection: close\r\n\r\n",
                  status, ctype, body.size(), extra.c_str());
    send_all(fd, h + body);
}
inline std::string soap(const char *action, const char *service, const std::string &args)
{
    return std::string("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:") + action + "Response xmlns:u=\"urn:schemas-upnp-org:service:" +
           service + ":1\">" + args + "</u:" + action + "Response></s:Body></s:Envelope>";
}
inline std::string header_value(const std::string &hdr, const char *name)
{
    std::string low = hdr;
    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string key = std::string("\n") + name;
    for (char &c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::size_t k = low.find(key);
    if (k == std::string::npos) return "";
    std::size_t a = low.find(':', k) + 1;
    const std::size_t e = hdr.find('\r', a);
    while (a < hdr.size() && hdr[a] == ' ') ++a;
    return hdr.substr(a, e == std::string::npos ? std::string::npos : e - a);
}
// ---------- v8.93: GENA events (UPnP eventing): subscriptions and LastChange NOTIFY
struct Sub
{
    std::string sid, svc, host, path;
    int port = 80;
    unsigned seq = 0;
    std::time_t expires = 0;
    bool initial = true;
};
inline std::mutex &sub_mx() { static std::mutex m; return m; }
inline std::vector<Sub> &subs() { static std::vector<Sub> v; return v; }
inline void ev_start();
inline bool parse_callback(const std::string &cb, std::string &host, int &port, std::string &path) // "<http://ip:port/path>"
{
    const std::size_t a = cb.find("http://");
    if (a == std::string::npos) return false;
    const std::size_t e = cb.find('>', a);
    const std::string url = cb.substr(a + 7, e == std::string::npos ? std::string::npos : e - a - 7);
    const std::size_t sl = url.find('/');
    const std::string hp = url.substr(0, sl);
    path = sl == std::string::npos ? "/" : url.substr(sl);
    const std::size_t c = hp.rfind(':');
    host = c == std::string::npos ? hp : hp.substr(0, c);
    port = c == std::string::npos ? 80 : std::atoi(hp.c_str() + c + 1);
    in_addr tmp{};
    return port > 0 && port < 65536 && ::inet_pton(AF_INET, host.c_str(), &tmp) == 1; // numeric IPv4 only
}
inline bool ev_subscribe(const std::string &sid, const std::string &cb, const std::string &svc, int timeout)
{
    Sub s;
    if (!parse_callback(cb, s.host, s.port, s.path)) return false;
    s.sid = sid; s.svc = svc; s.expires = std::time(nullptr) + timeout;
    {
        std::lock_guard<std::mutex> lk(sub_mx());
        if (subs().size() >= 16) subs().erase(subs().begin()); // a few phones at most
        subs().push_back(s);
    }
    ev_start();
    return true;
}
inline bool ev_renew(const std::string &sid, int timeout)
{
    std::lock_guard<std::mutex> lk(sub_mx());
    for (Sub &s : subs()) if (s.sid == sid) { s.expires = std::time(nullptr) + timeout; return true; }
    return false;
}
inline void ev_unsubscribe(const std::string &sid)
{
    std::lock_guard<std::mutex> lk(sub_mx());
    for (std::size_t i = 0; i < subs().size(); ++i) if (subs()[i].sid == sid) { subs().erase(subs().begin() + static_cast<long>(i)); return; }
}
inline std::string ev_body(const std::string &svc)
{
    std::string ev;
    {
        std::lock_guard<std::mutex> lk(st().mx);
        static const char *kTs[] = {"STOPPED", "PLAYING", "PAUSED_PLAYBACK", "TRANSITIONING"};
        if (svc == "avt")
        {
            char dur[32];
            const int dsec = static_cast<int>(st().dur);
            std::snprintf(dur, sizeof(dur), "%d:%02d:%02d", dsec / 3600, (dsec / 60) % 60, dsec % 60);
            ev = "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/AVT/\"><InstanceID val=\"0\"><TransportState val=\"" +
                 std::string(kTs[st().transport < 0 || st().transport > 3 ? 0 : st().transport]) +
                 "\"/><TransportStatus val=\"OK\"/><CurrentPlayMode val=\"NORMAL\"/><NumberOfTracks val=\"" + (st().uri.empty() ? "0" : "1") +
                 "\"/><CurrentTrack val=\"" + (st().uri.empty() ? "0" : "1") + "\"/><AVTransportURI val=\"" + xml_esc(st().uri) +
                 "\"/><CurrentTrackURI val=\"" + xml_esc(st().uri) + "\"/><CurrentTrackDuration val=\"" + dur + "\"/><CurrentMediaDuration val=\"" + dur +
                 "\"/></InstanceID></Event>";
        }
        else if (svc == "rc")
            ev = "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/RCS/\"><InstanceID val=\"0\"><Volume channel=\"Master\" val=\"" + std::to_string(st().volume) +
                 "\"/><Mute channel=\"Master\" val=\"" + (st().mute ? "1" : "0") + "\"/></InstanceID></Event>";
    }
    std::string props;
    if (svc == "cm")
        props = "<e:property><SourceProtocolInfo></SourceProtocolInfo></e:property><e:property><SinkProtocolInfo>http-get:*:*:*</SinkProtocolInfo></e:property>"
                "<e:property><CurrentConnectionIDs>0</CurrentConnectionIDs></e:property>";
    else
        props = "<e:property><LastChange>" + xml_esc(ev) + "</LastChange></e:property>";
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?><e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\">" + props + "</e:propertyset>";
}
inline bool ev_send(const Sub &s, const std::string &body)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<std::uint16_t>(s.port));
    ::inet_pton(AF_INET, s.host.c_str(), &a.sin_addr);
    const int fl = ::fcntl(fd, F_GETFL, 0);
    ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    bool ok = ::connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0;
    if (!ok)
    {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        timeval tv{2, 0}; // a phone that went away must not hold the events back
        int err = 0;
        socklen_t el = sizeof(err);
        ok = ::select(fd + 1, nullptr, &w, nullptr, &tv) == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0;
    }
    if (ok)
    {
        ::fcntl(fd, F_SETFL, fl);
        timeval tv{2, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        const std::string req = "NOTIFY " + s.path + " HTTP/1.1\r\nHOST: " + s.host + ":" + std::to_string(s.port) +
                                "\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\nNT: upnp:event\r\nNTS: upnp:propchange\r\nSID: " + s.sid +
                                "\r\nSEQ: " + std::to_string(s.seq) + "\r\nCONTENT-LENGTH: " + std::to_string(body.size()) + "\r\nCONNECTION: close\r\n\r\n" + body;
        send_all(fd, req);
        char b[64];
        ::recv(fd, b, sizeof(b), 0); // the 200 OK (not needed, read to be polite)
    }
    ::close(fd);
    return ok;
}
inline void ev_loop()
{
    for (;;)
    {
        ::usleep(150000);
        unsigned dirty = 0;
        {
            std::lock_guard<std::mutex> lk(st().mx);
            dirty = st().ev_dirty;
            st().ev_dirty = 0;
        }
        std::vector<Sub> todo;
        {
            std::lock_guard<std::mutex> lk(sub_mx());
            const std::time_t now = std::time(nullptr);
            for (std::size_t i = 0; i < subs().size();)
                if (subs()[i].expires < now) subs().erase(subs().begin() + static_cast<long>(i));
                else ++i;
            for (Sub &s : subs())
                if (s.initial || (s.svc == "avt" && (dirty & 1u)) || (s.svc == "rc" && (dirty & 2u)))
                {
                    todo.push_back(s);
                    s.initial = false;
                    ++s.seq; // GENA: 0 for the initial event, then +1 per event
                }
        }
        for (const Sub &s : todo) ev_send(s, ev_body(s.svc));
    }
}
inline void ev_start()
{
    static std::atomic<bool> started{false};
    if (started.exchange(true)) return;
    std::thread(ev_loop).detach();
}

inline int http(int fd, const char *hdr_c, const char *body_c, std::size_t blen, const std::string &ip)
{
    const std::string hdr = hdr_c ? hdr_c : "";
    const std::string body = body_c && blen ? std::string(body_c, blen) : std::string();
    const std::size_t sp1 = hdr.find(' '), sp2 = hdr.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) return 0;
    const std::string method = hdr.substr(0, sp1), path = hdr.substr(sp1 + 1, sp2 - sp1 - 1);
    if (path.rfind("/dlna/", 0) != 0) return 0;
    if (method != "POST") PPL_I("dlna", "renderer: %s %s", method.c_str(), path.c_str()); // v8.75: who asks for what
    if (method == "SUBSCRIBE" || method == "UNSUBSCRIBE") // v8.93: GENA - keep the callback, send events
    {
        const std::string svc = path.find("/avt/") != std::string::npos ? "avt" : path.find("/rc/") != std::string::npos ? "rc" : "cm";
        const std::string old_sid = header_value(hdr, "SID");
        if (method == "UNSUBSCRIBE")
        {
            ev_unsubscribe(old_sid);
            reply(fd, "200 OK", "", "text/plain");
            return 1;
        }
        int timeout = 1800;
        const std::string to = header_value(hdr, "TIMEOUT");
        if (to.rfind("Second-", 0) == 0 && to != "Second-infinite") timeout = std::max(60, std::min(7200, std::atoi(to.c_str() + 7)));
        std::string sid;
        if (!old_sid.empty()) // renewal
        {
            if (!ev_renew(old_sid, timeout)) { reply(fd, "412 Precondition Failed", "", "text/plain"); return 1; }
            sid = old_sid;
        }
        else
        {
            static std::atomic<unsigned> seq{1};
            char b[96];
            std::snprintf(b, sizeof(b), "uuid:70736c61-7900-4000-8000-%012u", seq++);
            sid = b;
            const std::string cb = header_value(hdr, "CALLBACK");
            if (!ev_subscribe(sid, cb, svc, timeout)) { reply(fd, "412 Precondition Failed", "", "text/plain"); return 1; }
            PPL_I("dlna", "renderer: %s subscribed to %s events", ip.c_str(), svc.c_str());
        }
        reply(fd, "200 OK", "", "text/plain", "SID: " + sid + "\r\nTIMEOUT: Second-" + std::to_string(timeout) + "\r\n");
        return 1;
    }
    if (method == "GET" || method == "HEAD")
    {
        if (path == "/dlna/device.xml") reply(fd, "200 OK", device_xml(ip));
        else if (path == "/dlna/avt.xml") reply(fd, "200 OK", scpd("avt"));
        else if (path == "/dlna/rc.xml") reply(fd, "200 OK", scpd("rc"));
        else if (path == "/dlna/cm.xml") reply(fd, "200 OK", scpd("cm"));
        else reply(fd, "404 Not Found", "", "text/plain");
        return 1;
    }
    if (method != "POST") return 0;
    std::string act = header_value(hdr, "SOAPACTION");
    const std::size_t hash = act.find('#');
    act = hash == std::string::npos ? std::string() : act.substr(hash + 1);
    while (!act.empty() && (act.back() == '"' || act.back() == ' ')) act.pop_back();
    State &s = st();
    std::string out;
    const char *svc = path.find("/rc/") != std::string::npos ? "RenderingControl" : path.find("/cm/") != std::string::npos ? "ConnectionManager" : "AVTransport";
    {
        std::lock_guard<std::mutex> lk(s.mx);
        s.last = act;
        static const char *kTs[] = {"STOPPED", "PLAYING", "PAUSED_PLAYBACK", "TRANSITIONING"};
        const std::string meta_esc = xml_esc(s.meta);
        if (act == "SetAVTransportURI")
        {
            s.uri = xml_unesc(tag(body, "CurrentURI"));
            s.meta = xml_unesc(tag(body, "CurrentURIMetaData"));
            s.title = xml_unesc(tag(s.meta, "title"));
            const bool img = s.meta.find("imageItem") != std::string::npos || s.meta.find(":image/") != std::string::npos; // v8.93
            s.cmds.push_back("load|" + s.uri + "|" + s.title + "|" + (img ? "image" : ""));
            s.ev_dirty |= 1u;
            s.transport = 3;
        }
        else if (act == "SetNextAVTransportURI") // v10.02: gapless queue (BubbleUPnP, foobar2000, Windows playlists)
        {
            const std::string nu = xml_unesc(tag(body, "NextURI")), nm = xml_unesc(tag(body, "NextURIMetaData"));
            s.cmds.push_back("next|" + nu + "|" + xml_unesc(tag(nm, "title")));
        }
        else if (act == "Play") s.cmds.push_back("play");
        else if (act == "Pause") s.cmds.push_back("pause");
        else if (act == "Stop") s.cmds.push_back("stop");
        else if (act == "Seek")
        {
            const std::string unit = tag(body, "Unit"), target = tag(body, "Target");
            if (unit == "REL_TIME" || unit == "ABS_TIME") s.cmds.push_back("seek|" + std::to_string(parse_hms(target)));
        }
        else if (act == "GetTransportInfo")
            out = std::string("<CurrentTransportState>") + kTs[std::max(0, std::min(3, s.transport))] + "</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>";
        else if (act == "GetPositionInfo")
            out = "<Track>" + std::string(s.uri.empty() ? "0" : "1") + "</Track><TrackDuration>" + hms(s.dur) + "</TrackDuration><TrackMetaData>" + meta_esc +
                  "</TrackMetaData><TrackURI>" + xml_esc(s.uri) + "</TrackURI><RelTime>" + hms(s.pos) + "</RelTime><AbsTime>" + hms(s.pos) +
                  "</AbsTime><RelCount>2147483647</RelCount><AbsCount>2147483647</AbsCount>";
        else if (act == "GetMediaInfo")
            out = "<NrTracks>" + std::string(s.uri.empty() ? "0" : "1") + "</NrTracks><MediaDuration>" + hms(s.dur) + "</MediaDuration><CurrentURI>" + xml_esc(s.uri) +
                  "</CurrentURI><CurrentURIMetaData>" + meta_esc + "</CurrentURIMetaData><NextURI></NextURI><NextURIMetaData></NextURIMetaData>"
                  "<PlayMedium>NETWORK</PlayMedium><RecordMedium>NOT_IMPLEMENTED</RecordMedium><WriteStatus>NOT_IMPLEMENTED</WriteStatus>";
        else if (act == "GetTransportSettings") out = "<PlayMode>NORMAL</PlayMode><RecQualityMode>NOT_IMPLEMENTED</RecQualityMode>";
        else if (act == "GetDeviceCapabilities") out = "<PlayMedia>NETWORK</PlayMedia><RecMedia>NOT_IMPLEMENTED</RecMedia><RecQualityModes>NOT_IMPLEMENTED</RecQualityModes>";
        else if (act == "GetCurrentTransportActions") out = std::string("<Actions>") + (s.transport == 1 ? "Pause,Stop,Seek" : "Play,Stop,Seek") + "</Actions>";
        else if (act == "GetVolume") out = "<CurrentVolume>" + std::to_string(s.volume) + "</CurrentVolume>";
        else if (act == "SetVolume") { s.volume = std::max(0, std::min(100, std::atoi(tag(body, "DesiredVolume").c_str()))); s.cmds.push_back("vol|" + std::to_string(s.volume)); }
        else if (act == "GetMute") out = std::string("<CurrentMute>") + (s.mute ? "1" : "0") + "</CurrentMute>";
        else if (act == "SetMute") { const std::string m = tag(body, "DesiredMute"); s.mute = m == "1" || m == "true"; s.cmds.push_back(std::string("mute|") + (s.mute ? "1" : "0")); }
        else if (act == "ListPresets") out = "<CurrentPresetNameList>FactoryDefaults</CurrentPresetNameList>";
        else if (act == "SelectPreset") {}
        else if (act == "GetProtocolInfo") out = std::string("<Source></Source><Sink>") + sink_protocols() + "</Sink>";
        else if (act == "GetCurrentConnectionIDs") out = "<ConnectionIDs>0</ConnectionIDs>";
        else if (act == "GetCurrentConnectionInfo")
            out = "<RcsID>0</RcsID><AVTransportID>0</AVTransportID><ProtocolInfo></ProtocolInfo><PeerConnectionManager></PeerConnectionManager>"
                  "<PeerConnectionID>-1</PeerConnectionID><Direction>Input</Direction><Status>OK</Status>";
        else
        {
            PPL_W("dlna", "renderer: unknown action \"%s\"", act.c_str());
            reply(fd, "500 Internal Server Error",
                  "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><s:Fault><faultcode>s:Client</faultcode>"
                  "<faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>401</errorCode>"
                  "<errorDescription>Invalid Action</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>");
            return 1;
        }
    }
    if (act.rfind("Get", 0) != 0) PPL_I("dlna", "renderer: %s", act.c_str());
    reply(fd, "200 OK", soap(act.c_str(), svc, out));
    return 1;
}

// ---------- SSDP: answers every search for us, and announces itself every 30 s
inline void ssdp_loop(const std::atomic<bool> &running, std::string (*get_ip)())
{
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    int yes = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1900);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) { PPL_W("dlna", "SSDP: port 1900 busy"); ::close(fd); return; }
    ip_mreq m{};
    m.imr_multiaddr.s_addr = htonl(0xEFFFFFFA); // 239.255.255.250
    m.imr_interface.s_addr = htonl(INADDR_ANY);
    ::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m));
    timeval tv{1, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    const std::string dev = "urn:schemas-upnp-org:device:MediaRenderer:1";
    const std::string types[] = {"upnp:rootdevice", kUuid, dev, "urn:schemas-upnp-org:service:AVTransport:1",
                                 "urn:schemas-upnp-org:service:RenderingControl:1", "urn:schemas-upnp-org:service:ConnectionManager:1"};
    auto usn = [&](const std::string &t) { return t == kUuid ? std::string(kUuid) : std::string(kUuid) + "::" + t; };
    sockaddr_in grp{};
    grp.sin_family = AF_INET;
    grp.sin_port = htons(1900);
    grp.sin_addr.s_addr = htonl(0xEFFFFFFA);
    long long last_notify = 0;
    std::string joined_ip;   // b47: the LAN address the group was joined on (joined again when it changes)
    const long long boot_id = static_cast<long long>(::time(nullptr));   // b47: BOOTID.UPNP.ORG (UPnP 1.1)
    auto date_hdr = []() { char d[64]; const time_t t = ::time(nullptr); std::strftime(d, sizeof d, "%a, %d %b %Y %H:%M:%S GMT", ::gmtime(&t)); return std::string(d); };
    char buf[1536];
    PPL_I("dlna", "renderer \"%s\" listening (SSDP 1900, HTTP 2124)", psplay::net_name().c_str());
    while (running.load())
    {
        timeval now{};
        ::gettimeofday(&now, nullptr);
        const std::string ip = get_ip();
        if (!ip.empty() && ip != joined_ip)
        {   // b47: the multicast group on the LAN interface itself, and our announcements out of it (INADDR_ANY could
            // pick another interface: the iPhone / iPad apps that cast then never saw us)
            in_addr lan{};
            if (::inet_pton(AF_INET, ip.c_str(), &lan) == 1)
            {
                ip_mreq m2{};
                m2.imr_multiaddr.s_addr = htonl(0xEFFFFFFA);
                m2.imr_interface = lan;
                ::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m2, sizeof(m2));
                ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &lan, sizeof(lan));
                unsigned char ttl = 4;
                ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
                PPL_I("dlna", "SSDP: group joined on %s", ip.c_str());
            }
            joined_ip = ip;
            last_notify = 0;   // announce at once on the new address
        }
        if (!ip.empty() && enabled() && now.tv_sec - last_notify >= 30) // announce ourselves (b100: unless turned off)
        {
            last_notify = now.tv_sec;
            for (const std::string &t : types)
            {
                char msg[640];
                const int ml = std::snprintf(msg, sizeof(msg), "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nCACHE-CONTROL: max-age=1800\r\n"
                                             "LOCATION: http://%s:2124/dlna/device.xml\r\nNT: %s\r\nNTS: ssdp:alive\r\nSERVER: PS5/1.0 UPnP/1.0 PSPlay/8\r\nUSN: %s\r\n"
                                             "BOOTID.UPNP.ORG: %lld\r\nCONFIGID.UPNP.ORG: 1\r\n\r\n",
                                             ip.c_str(), t.c_str(), usn(t).c_str(), boot_id);
                ::sendto(fd, msg, static_cast<std::size_t>(ml), MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&grp), sizeof(grp));
            }
        }
        sockaddr_in src{};
        socklen_t sl = sizeof(src);
        const ssize_t n = ::recvfrom(fd, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr *>(&src), &sl);
        if (n <= 0 || ip.empty()) continue;
        buf[n] = 0;
        if (std::strncmp(buf, "M-SEARCH", 8) != 0 || !enabled()) continue;   // b100
        std::string req(buf), stv;
        { // ST: header
            std::string low = req;
            for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const std::size_t k = low.find("\nst:");
            if (k == std::string::npos) continue;
            std::size_t a = k + 4;
            while (a < req.size() && req[a] == ' ') ++a;
            stv = req.substr(a, req.find('\r', a) - a);
            while (!stv.empty() && (stv.back() == ' ' || stv.back() == '\t' || stv.back() == '\n')) stv.pop_back();   // b47: "ssdp:all " never matched
        }
        // b47: a search for a later version of our device / services is answered too (UPnP: a v1 device answers v1;
        // some phone apps search MediaRenderer:2 / AVTransport:2 only)
        if (stv.size() > 2 && stv.compare(stv.size() - 2, 2, ":2") == 0 && stv.find("schemas-upnp-org") != std::string::npos) stv.replace(stv.size() - 1, 1, "1");
        for (const std::string &t : types)
        {
            if (stv != "ssdp:all" && stv != t) continue;
            char rsp[640];
            const int rl = std::snprintf(rsp, sizeof(rsp), "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nDATE: %s\r\nEXT:\r\nLOCATION: http://%s:2124/dlna/device.xml\r\n"
                                         "SERVER: PS5/1.0 UPnP/1.0 PSPlay/8\r\nST: %s\r\nUSN: %s\r\nBOOTID.UPNP.ORG: %lld\r\nCONFIGID.UPNP.ORG: 1\r\n\r\n",
                                         date_hdr().c_str(), ip.c_str(), t.c_str(), usn(t).c_str(), boot_id);
            ::sendto(fd, rsp, static_cast<std::size_t>(rl), MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&src), sl);
        }
    }
    ::close(fd);
}
} // namespace dmr
} // namespace psplay
