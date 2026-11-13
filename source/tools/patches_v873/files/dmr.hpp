// v8.73: PS Play as a DLNA / UPnP Media Renderer - phones and PCs can cast to the PS5 (Windows "Cast to device",
// BubbleUPnP, Web Video Caster, DLNA screen-mirroring apps...). Self-contained (standard C++ and sockets) so it can be
// tested on a PC. HTTP is served by the Web Panel on port 2124 (pp_webui.c hands /dlna/... and SUBSCRIBE here); SSDP
// runs on its own thread. The app takes commands with pop_cmd() and reports its state with set_state().
#pragma once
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
#include "psplay/plog.hpp"

namespace psplay
{
namespace dmr
{
static const char *kUuid = "uuid:7073696c-6c70-7073-6c61-79706c617930";
static const char *kName = "PS5 (PS Play)";
struct State
{
    std::mutex mx;
    std::deque<std::string> cmds;
    std::string uri, meta, title, last;
    int transport = 0; // 0 stopped, 1 playing, 2 paused, 3 transitioning
    double pos = 0, dur = 0;
    int volume = 100;
    bool mute = false;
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
           "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>" + kName + "</friendlyName>"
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
inline int http(int fd, const char *hdr_c, const char *body_c, std::size_t blen, const std::string &ip)
{
    const std::string hdr = hdr_c ? hdr_c : "";
    const std::string body = body_c && blen ? std::string(body_c, blen) : std::string();
    const std::size_t sp1 = hdr.find(' '), sp2 = hdr.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) return 0;
    const std::string method = hdr.substr(0, sp1), path = hdr.substr(sp1 + 1, sp2 - sp1 - 1);
    if (path.rfind("/dlna/", 0) != 0) return 0;
    if (method == "SUBSCRIBE" || method == "UNSUBSCRIBE")
    {
        static std::atomic<unsigned> seq{1};
        char sid[96];
        std::snprintf(sid, sizeof(sid), "uuid:70736c61-7900-4000-8000-%012u", seq++);
        reply(fd, "200 OK", "", "text/plain", method == "SUBSCRIBE" ? std::string("SID: ") + sid + "\r\nTIMEOUT: Second-1800\r\n" : std::string());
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
            s.cmds.push_back("load|" + s.uri + "|" + s.title);
            s.transport = 3;
        }
        else if (act == "SetNextAVTransportURI") {}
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
    char buf[1536];
    PPL_I("dlna", "renderer \"%s\" listening (SSDP 1900, HTTP 2124)", kName);
    while (running.load())
    {
        timeval now{};
        ::gettimeofday(&now, nullptr);
        const std::string ip = get_ip();
        if (!ip.empty() && now.tv_sec - last_notify >= 30) // announce ourselves
        {
            last_notify = now.tv_sec;
            for (const std::string &t : types)
            {
                char msg[640];
                const int ml = std::snprintf(msg, sizeof(msg), "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nCACHE-CONTROL: max-age=1800\r\n"
                                             "LOCATION: http://%s:2124/dlna/device.xml\r\nNT: %s\r\nNTS: ssdp:alive\r\nSERVER: PS5/1.0 UPnP/1.0 PSPlay/8\r\nUSN: %s\r\n\r\n",
                                             ip.c_str(), t.c_str(), usn(t).c_str());
                ::sendto(fd, msg, static_cast<std::size_t>(ml), MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&grp), sizeof(grp));
            }
        }
        sockaddr_in src{};
        socklen_t sl = sizeof(src);
        const ssize_t n = ::recvfrom(fd, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr *>(&src), &sl);
        if (n <= 0 || ip.empty()) continue;
        buf[n] = 0;
        if (std::strncmp(buf, "M-SEARCH", 8) != 0) continue;
        std::string req(buf), stv;
        { // ST: header
            std::string low = req;
            for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const std::size_t k = low.find("\nst:");
            if (k == std::string::npos) continue;
            std::size_t a = k + 4;
            while (a < req.size() && req[a] == ' ') ++a;
            stv = req.substr(a, req.find('\r', a) - a);
        }
        for (const std::string &t : types)
        {
            if (stv != "ssdp:all" && stv != t) continue;
            char rsp[640];
            const int rl = std::snprintf(rsp, sizeof(rsp), "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: http://%s:2124/dlna/device.xml\r\n"
                                         "SERVER: PS5/1.0 UPnP/1.0 PSPlay/8\r\nST: %s\r\nUSN: %s\r\n\r\n", ip.c_str(), t.c_str(), usn(t).c_str());
            ::sendto(fd, rsp, static_cast<std::size_t>(rl), MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&src), sl);
        }
    }
    ::close(fd);
}
} // namespace dmr
} // namespace psplay
