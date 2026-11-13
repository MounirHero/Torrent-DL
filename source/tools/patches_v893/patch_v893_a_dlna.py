# v8.93 (a): DLNA - photos cast from a phone, and state notifications.
#  - Photos: a cast image (URL ending .jpg/.png, or metadata of class imageItem / protocolInfo image/... - many apps send
#    photo URLs without an extension) is downloaded in the background (up to 40 MB, extension from its first bytes) to
#    /data/ps_play/cache/dlna and opened in the photo viewer; the next photo from the phone replaces it.
#  - GENA events: SUBSCRIBE now keeps the phone's CALLBACK (AVTransport, RenderingControl, ConnectionManager), renewals and
#    UNSUBSCRIBE are handled, the initial event is sent at once (required by UPnP) and then a LastChange NOTIFY whenever the
#    transport state, the content, the volume or mute change (not the position, as the spec says). Subscriptions expire
#    after their timeout. Before, SUBSCRIBE got a SID but no event was ever sent.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
d = load('src/psplay/dmr.hpp')
d = rep(d, '''#include <unistd.h>''', '''#include <unistd.h>
#include <ctime>
#include <fcntl.h>
#include <sys/select.h>
#include <thread>
#include <vector>''')
d = rep(d, '''    int volume = 100;
    bool mute = false;
};''', '''    int volume = 100;
    bool mute = false;
    unsigned ev_dirty = 0; // v8.93: 1 AVTransport, 2 RenderingControl changed since the last NOTIFY
};''')
d = rep(d, '''    std::lock_guard<std::mutex> lk(st().mx);
    st().transport = transport; st().pos = pos; st().dur = dur; st().volume = volume; st().mute = mute;
}''', '''    std::lock_guard<std::mutex> lk(st().mx);
    if (st().transport != transport) st().ev_dirty |= 1u; // v8.93: evented variables only (not the position)
    if (st().volume != volume || st().mute != mute) st().ev_dirty |= 2u;
    st().transport = transport; st().pos = pos; st().dur = dur; st().volume = volume; st().mute = mute;
}''')
d = rep(d, '''            s.cmds.push_back("load|" + s.uri + "|" + s.title);''', '''            const bool img = s.meta.find("imageItem") != std::string::npos || s.meta.find(":image/") != std::string::npos; // v8.93
            s.cmds.push_back("load|" + s.uri + "|" + s.title + "|" + (img ? "image" : ""));
            s.ev_dirty |= 1u;''')
d = rep(d, '''    if (method == "SUBSCRIBE" || method == "UNSUBSCRIBE")
    {
        static std::atomic<unsigned> seq{1};
        char sid[96];
        std::snprintf(sid, sizeof(sid), "uuid:70736c61-7900-4000-8000-%012u", seq++);
        reply(fd, "200 OK", "", "text/plain", method == "SUBSCRIBE" ? std::string("SID: ") + sid + "\\r\\nTIMEOUT: Second-1800\\r\\n" : std::string());
        return 1;
    }''', '''    if (method == "SUBSCRIBE" || method == "UNSUBSCRIBE") // v8.93: GENA - keep the callback, send events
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
        reply(fd, "200 OK", "", "text/plain", "SID: " + sid + "\\r\\nTIMEOUT: Second-" + std::to_string(timeout) + "\\r\\n");
        return 1;
    }''')
