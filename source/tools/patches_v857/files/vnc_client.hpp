// v8.57: remote desktop - a VNC client (libvncclient, built for the PS5 by tools/libbuild/build_libvncclient.sh).
// The connection runs in its own thread: it receives screen updates and sends the queued mouse and
// key events between them, so the main thread never touches the socket while the library reads it.
// The frame buffer is guarded by a mutex: the copy into the texture never shows half an update.
#pragma once
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <rfb/rfbclient.h>

namespace psplay
{
// libvncclient writes its messages through two global function pointers: send them to PS Play's log
// and keep the last error line, so the user sees the real reason ("bad password", ...).
inline std::mutex &vnc_log_mx() { static std::mutex m; return m; }
inline std::string &vnc_last_err() { static std::string s; return s; }
inline void (*&vnc_log_sink())(const char *) { static void (*f)(const char *) = nullptr; return f; }
inline void vnc_log_cb(const char *fmt, ...)
{
    char b[512];
    va_list ap; va_start(ap, fmt); std::vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
    std::size_t n = std::strlen(b); while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) b[--n] = 0;
    // some failures (e.g. "VNC connection failed: bad password") come through the normal log
    std::string low(b);
    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.find("fail") != std::string::npos || low.find("refused") != std::string::npos ||
        low.find("denied") != std::string::npos || low.find("error") != std::string::npos)
    { std::lock_guard<std::mutex> lk(vnc_log_mx()); vnc_last_err() = b; }
    if (vnc_log_sink()) vnc_log_sink()(b);
}
inline void vnc_err_cb(const char *fmt, ...)
{
    char b[512];
    va_list ap; va_start(ap, fmt); std::vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
    std::size_t n = std::strlen(b); while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) b[--n] = 0;
    { std::lock_guard<std::mutex> lk(vnc_log_mx()); vnc_last_err() = b; }
    if (vnc_log_sink()) vnc_log_sink()(b);
}
class VncSession
{
  public:
    enum State { idle = 0, connecting = 1, connected = 2, failed = 3 };
    ~VncSession() { stop(); }
    void start(const std::string &host, int port, const std::string &password)
    {
        stop();
        host_ = host; port_ = port > 0 ? port : 5900; pass_ = password;
        { std::lock_guard<std::mutex> lk(mx_); err_.clear(); events_.clear(); }
        quit_.store(false);
        dirty_.store(false);
        state_.store(connecting);
        th_ = std::thread([this] { run(); });
    }
    void stop()
    {
        quit_.store(true);
        if (th_.joinable()) th_.join();
        state_.store(idle);
    }
    int state() const { return state_.load(); }
    std::string error() const { std::lock_guard<std::mutex> lk(mx_); return err_; }
    int width() const { return w_.load(); }
    int height() const { return h_.load(); }
    // main thread: copy the screen if it changed (alpha forced to 255)
    bool take_frame(std::vector<std::uint8_t> &rgba, int &w, int &h)
    {
        if (!dirty_.exchange(false)) return false;
        std::lock_guard<std::mutex> lk(fb_mx_);
        if (!fb_ || w_.load() <= 0) return false;
        w = w_.load(); h = h_.load();
        rgba.assign(fb_, fb_ + static_cast<std::size_t>(w) * h * 4);
        for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        return true;
    }
    void pointer(int x, int y, int mask) { push({0, x, y, mask, false}); }
    void key(std::uint32_t keysym, bool down) { push({1, static_cast<int>(keysym), 0, 0, down}); }
    void type_text(const std::string &t)
    {
        for (unsigned char c : t)
        {
            const std::uint32_t ks = c >= 0x20 && c < 0x7f ? c : 0; // ASCII; other bytes skipped
            if (ks) { key(ks, true); key(ks, false); }
        }
    }

  private:
    struct Ev { int kind, a, b, c; bool down; };
    void push(const Ev &e) { std::lock_guard<std::mutex> lk(mx_); if (events_.size() < 512) events_.push_back(e); }
    static char *get_password(rfbClient *cl)
    {
        VncSession *s = static_cast<VncSession *>(rfbClientGetClientData(cl, reinterpret_cast<void *>(&tag_)));
        return strdup(s ? s->pass_.c_str() : "");
    }
    static void got_update(rfbClient *cl, int, int, int, int)
    {
        VncSession *s = static_cast<VncSession *>(rfbClientGetClientData(cl, reinterpret_cast<void *>(&tag_)));
        if (s) s->dirty_.store(true);
    }
    void fail(const std::string &e)
    {
        { std::lock_guard<std::mutex> lk(mx_); err_ = e; }
        state_.store(failed);
    }
    void run()
    {
        rfbClientLog = vnc_log_cb;
        rfbClientErr = vnc_err_cb;
        { std::lock_guard<std::mutex> lk(vnc_log_mx()); vnc_last_err().clear(); }
        rfbClient *cl = rfbGetClient(8, 3, 4); // 32-bit RGBX, red in the lowest byte = RGBA in memory
        if (!cl) { fail("no memory"); return; }
        rfbClientSetClientData(cl, reinterpret_cast<void *>(&tag_), this);
        cl->GetPassword = get_password;
        cl->GotFrameBufferUpdate = got_update;
        cl->serverHost = strdup(host_.c_str());
        cl->serverPort = port_;
        cl->appData.encodingsString = "tight zrle ultra copyrect hextile zlib corre rre raw";
        cl->appData.compressLevel = 6;
        cl->appData.qualityLevel = 7;
        if (!rfbInitClient(cl, nullptr, nullptr)) // frees the client itself on failure
        {
            std::string why;
            { std::lock_guard<std::mutex> lk(vnc_log_mx()); why = vnc_last_err(); }
            fail("cannot connect to " + host_ + ":" + std::to_string(port_) +
                 (why.empty() ? std::string(" (address, port, password, or the PC's VNC server is off)") : " - " + why));
            return;
        }
        { std::lock_guard<std::mutex> lk(fb_mx_); fb_ = cl->frameBuffer; w_.store(cl->width); h_.store(cl->height); }
        state_.store(connected);
        dirty_.store(true);
        while (!quit_.load())
        {
            std::deque<Ev> evs;
            { std::lock_guard<std::mutex> lk(mx_); evs.swap(events_); }
            for (const Ev &e : evs)
            {
                if (e.kind == 0) SendPointerEvent(cl, e.a, e.b, e.c);
                else SendKeyEvent(cl, static_cast<std::uint32_t>(e.a), e.down ? TRUE : FALSE);
            }
            const int n = WaitForMessage(cl, 20000);
            if (n < 0) { fail("connection lost"); break; }
            if (n > 0)
            {
                std::lock_guard<std::mutex> lk(fb_mx_);
                if (!HandleRFBServerMessage(cl)) { fail("connection closed by the PC"); break; }
                fb_ = cl->frameBuffer; // the server may resize the screen
                w_.store(cl->width); h_.store(cl->height);
            }
        }
        { std::lock_guard<std::mutex> lk(fb_mx_); fb_ = nullptr; }
        rfbClientCleanup(cl);
        if (state_.load() == connected) state_.store(idle);
    }
    static inline int tag_ = 0;
    std::string host_, pass_;
    int port_ = 5900;
    std::thread th_;
    std::atomic<bool> quit_{false}, dirty_{false};
    std::atomic<int> state_{idle}, w_{0}, h_{0};
    mutable std::mutex mx_;
    std::mutex fb_mx_;
    std::string err_;
    std::deque<Ev> events_;
    const std::uint8_t *fb_ = nullptr;
};
} // namespace psplay
