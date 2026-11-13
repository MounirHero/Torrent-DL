#include "psplay/dmr.hpp"
#include <sys/socket.h>
using namespace psplay;
static std::string call(const std::string &req, const std::string &body = "") {
    int sv[2]; ::socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    dmr::http(sv[0], req.c_str(), body.c_str(), body.size(), "127.0.0.1");
    ::close(sv[0]); char b[4096]; const ssize_t n = ::read(sv[1], b, sizeof(b) - 1); ::close(sv[1]); return n > 0 ? std::string(b, n) : "";
}
static std::string hdr(const std::string &r, const char *k) { auto p = r.find(k); if (p == std::string::npos) return ""; auto e = r.find("\r\n", p); return r.substr(p + strlen(k), e - p - strlen(k)); }
int main() {
    std::string r = call("SUBSCRIBE /dlna/avt/event HTTP/1.1\r\nCALLBACK: <http://127.0.0.1:18999/avt_cb>\r\nNT: upnp:event\r\nTIMEOUT: Second-300\r\n");
    printf("SUBSCRIBE avt -> %s | SID=%s | %s\n", r.substr(0, 15).c_str(), hdr(r, "SID: ").c_str(), hdr(r, "TIMEOUT: ").c_str());
    r = call("SUBSCRIBE /dlna/rc/event HTTP/1.1\r\nCALLBACK: <http://127.0.0.1:18999/rc_cb>\r\nNT: upnp:event\r\n");
    const std::string rc_sid = hdr(r, "SID: ");
    usleep(500000); puts("-- cambio stato: PLAYING");
    dmr::set_state(1, 5, 120, 100, false); usleep(400000);
    puts("-- stesso stato, solo la posizione avanza (nessuna notifica attesa)");
    dmr::set_state(1, 9, 120, 100, false); usleep(400000);
    puts("-- volume 40");
    dmr::set_state(1, 12, 120, 40, false); usleep(400000);
    puts("-- SetAVTransportURI con metadati di una foto (URL senza estensione)");
    std::string body = "<s:Envelope><s:Body><u:SetAVTransportURI><InstanceID>0</InstanceID><CurrentURI>http://10.0.0.5:8080/img?id=42</CurrentURI><CurrentURIMetaData>&lt;DIDL-Lite&gt;&lt;item&gt;&lt;dc:title&gt;Holiday&lt;/dc:title&gt;&lt;upnp:class&gt;object.item.imageItem.photo&lt;/upnp:class&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;</CurrentURIMetaData></u:SetAVTransportURI></s:Body></s:Envelope>";
    call("POST /dlna/avt/control HTTP/1.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI\"\r\n", body); usleep(400000);
    std::string c; while (dmr::pop_cmd(c)) printf("comando all'app: %s\n", c.c_str());
    r = call("UNSUBSCRIBE /dlna/rc/event HTTP/1.1\r\nSID: " + rc_sid + "\r\n"); printf("UNSUBSCRIBE rc -> %s\n", r.substr(0, 15).c_str());
    dmr::set_state(1, 15, 120, 70, false); usleep(400000); puts("-- volume 70 dopo UNSUBSCRIBE di rc (nessuna notifica rc attesa)");
    r = call("SUBSCRIBE /dlna/avt/event HTTP/1.1\r\nSID: uuid:non-esiste\r\nTIMEOUT: Second-300\r\n"); printf("rinnovo con SID sconosciuto -> %s\n", r.substr(0, 25).c_str());
}