events = r'''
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
'''
d = rep(d, '''inline int http(int fd, const char *hdr_c, const char *body_c, std::size_t blen, const std::string &ip)''', events.lstrip('\n') + '''
inline int http(int fd, const char *hdr_c, const char *body_c, std::size_t blen, const std::string &ip)''')
save('src/psplay/dmr.hpp', d)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                const std::string rest = c.substr(5);
                const std::size_t sep = rest.rfind('|');
                const std::string url = rest.substr(0, sep), title = sep == std::string::npos ? std::string() : rest.substr(sep + 1);
                std::string low = url;
                for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (low.find(".jpg") != std::string::npos || low.find(".jpeg") != std::string::npos || low.find(".png") != std::string::npos)
                {
                    store_note_ = T("A photo was cast to the PS5: photos are not shown yet", "Una foto e' stata trasmessa alla PS5: le foto non sono ancora mostrate");
                    continue;
                }''', '''                // v8.93: load|url|title|kind (kind "image" from the DLNA metadata)
                std::string rest = c.substr(5), kind;
                const std::size_t k2 = rest.rfind('|');
                if (k2 != std::string::npos) { kind = rest.substr(k2 + 1); rest = rest.substr(0, k2); }
                const std::size_t sep = rest.rfind('|');
                const std::string url = rest.substr(0, sep), title = sep == std::string::npos ? std::string() : rest.substr(sep + 1);
                std::string low = url;
                for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (kind == "image" || low.find(".jpg") != std::string::npos || low.find(".jpeg") != std::string::npos || low.find(".png") != std::string::npos ||
                    low.find(".webp") != std::string::npos)
                {
                    dmr_photo_fetch(url, title);
                    continue;
                }''')
s = rep(s, '''    void dmr_tick(app::Feedback &feedback)
    {
        std::string c;''', '''    // v8.93: photos cast from a phone - downloaded in the background, then shown in the photo viewer
    std::mutex dmr_ph_mx_;
    std::string dmr_ph_ready_, dmr_ph_title_;
    std::atomic<int> dmr_ph_seq_{0};
    void dmr_photo_fetch(const std::string &url, const std::string &title)
    {
        const int n = ++dmr_ph_seq_;
        store_note_ = T("Receiving a photo...", "Ricezione di una foto...");
        PPL_I("dlna", "renderer: photo %s", psplay::redact_url(url).c_str());
        std::thread([this, url, title, n] {
            psplay::log::thread_enter("dlna_photo");
            std::string body;
            const int st = psplay::http_get(url, body, 40 << 20);
            const unsigned char *p = reinterpret_cast<const unsigned char *>(body.data());
            const char *ext = body.size() > 8 && p[0] == 0xFF && p[1] == 0xD8 ? "jpg" : body.size() > 8 && p[0] == 0x89 && p[1] == 'P' ? "png"
                              : body.size() > 12 && std::memcmp(p, "RIFF", 4) == 0 && std::memcmp(p + 8, "WEBP", 4) == 0 ? "webp"
                              : body.size() > 6 && std::memcmp(p, "GIF8", 4) == 0 ? "gif" : body.size() > 2 && p[0] == 'B' && p[1] == 'M' ? "bmp" : nullptr;
            if (st != 200 || !ext)
            {
                PPL_W("dlna", "renderer: photo not received (HTTP %d, %zu bytes)", st, body.size());
                std::lock_guard<std::mutex> lk(dmr_ph_mx_);
                if (n == dmr_ph_seq_.load()) { dmr_ph_ready_ = "!"; dmr_ph_title_.clear(); }
                return;
            }
            const std::string dir = std::string(psplay::dp("/data/ps_play/cache")) + "/dlna";
            ::mkdir(psplay::dp("/data/ps_play/cache"), 0777);
            ::mkdir(dir.c_str(), 0777);
            const std::string path = dir + "/cast_" + std::to_string(n % 4) + "." + ext; // a new name for each photo (the viewer caches by path)
            if (FILE *f = std::fopen(path.c_str(), "wb")) { std::fwrite(body.data(), 1, body.size(), f); std::fclose(f); }
            std::lock_guard<std::mutex> lk(dmr_ph_mx_);
            if (n == dmr_ph_seq_.load()) { dmr_ph_ready_ = path; dmr_ph_title_ = title; } // only the newest photo is shown
        }).detach();
    }
    void dmr_photo_tick(app::Feedback &feedback)
    {
        std::string path, title;
        {
            std::lock_guard<std::mutex> lk(dmr_ph_mx_);
            if (dmr_ph_ready_.empty()) return;
            path.swap(dmr_ph_ready_);
            title.swap(dmr_ph_title_);
        }
        if (path == "!") { store_note_ = T("The photo could not be received", "Impossibile ricevere la foto"); return; }
        {
            std::lock_guard<std::mutex> lk(ph_mx_);
            ph_failed_.erase(path + "#r0"); // the same name is reused every 4 photos
        }
        { // the texture of the photo that had this name before
            auto it = photo_tex_cache_.find(path + "#r0");
            if (it != photo_tex_cache_.end()) { if (it->second) glDeleteTextures(1, &it->second); photo_tex_cache_.erase(it); }
        }
        media_path_ = path;
        media_name_ = !title.empty() ? title : T("Photo from the phone", "Foto dal telefono");
        media_size_ = 0;
        page_accent_ = accent_or(Color::rgb(0x1abc9c));
        photo_from_gallery_ = false;
        photo_rot_ = 0;
        play_time_ = 0.0f;
        playing_ = false;
        apply_palette(false);
        page_ = Page::player;
        store_note_ = std::string(T("Photo from the phone: ", "Foto dal telefono: ")) + media_name_;
        feedback.play(audio::Cue::open, 0.9f);
    }
    void dmr_tick(app::Feedback &feedback)
    {
        dmr_photo_tick(feedback); // v8.93
        std::string c;''')
save('src/concepts/psplay.cpp', s)
print('patch_v893_a_dlna: ok')
