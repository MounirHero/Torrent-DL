// Torrent & DL (PTDL00000) - downloads and torrents only, built on PS Play's UI kit.
// The same eboot as PS Play: concept_registry() picks this concept when /app0/sce_sys/param.json says PTDL00000.
// The work is done by ptdld, its own background ELF (downloads, torrents, the web panel on port 7777): the app is
// its controller - control port 7778, one command per connection - and starts it through the ELF loader (9021)
// when it does not answer. Files go to /data/download (links) and /data/torrent (torrents and magnets), or to the folder
// chosen for each download: with "Ask where to save" on (Settings), a folder picker opens before a download starts.
#include "app/concept.hpp"
#include "concepts/concepts.hpp"
#include "psplay/qr.hpp"
#include "psplay/webpanel.hpp"
#include "ui/components/keyboard.hpp"
#include "ui/fonts.hpp"
#include "ui/glyphs.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
extern const unsigned char g_ptdld_elf[];
extern const unsigned long g_ptdld_elf_len;
extern const char g_ptdld_build[]; // the build of that service: what it answers to PING (tools/ptdld/build.sh)
}

namespace hui::concepts
{
namespace
{
using gfx::Color;
using gfx::Rect;

constexpr int kSetRows = 6; // Settings: the rows above the search sources
const Color kBg0 = Color::rgb(0x03120d), kBg1 = Color::rgb(0x0a2a20), kAcc = Color::rgb(0x34d399), kAccL = Color::rgb(0xa7f3d0),
            kAccDk = Color::rgb(0x022c22), kLime = Color::rgb(0x86efac), kWhite = Color::rgb(0xffffff), kSub = Color::rgb(0xb8d2c7),
            kDim = Color::rgb(0x7a9a8e), kRed = Color::rgb(0xfca5a5);

// ------------------------------------------------------------------ talking to ptdld
bool ctl(const std::string &cmd, std::string *out, int timeout_ms = 1500)
{
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(7778);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) { ::close(s); return false; }
    const std::string line = cmd + "\n";
    if (::send(s, line.data(), line.size(), 0) != static_cast<ssize_t>(line.size())) { ::close(s); return false; }
    char buf[4096];
    for (;;)
    {
        const ssize_t r = ::recv(s, buf, sizeof buf, 0);
        if (r <= 0) break;
        if (out) out->append(buf, static_cast<std::size_t>(r));
    }
    ::close(s);
    return true;
}
bool send_to_loader(const unsigned char *p, std::size_t n)
{   // the ELF loader takes the whole payload on one connection
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(9021);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool ok = ::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
    while (ok && n) { const ssize_t w = ::send(s, p, n, 0); if (w <= 0) ok = false; else { p += w; n -= static_cast<std::size_t>(w); } }
    ::close(s);
    return ok;
}
std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> v;
    std::size_t a = 0;
    for (;;) { const std::size_t b = s.find(sep, a); v.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
    return v;
}
bool unfinished_torrents(const std::string &tlist)
{   // TLIST: slot status progress ...   status 1-3 = on its way (paused or not), 4 = finished, 5 = error
    for (const auto &ln : split(tlist, '\n'))
    {
        const auto f = split(ln, '\t');
        if (ln == "." || f.size() < 3) continue;
        const int st = std::atoi(f[1].c_str());
        if (st >= 1 && st <= 3 && std::atoi(f[2].c_str()) < 100) return true;
    }
    return false;
}
std::string human(long long b)
{
    char t[32];
    if (b < 0) return "?";
    if (b >= 1073741824LL) std::snprintf(t, sizeof t, "%.1f GB", static_cast<double>(b) / 1073741824.0);
    else if (b >= 1048576LL) std::snprintf(t, sizeof t, "%.0f MB", static_cast<double>(b) / 1048576.0);
    else std::snprintf(t, sizeof t, "%lld KB", std::max(1LL, b / 1024));
    return t;
}
std::string speed(float kbps)
{
    char t[32];
    if (kbps >= 1024.0f) std::snprintf(t, sizeof t, "%.1f MB/s", static_cast<double>(kbps) / 1024.0);
    else std::snprintf(t, sizeof t, "%.0f KB/s", static_cast<double>(kbps));
    return t;
}
// Names come from anywhere now (any file, any link), so a cut must fall between two characters, never inside one:
// the first n bytes and "...", or "..." and the last n bytes.
std::string clip(const std::string &s, std::size_t n)
{
    if (s.size() <= n + 2) return s;
    std::size_t k = n;
    while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
    return s.substr(0, k) + "...";
}
std::string clip_tail(const std::string &s, std::size_t n)
{
    if (s.size() <= n + 2) return s;
    std::size_t k = s.size() - n;
    while (k < s.size() && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) ++k;
    return "..." + s.substr(k);
}
// The site a link points to ("https://cdn.example.org/a/b.iso" -> "cdn.example.org"). A row of the list has room for
// that, not for the whole link: a long one ran into the speed and the size on its right.
// the folder a file is in ("/data/download/a.iso" -> "/data/download")
std::string folder_of(const std::string &path)
{
    const std::size_t k = path.rfind('/');
    return k == std::string::npos || k == 0 ? path : path.substr(0, k);
}
std::string site_of(const std::string &url)
{
    std::size_t a = url.find("://");
    a = a == std::string::npos ? 0 : a + 3;
    const std::size_t b = url.find_first_of("/?#", a);
    std::string host = url.substr(a, b == std::string::npos ? std::string::npos : b - a);
    const std::size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1); // a link's user and password stay off the screen
    return clip(host, 34);
}

struct Item
{
    std::string id; // "12" for a link, "t1" for a torrent slot
    bool bt = false;
    std::string state; // queued active paused done error canceled seeding
    long long have = 0, total = -1;
    float kbps = 0.0f;
    int progress = 0, peers = 0;
    std::string label, dest, err, src;
    std::string origin; // PHONE = a link, UPLOAD = a file sent from the web panel (ptdld's LIST, after the URL)
};
struct Hit
{
    long long size = 0;
    int seeds = 0, peers = 0;
    std::string source, title, link;
};
// a row of the folder picker
struct DirRow
{
    enum Kind { here, make, up, folder, place, recent } kind = folder;
    std::string path;  // where the row leads (here: the folder shown)
    std::string label; // what it says
    std::string sub;   // the line under it
};
struct Src
{
    std::string key;         // built-in: the setting key (src_tpb, prowlarr_on...); custom: its name
    std::string name;        // what the row shows
    bool custom = false;     // a user-added Torznab source (removable on the console)
    bool on = false;
    bool avail = true;       // a Torznab address/URL is set (always true for the free built-ins)
};

class TorrentDl final : public app::Concept
{
  public:
    explicit TorrentDl(app::Context &context) : context_(context)
    {
        // not ppapp_set_base(): the UI kit's unpacked assets stay where PS Play put them (same eboot, same files);
        // Torrent & DL's own data is ptdld's (/data/ptdl/ptdld)
        ::mkdir("/data/ptdl", 0777);
        // the keyboard types a search, or the name of a new folder in the folder picker
        kbd_.on_text = [this](std::string_view t) { kbd_text().append(t.data(), t.size()); };
        kbd_.on_backspace = [this] { std::string &q = kbd_text(); if (!q.empty()) { do q.pop_back(); while (!q.empty() && (static_cast<unsigned char>(q.back()) & 0xC0) == 0x80); } };
        kbd_.on_done = [this]
        {
            kbd_open_ = false;
            if (!kbd_folder_) { start_search(); return; }
            kbd_folder_ = false;
            if (!folder_name_.empty()) list_dir(pick_.path, folder_name_);
        };
        kbd_.set_bounds({300, 260, 1320, 700});
        worker_ = std::thread([this] { loop(); });
    }
    ~TorrentDl() override
    {
        quit_ = true;
        if (worker_.joinable()) worker_.join();
    }
    const app::ConceptInfo &info() const override
    {
        static const app::ConceptInfo kInfo{"torrentdl", "Torrent & DL", "Downloads and torrents in the background", "src/concepts/torrentdl.cpp",
                                            audio::SoundSet::glass, Color::rgb(0x34d399), {}};
        return kInfo;
    }
    void update(const InputFrame &in, float dt, app::Feedback &fb) override;
    void draw(app::Frame &frame) const override;

  private:
    enum class Page { queue, details, search };
    app::Context &context_;
    std::thread worker_;
    std::atomic<bool> quit_{false};
    mutable std::mutex mx_;
    // what the worker reads from ptdld (under mx_)
    std::vector<Item> items_;
    std::vector<Hit> hits_;
    std::vector<Src> srcs_; // the search sources and their on/off state
    bool online_ = false, searching_ = false, search_ok_ = false;
    std::string pin_, ip_, status_;
    std::string svc_note_; // why the service of an older build is still the one running (in the header while it lasts)
    int max_dl_ = 3, max_tr_ = 3, cap_ = 0;
    bool ask_dir_ = true;                                            // a folder picker before each download
    std::string dir_dl_ = "/data/download", dir_tr_ = "/data/torrent"; // the default folders (links / torrents)
    // folder listings: the UI asks (a path, and maybe a folder to make in it first), the worker answers with the lines
    // of ptdld's DIRS; a request number keeps an old answer from landing on a newer view
    bool dir_req_ = false;
    std::string dir_req_path_, dir_req_mk_;
    int dir_seq_ = 0, dir_done_ = 0;
    std::string dir_out_, dir_err_;
    bool idx_set_ = false;
    long long free_ = -1;
    std::vector<std::string> pending_; // commands for the worker
    std::string search_q_;             // a search for the worker
    // the UI
    Page page_ = Page::queue;
    int tab_ = 0, sel_[4] = {0, 0, 0, 0}, opt_sel_ = 0, set_sel_ = 0, hit_sel_ = 0, filter_ = 0;
    bool opt_open_ = false, qr_open_ = false, kbd_open_ = false;
    std::string query_, note_;
    bool kbd_folder_ = false;  // the keyboard is naming a new folder
    std::string folder_name_;
    // the folder picker: where a download goes (mode add), or a default folder (dl / tr)
    struct Picker
    {
        bool open = false;
        enum Mode { add, dl, tr } mode = add;
        std::string link, title; // what is being downloaded (mode add)
        bool paused = false;     // added paused (Triangle in the search)
        std::string path;        // the folder shown; empty = the places
        std::vector<DirRow> rows;
        int sel = 0, asked = 0;  // asked: the request whose answer is awaited (0 = none)
        long long free = -1;
    } pick_;
    float note_t_ = 0.0f, clock_ = 0.0f;
    ui::Keyboard kbd_;

    void push(const std::string &c) { std::lock_guard<std::mutex> lk(mx_); pending_.push_back(c); }
    void notify(const std::string &s) { note_ = s; note_t_ = 3.0f; } // the UI thread only
    // from the worker: picked up by update() on the next frame (note_ is the UI thread's)
    std::string worker_note_;
    void post_note(const std::string &s) { std::lock_guard<std::mutex> lk(mx_); worker_note_ = s; }
    void loop();
    enum class Update { done, no_loader, failed }; // the new service answers / the old one stays / neither is there
    Update update_service(const char *what = "Updating the download service...");
    // Options > Restart the download service: asked by the UI, done by the worker (it waits on the service)
    std::atomic<bool> restart_req_{false};
    float restart_armed_ = 0.0f; // the first press with unfinished torrents: a second one within this time restarts
    void restart_service();
    void start_search() { std::lock_guard<std::mutex> lk(mx_); search_q_ = query_; searching_ = !query_.empty(); hits_.clear(); hit_sel_ = 0; }
    std::string &kbd_text() { return kbd_folder_ ? folder_name_ : query_; }
    // the folder picker
    void open_picker(Picker::Mode mode, const std::string &start, const std::string &link = {}, const std::string &title = {}, bool paused = false);
    void list_dir(const std::string &path, const std::string &make = {});
    void take_listing();
    void picker_input(const InputFrame &in, app::Feedback &fb);
    void serve_dirs(); // the worker's side
    void draw_picker(gfx::DrawList &l) const;
    std::vector<Item> tab_items(int tab) const;
    void act_on(const Item &it, const char *verb);
    void pause_all();
    // drawing
    void bg(gfx::DrawList &l) const;
    void header(gfx::DrawList &l) const;
    void hints(gfx::DrawList &l, const std::vector<std::pair<const char *, const char *>> &h) const;
    void glyph(gfx::DrawList &l, const Item &it, float cx, float cy, Color c) const;
    void draw_queue(gfx::DrawList &l) const;
    void draw_settings(gfx::DrawList &l) const;
    void draw_details(gfx::DrawList &l) const;
    void draw_search(gfx::DrawList &l) const;
    void draw_options(gfx::DrawList &l) const;
    void draw_qr(gfx::DrawList &l, float x, float y, float size) const;
    void draw_qr_overlay(gfx::DrawList &l) const;
};

// The service stays up with the app closed, so a new build of the app can find the service of an older build still
// running - and would go on talking to it, with none of what the new build brings. That one is replaced by the service
// this app carries, in an order that loses nothing on the way:
//  - what is coming down is paused first (the old service leaves only when none of its downloads is writing) and
//    started again in the new one, which loads its queue paused;
//  - the new service goes to the ELF loader BEFORE the old one is asked to leave, and waits for the old one's port
//    (tools/ptdld/ptdld_main.c): with no loader to take it, the old service is left alone and its downloads go on;
//  - torrents do not survive a restart of the service, so loop() comes here only when the old one has none unfinished.
TorrentDl::Update TorrentDl::update_service(const char *what)
{
    { std::lock_guard<std::mutex> lk(mx_); status_ = what; }
    const auto rows = [](const std::string &out)
    {   // LIST: id state have total kbps dest label err url ...   state 0 = queued, 1 = active, 2 = paused
        std::vector<std::vector<std::string>> v;
        for (const auto &ln : split(out, '\n'))
        {
            auto f = split(ln, '\t');
            if (ln != "." && f.size() >= 7) v.push_back(std::move(f));
        }
        return v;
    };
    // what tells a download from the others across the restart: its link (ids start again, and a file can still take
    // its real name while it starts), or the file for a service too old to give the link
    const auto key = [](const std::vector<std::string> &f) { return f.size() > 8 && !f[8].empty() ? f[8] : f[5]; };
    std::string out;
    std::vector<std::string> running, ids; // what was coming down: for the new service, and for the old one if it stays
    if (ctl("LIST", &out))
        for (const auto &f : rows(out))
            if (f[1] == "0" || f[1] == "1") { ctl("PAUSE " + f[0], nullptr); running.push_back(key(f)); ids.push_back(f[0]); }
    for (int i = 0; i < 20 && !quit_; ++i)
    {   // until none of them is writing any more
        out.clear();
        bool active = false;
        if (ctl("LIST", &out))
            for (const auto &f : rows(out)) active |= f[1] == "1";
        if (!active) break;
        ::usleep(250000);
    }
    if (!send_to_loader(g_ptdld_elf, g_ptdld_elf_len))
    {   // no ELF loader to start the new one: the old service stays, with its downloads running again
        for (const auto &id : ids) ctl("RESUME " + id, nullptr);
        return Update::no_loader;
    }
    ctl("QUIT", nullptr);
    bool up = false;
    for (int i = 0; i < 60 && !quit_ && !up; ++i)
    {   // the new one takes the port the old one lets go of, and answers once the old one has gone
        ::usleep(250000);
        std::string pong;
        up = ctl("PING", &pong, 500) && pong.find(g_ptdld_build) != std::string::npos;
    }
    out.clear();
    if (up && !running.empty() && ctl("LIST", &out))
        for (const auto &f : rows(out))
            if (f[1] == "2" && std::find(running.begin(), running.end(), key(f)) != running.end()) ctl("RESUME " + f[0], nullptr);
    return up ? Update::done : Update::failed;
}

// The service started again, by hand: what was coming down goes on in the new one (update_service), a service that
// is not there at all is simply started. For a service that went deaf - its web panel refusing connections after the
// console changed network, with the build before the panel learnt to reopen itself - without restarting the console.
void TorrentDl::restart_service()
{
    std::string pong;
    if (ctl("PING", &pong) && pong.find("ptdld") != std::string::npos)
    {
        const Update r = update_service("Restarting the download service...");
        post_note(r == Update::done ? "Download service restarted" : r == Update::no_loader ? "Not restarted: no ELF loader on port 9021"
                                                                                         : "The download service did not come back: is the ELF loader on?");
        return;
    }
    { std::lock_guard<std::mutex> lk(mx_); status_ = "Starting the download service..."; }
    if (!send_to_loader(g_ptdld_elf, g_ptdld_elf_len)) { post_note("Not started: no ELF loader on port 9021"); return; }
    bool up = false;
    for (int i = 0; i < 40 && !quit_ && !up; ++i) { ::usleep(250000); pong.clear(); up = ctl("PING", &pong) && pong.find("ptdld") != std::string::npos; }
    post_note(up ? "Download service started" : "The download service did not start: is the ELF loader on?");
}

void TorrentDl::loop()
{
    int tick = 0;
    bool tried_start = false, build_settled = false, old_kept = false;
    while (!quit_)
    {
        if (restart_req_.exchange(false)) restart_service();
        std::string pong, svc;
        bool up = ctl("PING", &pong) && pong.find("ptdld") != std::string::npos;
        if (up && !build_settled)
        {
            std::string tl;
            if (pong.find(g_ptdld_build) != std::string::npos) build_settled = true; // this app's own service
            else if (ctl("TLIST", &tl)) // the service of another build (no answer: look again on the next pass)
            {
                if (unfinished_torrents(tl)) svc = "Service update waits for the torrents to finish";
                else
                {   // nothing it would take away with it: this app's own takes its place (once: whatever answers after, stays)
                    build_settled = true;
                    const Update r = update_service();
                    old_kept = r == Update::no_loader;
                    up = r != Update::failed;
                    tried_start = up; // the old one left and the new one did not come: the start below has its one go
                }
            }
        }
        if (old_kept && up) svc = "Old download service in use: no ELF loader on port 9021";
        if (!up && !tried_start)
        {   // start ptdld: send it to the ELF loader, then wait for it
            tried_start = true;
            { std::lock_guard<std::mutex> lk(mx_); status_ = "Starting the download service..."; }
            send_to_loader(g_ptdld_elf, g_ptdld_elf_len);
            for (int i = 0; i < 40 && !quit_ && !up; ++i) { ::usleep(250000); pong.clear(); up = ctl("PING", &pong) && pong.find("ptdld") != std::string::npos; }
        }
        // commands from the UI
        std::vector<std::string> cmds;
        std::string q;
        { std::lock_guard<std::mutex> lk(mx_); cmds.swap(pending_); q.swap(search_q_); }
        for (const auto &c : cmds) ctl(c, nullptr);
        if (!q.empty())
        {
            std::string out;
            const bool ok = ctl("SEARCH\t" + q, &out, 40000);
            std::vector<Hit> hits;
            for (const auto &ln : split(out, '\n'))
            {
                const auto f = split(ln, '\t');
                if (f.size() < 6) continue;
                Hit h;
                h.size = std::atoll(f[0].c_str()); h.seeds = std::atoi(f[1].c_str()); h.peers = std::atoi(f[2].c_str());
                h.source = f[3]; h.title = f[4]; h.link = f[5];
                hits.push_back(std::move(h));
            }
            std::lock_guard<std::mutex> lk(mx_);
            hits_ = std::move(hits); searching_ = false; search_ok_ = ok;
        }
        // the queue
        std::vector<Item> items;
        std::string out;
        if (up && ctl("LIST", &out))
        {   // id state have total kbps dest label err source
            static const char *kSt[] = {"queued", "active", "paused", "done", "error", "canceled"};
            for (const auto &ln : split(out, '\n'))
            {
                const auto f = split(ln, '\t');
                if (f.size() < 7 || ln == ".") continue;
                Item it;
                it.id = f[0];
                const int st = std::atoi(f[1].c_str());
                it.state = st >= 0 && st < 6 ? kSt[st] : "queued";
                it.have = std::atoll(f[2].c_str()); it.total = std::atoll(f[3].c_str()); it.kbps = static_cast<float>(std::atof(f[4].c_str()));
                it.dest = f[5]; it.label = f[6].empty() ? f[5].substr(f[5].rfind('/') + 1) : f[6];
                if (f.size() > 7) it.err = f[7];
                if (f.size() > 8) it.src = f[8];
                if (f.size() > 9) it.origin = f[9];
                it.progress = it.total > 0 ? static_cast<int>(100 * it.have / it.total) : 0;
                items.push_back(std::move(it));
            }
        }
        out.clear();
        if (up && ctl("TLIST", &out))
        {   // slot status progress peers ready kbps paused name path error
            for (const auto &ln : split(out, '\n'))
            {
                const auto f = split(ln, '\t');
                if (f.size() < 8 || ln == ".") continue;
                const int st = std::atoi(f[1].c_str());
                if (st == 0) continue;
                Item it;
                it.bt = true; it.id = "t" + f[0];
                const bool paused = std::atoi(f[6].c_str()) != 0;
                it.state = paused ? "paused" : st == 5 ? "error" : st == 4 ? "seeding" : "active";
                it.progress = std::atoi(f[2].c_str()); it.peers = std::atoi(f[3].c_str()); it.kbps = static_cast<float>(std::atof(f[5].c_str()));
                it.label = f[7].empty() ? "Torrent" : f[7];
                it.dest = f[8]; // where its file is written, once the torrent knows its files
                if (f.size() > 9) it.err = f[9];
                items.push_back(std::move(it));
            }
        }
        std::string pin, sets, srcl;
        if (up && (tick % 5 == 0 || pin_.empty())) { ctl("PIN", &pin); ctl("SETTINGS", &sets); ctl("SRCLIST", &srcl); }
        std::vector<Src> srcs; bool have_srcs = false;
        if (!srcl.empty())
        {   // builtin\t<key>\t<name>\t<detail>\t<on>   |   custom\t<name>\t<set|unset>\t<on>
            have_srcs = true;
            for (const auto &ln : split(srcl, '\n'))
            {
                const auto f = split(ln, '\t');
                if (ln == "." || f.size() < 4) continue;
                Src s;
                if (f[0] == "builtin") { s.key = f[1]; s.name = f[2]; s.avail = f[3] != "unset"; s.on = f.size() > 4 && std::atoi(f[4].c_str()) != 0; }
                else if (f[0] == "custom") { s.key = f[1]; s.name = f[1]; s.custom = true; s.avail = f[2] == "set"; s.on = std::atoi(f[3].c_str()) != 0; }
                else continue;
                srcs.push_back(std::move(s));
            }
        }
        std::string ip = (tick % 10 == 0 || ip_.empty()) ? psplay::WebPanel::local_ip() : std::string();
        struct statvfs vs;
        const long long fr = ::statvfs("/data", &vs) == 0 ? static_cast<long long>(vs.f_bavail) * static_cast<long long>(vs.f_bsize) : -1;
        {
            std::lock_guard<std::mutex> lk(mx_);
            online_ = up;
            items_ = std::move(items);
            free_ = fr;
            if (!pin.empty()) pin_ = pin.substr(0, pin.find('\n'));
            if (!ip.empty()) ip_ = ip;
            if (!sets.empty())
            {
                const auto f = split(sets.substr(0, sets.find('\n')), '\t');
                if (f.size() >= 3) { max_dl_ = std::atoi(f[0].c_str()); max_tr_ = std::atoi(f[1].c_str()); cap_ = std::atoi(f[2].c_str()); idx_set_ = f.size() >= 5 && (!f[3].empty() || !f[4].empty()); }
                if (f.size() >= 10) { ask_dir_ = std::atoi(f[7].c_str()) != 0; if (!f[8].empty()) dir_dl_ = f[8]; if (!f[9].empty()) dir_tr_ = f[9]; }
            }
            if (have_srcs) srcs_ = std::move(srcs);
            status_ = up ? "" : "The download service is not running: is the ELF loader (port 9021) on?";
            svc_note_ = svc;
        }
        ++tick;
        for (int i = 0; i < 10 && !quit_; ++i) { serve_dirs(); ::usleep(100000); } // a folder listing is answered at once, not on the next pass
    }
}

// ------------------------------------------------------------------ the folder picker
void TorrentDl::serve_dirs()
{
    std::string path, mk;
    int seq;
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (!dir_req_) return;
        dir_req_ = false; path = dir_req_path_; mk = dir_req_mk_; seq = dir_seq_;
    }
    std::string err, out;
    if (!mk.empty())
    {   // a new folder first, then its (empty) listing
        std::string r;
        if (ctl("MKDIR\t" + path + "\t" + mk, &r) && r.rfind("OK ", 0) == 0) path = r.substr(3, r.find('\n') - 3);
        else err = "The folder could not be made";
    }
    if (!ctl("DIRS\t" + path, &out, 4000)) err = "The download service did not answer";
    std::lock_guard<std::mutex> lk(mx_);
    if (seq != dir_seq_) return; // the user has moved on: a newer request is waiting
    dir_out_ = out; dir_err_ = err; dir_done_ = seq;
}
void TorrentDl::list_dir(const std::string &path, const std::string &make)
{
    std::lock_guard<std::mutex> lk(mx_);
    dir_req_ = true; dir_req_path_ = path; dir_req_mk_ = make;
    pick_.asked = ++dir_seq_;
}
void TorrentDl::open_picker(Picker::Mode mode, const std::string &start, const std::string &link, const std::string &title, bool paused)
{
    pick_.open = true; pick_.mode = mode; pick_.link = link; pick_.title = title; pick_.paused = paused;
    pick_.path = start; pick_.rows.clear(); pick_.sel = 0; pick_.free = -1;
    list_dir(start);
}
// the answer to the last request, turned into rows
void TorrentDl::take_listing()
{
    std::string out, err;
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (!pick_.asked || dir_done_ != pick_.asked) return;
        pick_.asked = 0; out.swap(dir_out_); err.swap(dir_err_);
    }
    std::vector<DirRow> rows;
    std::string path, why;
    long long fr = -1;
    bool places = false;
    for (const auto &ln : split(out, '\n'))
    {
        const auto f = split(ln, '\t');
        if (ln == "." || f.empty()) continue;
        if (f[0] == "err" && f.size() > 1) why = f[1];
        else if (f[0] == "ok" && f.size() > 2) { path = f[1]; fr = std::atoll(f[2].c_str()); }
        else if (f[0] == "dir" && f.size() > 1) { DirRow r; r.kind = DirRow::folder; r.label = f[1]; rows.push_back(std::move(r)); }
        else if (f[0] == "place" && f.size() > 3)
        {
            places = true;
            DirRow r; r.kind = DirRow::place; r.path = f[1]; r.label = f[2];
            const long long pf = std::atoll(f[3].c_str());
            r.sub = f[1] + (pf >= 0 ? "  \xC2\xB7  " + human(pf) + " free" : std::string());
            rows.push_back(std::move(r));
        }
        else if (f[0] == "recent" && f.size() > 1)
        {
            places = true;
            DirRow r; r.kind = DirRow::recent; r.path = f[1]; r.label = f[1].substr(f[1].rfind('/') + 1); r.sub = f[1];
            rows.push_back(std::move(r));
        }
    }
    if (!why.empty() || (!places && path.empty()))
    {   // back to the places, with the reason
        notify(!why.empty() ? "This folder: " + why : !err.empty() ? err : "The download service did not answer");
        if (!pick_.path.empty()) { pick_.path.clear(); list_dir({}); }
        return;
    }
    if (!err.empty()) notify(err); // a new folder that could not be made: the folder it was for is shown again
    if (places) { pick_.path.clear(); pick_.rows = std::move(rows); pick_.sel = 0; pick_.free = -1; return; }
    for (auto &r : rows) r.path = path + "/" + r.label;
    std::vector<DirRow> head(3);
    head[0].kind = DirRow::here; head[0].path = path;
    head[0].label = pick_.mode == Picker::add ? (pick_.paused ? "Add it here (paused)" : "Download here") : "Use this folder";
    head[0].sub = path;
    head[1].kind = DirRow::make; head[1].label = "New folder"; head[1].sub = "Make a folder inside this one";
    const bool drive = path == "/data" || ((path.rfind("/mnt/usb", 0) == 0 || path.rfind("/mnt/ext", 0) == 0) && path.size() == 9);
    head[2].kind = DirRow::up; head[2].path = drive ? std::string() : folder_of(path);
    head[2].label = drive ? "Places and recent folders" : "Up"; head[2].sub = drive ? "Console storage, USB drives, the folders used last" : folder_of(path);
    rows.insert(rows.begin(), head.begin(), head.end());
    const std::string was = pick_.path;
    int sel = 0;
    if (was == path) sel = std::clamp(pick_.sel, 0, static_cast<int>(rows.size()) - 1);
    else
        for (std::size_t i = 3; i < rows.size(); ++i)
            if (rows[i].path == was) sel = static_cast<int>(i); // coming back up, the folder just left stays selected
    pick_.path = path; pick_.free = fr;
    pick_.rows = std::move(rows);
    pick_.sel = sel;
}
void TorrentDl::picker_input(const InputFrame &in, app::Feedback &fb)
{
    take_listing();
    Picker &p = pick_;
    const int n = static_cast<int>(p.rows.size());
    if (in.is_pressed(Action::back))
    {
        p.open = false;
        notify(p.mode == Picker::add ? "Not downloaded" : "Unchanged");
        fb.play(audio::Cue::modal_close, 0.8f);
        return;
    }
    if (p.asked) return; // a listing is on its way
    if (in.is_pressed(Action::down) && n) { if (p.sel + 1 < n) { ++p.sel; fb.play(audio::Cue::select, 0.4f); } }
    if (in.is_pressed(Action::up) && n) { if (p.sel > 0) { --p.sel; fb.play(audio::Cue::select, 0.4f); } }
    if (in.is_pressed(Action::north))
    {   // Triangle: one folder up; from a drive, the places
        if (p.path.empty()) return;
        const bool drive = p.path == "/data" || ((p.path.rfind("/mnt/usb", 0) == 0 || p.path.rfind("/mnt/ext", 0) == 0) && p.path.size() == 9);
        list_dir(drive ? std::string() : folder_of(p.path));
        fb.play(audio::Cue::select, 0.6f);
        return;
    }
    if (in.is_pressed(Action::west) && !p.path.empty())
    {   // Square: a new folder here
        folder_name_.clear(); kbd_folder_ = true; kbd_open_ = true; kbd_.enter();
        fb.play(audio::Cue::modal_open, 0.8f);
        return;
    }
    if (!in.is_pressed(Action::confirm) || !n) return;
    const DirRow &r = p.rows[static_cast<std::size_t>(std::clamp(p.sel, 0, n - 1))];
    fb.play(audio::Cue::select, 0.9f);
    if (r.kind == DirRow::make) { folder_name_.clear(); kbd_folder_ = true; kbd_open_ = true; kbd_.enter(); return; }
    if (r.kind != DirRow::here) { list_dir(r.path); return; }
    p.open = false;
    const std::string where = r.path;
    if (p.mode == Picker::add)
    {
        push((p.paused ? "ADD3P\t" : "ADD3\t") + where + "\t" + p.link);
        notify(clip((p.paused ? "Added, paused \xE2\x86\x92 " : "Downloading \xE2\x86\x92 ") + clip_tail(where, 30), 52));
    }
    else
    {
        std::lock_guard<std::mutex> lk(mx_);
        (p.mode == Picker::dl ? dir_dl_ : dir_tr_) = where;
        pending_.push_back(std::string("SET\t") + (p.mode == Picker::dl ? "dir_dl" : "dir_tr") + "\t" + where);
        note_ = "Default folder: " + clip_tail(where, 34); note_t_ = 3.0f;
    }
}

std::vector<Item> TorrentDl::tab_items(int tab) const
{
    std::vector<Item> v;
    std::lock_guard<std::mutex> lk(mx_);
    for (const auto &it : items_)
    {
        const bool done = it.state == "done" || (it.bt && it.state == "seeding");
        if ((tab == 0 && !it.bt && !done && it.state != "canceled") || (tab == 1 && it.bt && !done) || (tab == 2 && done)) v.push_back(it);
    }
    return v;
}
void TorrentDl::act_on(const Item &it, const char *verb)
{
    const std::string v = verb;
    if (it.bt)
    {
        const std::string slot = it.id.substr(1);
        if (v == "pause") push("TPAUSE " + slot + " 1");
        else if (v == "resume") push("TPAUSE " + slot + " 0");
        else if (v == "remove" || v == "cancel") push("TSTOP " + slot);
    }
    else if (v == "pause") push("PAUSE " + it.id);
    else if (v == "resume") push("RESUME " + it.id);
    else if (v == "cancel") push("CANCEL " + it.id);
    else if (v == "remove") push("REMOVE " + it.id);
}
void TorrentDl::pause_all()
{   // R2 and the menu: pause everything running, or resume everything when nothing runs
    bool any_active = false;
    for (const auto &it : tab_items(0)) any_active |= it.state == "active" || it.state == "queued";
    for (const auto &it : tab_items(1)) any_active |= it.state == "active";
    for (int t = 0; t < 2; ++t)
        for (const auto &it : tab_items(t)) act_on(it, any_active ? "pause" : "resume");
    notify(any_active ? "Everything paused" : "Everything resumed");
}

void TorrentDl::update(const InputFrame &in, float dt, app::Feedback &fb)
{
    clock_ += dt;
    if (note_t_ > 0.0f) note_t_ -= dt;
    if (restart_armed_ > 0.0f) restart_armed_ -= dt;
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (!worker_note_.empty()) { note_.swap(worker_note_); worker_note_.clear(); note_t_ = 3.5f; }
    }
    kbd_.update(dt);
    // the full-screen QR (touchpad)
    if (qr_open_)
    {
        if (in.is_pressed(Action::back) || in.is_pressed(Action::touch)) { qr_open_ = false; fb.play(audio::Cue::modal_close, 0.8f); }
        else if (in.is_pressed(Action::north)) { push("NEWPIN"); { std::lock_guard<std::mutex> lk(mx_); pin_.clear(); } notify("New PIN: devices must type it again"); fb.play(audio::Cue::select, 0.9f); }
        return;
    }
    if (kbd_open_)
    {
        if (in.is_pressed(Action::back) && kbd_text().empty()) { kbd_open_ = false; kbd_folder_ = false; return; }
        kbd_.handle(in, fb);
        return;
    }
    if (pick_.open) { picker_input(in, fb); return; }
    if (in.is_pressed(Action::touch)) { qr_open_ = true; fb.play(audio::Cue::modal_open, 0.8f); return; }
    std::vector<Item> list = tab_items(tab_);
    int &sel = sel_[tab_];
    sel = list.empty() ? 0 : std::clamp(sel, 0, static_cast<int>(list.size()) - 1);
    const Item *cur = list.empty() ? nullptr : &list[static_cast<std::size_t>(sel)];
    // the OPTIONS menu
    if (opt_open_)
    {
        const int n = 9;
        if (in.is_pressed(Action::back) || in.is_pressed(Action::menu)) { opt_open_ = false; restart_armed_ = 0.0f; fb.play(audio::Cue::modal_close, 0.8f); return; }
        if (in.is_pressed(Action::down)) opt_sel_ = (opt_sel_ + 1) % n;
        if (in.is_pressed(Action::up)) opt_sel_ = (opt_sel_ + n - 1) % n;
        const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
        static const int kCaps[] = {0, 512, 1024, 2048, 5120, 10240};
        if (d)
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (opt_sel_ == 4) { max_dl_ = std::clamp(max_dl_ + d, 1, 5); pending_.push_back("SET\tmax_dl\t" + std::to_string(max_dl_)); }
            if (opt_sel_ == 5) { max_tr_ = std::clamp(max_tr_ + d, 1, 3); pending_.push_back("SET\tmax_tr\t" + std::to_string(max_tr_)); }
            if (opt_sel_ == 6) { int k = 0; while (k < 5 && kCaps[k] != cap_) ++k; k = std::clamp(k + d, 0, 5); cap_ = kCaps[k]; pending_.push_back("SET\tcap\t" + std::to_string(cap_)); }
        }
        if (in.is_pressed(Action::confirm))
        {
            fb.play(audio::Cue::select, 0.9f);
            if (opt_sel_ == 0 && cur) { act_on(*cur, cur->state == "paused" || cur->state == "error" ? "resume" : "pause"); opt_open_ = false; }
            else if (opt_sel_ == 1 && cur) { act_on(*cur, "resume"); opt_open_ = false; notify("Trying again"); }
            else if (opt_sel_ == 2 && cur) { act_on(*cur, cur->bt ? "remove" : (cur->state == "done" ? "remove" : "cancel")); opt_open_ = false; notify("Removed from the list: the file stays"); }
            else if (opt_sel_ == 3 && cur)
            {   // delete with the file
                act_on(*cur, cur->bt ? "remove" : (cur->state == "done" ? "remove" : "cancel"));
                if (!cur->bt && !cur->dest.empty()) ::unlink(cur->dest.c_str());
                opt_open_ = false; notify("Deleted with the file");
            }
            else if (opt_sel_ == 7) { pause_all(); opt_open_ = false; }
            else if (opt_sel_ == 8)
            {   // restart the service; torrents that are not finished do not survive it, so with any of them it takes two presses
                bool torrents = false;
                { std::lock_guard<std::mutex> lk(mx_); for (const auto &it : items_) torrents |= it.bt && it.state != "done" && it.state != "error"; }
                if (torrents && restart_armed_ <= 0.0f) { restart_armed_ = 5.0f; notify("Unfinished torrents will have to be added again: press again to restart"); }
                else { restart_armed_ = 0.0f; restart_req_ = true; opt_open_ = false; notify("Restarting the download service..."); }
            }
        }
        return;
    }
    // the search page
    if (page_ == Page::search)
    {
        std::vector<Hit> hits;
        { std::lock_guard<std::mutex> lk(mx_); hits = hits_; }
        std::vector<Hit> shown;
        for (const auto &h : hits)
        {
            const bool mag = h.link.rfind("magnet:", 0) == 0;
            if (filter_ == 0 || (filter_ == 1 && mag) || (filter_ == 2 && !mag)) shown.push_back(h);
        }
        hit_sel_ = shown.empty() ? 0 : std::clamp(hit_sel_, 0, static_cast<int>(shown.size()) - 1);
        if (in.is_pressed(Action::back)) { page_ = Page::queue; fb.play(audio::Cue::modal_close, 0.8f); return; }
        if (in.is_pressed(Action::west)) { query_.clear(); kbd_open_ = true; kbd_.enter(); return; }
        if (in.is_pressed(Action::page_next)) filter_ = (filter_ + 1) % 3;
        if (in.is_pressed(Action::page_prev)) filter_ = (filter_ + 2) % 3;
        if (in.is_pressed(Action::down) && !shown.empty()) hit_sel_ = std::min(hit_sel_ + 1, static_cast<int>(shown.size()) - 1);
        if (in.is_pressed(Action::up)) hit_sel_ = std::max(hit_sel_ - 1, 0);
        if (!shown.empty() && (in.is_pressed(Action::confirm) || in.is_pressed(Action::north)))
        {
            const Hit &h = shown[static_cast<std::size_t>(hit_sel_)];
            const bool later = in.is_pressed(Action::north);
            bool ask; std::string start;
            { std::lock_guard<std::mutex> lk(mx_); ask = ask_dir_; start = h.link.rfind("magnet:", 0) == 0 ? dir_tr_ : dir_dl_; }
            if (ask) { open_picker(Picker::add, start, h.link, h.title, later); fb.play(audio::Cue::modal_open, 0.8f); return; }
            push((later ? "ADD2P\t" : "ADD2\t") + h.link); // ADD2P: added paused (ptdld)
            notify(later ? "Added to the queue, paused: Triangle starts it" : "Downloading: " + h.title);
            fb.play(audio::Cue::select, 0.9f);
        }
        return;
    }
    if (page_ == Page::details)
    {
        if (in.is_pressed(Action::back)) { page_ = Page::queue; fb.play(audio::Cue::modal_close, 0.8f); return; }
        if (cur && in.is_pressed(Action::north)) { act_on(*cur, cur->state == "paused" ? "resume" : "pause"); fb.play(audio::Cue::select, 0.9f); }
        return;
    }
    // the queue and the settings tab
    if (in.is_pressed(Action::page_next)) { tab_ = (tab_ + 1) % 4; fb.play(audio::Cue::select, 0.5f); }
    if (in.is_pressed(Action::page_prev)) { tab_ = (tab_ + 3) % 4; fb.play(audio::Cue::select, 0.5f); }
    if (in.is_pressed(Action::west)) { page_ = Page::search; if (query_.empty()) { kbd_open_ = true; kbd_.enter(); } fb.play(audio::Cue::modal_open, 0.8f); return; }
    if (in.is_pressed(Action::jump_next)) { pause_all(); fb.play(audio::Cue::select, 0.9f); return; }
    if (tab_ == 3)
    {   // settings: 0-2 are the number rows, 3-5 where downloads go, 6+ the search sources (toggle on/off, Options
        // removes a custom one)
        int nsrc; { std::lock_guard<std::mutex> lk(mx_); nsrc = static_cast<int>(srcs_.size()); }
        const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
        if (in.is_pressed(Action::down)) set_sel_ = std::min(set_sel_ + 1, kSetRows - 1 + nsrc);
        if (in.is_pressed(Action::up)) set_sel_ = std::max(set_sel_ - 1, 0);
        if (set_sel_ == 3)
        {   // ask where to save: Left = off, Right = on, Cross = flip
            std::lock_guard<std::mutex> lk(mx_);
            const bool want = in.is_pressed(Action::confirm) ? !ask_dir_ : d > 0 ? true : d < 0 ? false : ask_dir_;
            if (want != ask_dir_)
            {
                ask_dir_ = want;
                pending_.push_back(std::string("SET\task_dir\t") + (want ? "1" : "0"));
                fb.play(audio::Cue::select, 0.6f);
            }
            return;
        }
        if (set_sel_ == 4 || set_sel_ == 5)
        {   // a default folder: Cross opens the picker on it
            if (in.is_pressed(Action::confirm))
            {
                std::string start; { std::lock_guard<std::mutex> lk(mx_); start = set_sel_ == 4 ? dir_dl_ : dir_tr_; }
                open_picker(set_sel_ == 4 ? Picker::dl : Picker::tr, start);
                fb.play(audio::Cue::modal_open, 0.8f);
            }
            return;
        }
        if (set_sel_ <= 2)
        {
            if (d)
            {
                static const int kCaps[] = {0, 512, 1024, 2048, 5120, 10240};
                std::lock_guard<std::mutex> lk(mx_);
                if (set_sel_ == 0) { max_dl_ = std::clamp(max_dl_ + d, 1, 5); pending_.push_back("SET\tmax_dl\t" + std::to_string(max_dl_)); }
                if (set_sel_ == 1) { max_tr_ = std::clamp(max_tr_ + d, 1, 3); pending_.push_back("SET\tmax_tr\t" + std::to_string(max_tr_)); }
                if (set_sel_ == 2) { int k = 0; while (k < 5 && kCaps[k] != cap_) ++k; k = std::clamp(k + d, 0, 5); cap_ = kCaps[k]; pending_.push_back("SET\tcap\t" + std::to_string(cap_)); }
                fb.play(audio::Cue::select, 0.6f);
            }
        }
        else
        {   // a source row: Left = off, Right = on, Cross = flip, Options = remove (custom only)
            const int si = set_sel_ - kSetRows;
            std::lock_guard<std::mutex> lk(mx_);
            if (si < static_cast<int>(srcs_.size()))
            {
                Src &s = srcs_[static_cast<std::size_t>(si)];
                if (s.custom && in.is_pressed(Action::menu))
                {
                    pending_.push_back("SRCDEL\t" + s.key);
                    const std::string nm = s.name;
                    srcs_.erase(srcs_.begin() + si);
                    set_sel_ = std::min(set_sel_, kSetRows - 1 + static_cast<int>(srcs_.size()));
                    note_ = "Removed " + nm; note_t_ = 3.0f;
                    fb.play(audio::Cue::select, 0.8f);
                }
                else
                {
                    const bool want = in.is_pressed(Action::confirm) ? !s.on : d > 0 ? true : d < 0 ? false : s.on;
                    if (want != s.on)
                    {
                        s.on = want;
                        if (s.custom) pending_.push_back("SRCTOGGLE\t" + s.key);
                        else pending_.push_back(std::string("SET\t") + s.key + "\t" + (want ? "1" : "0"));
                        fb.play(audio::Cue::select, 0.6f);
                    }
                }
            }
        }
        return;
    }
    if (in.is_pressed(Action::down) && !list.empty()) sel = std::min(sel + 1, static_cast<int>(list.size()) - 1);
    if (in.is_pressed(Action::up)) sel = std::max(sel - 1, 0);
    if (in.is_pressed(Action::menu)) { opt_open_ = true; opt_sel_ = 0; fb.play(audio::Cue::modal_open, 0.8f); return; }
    if (!cur) return;
    if (in.is_pressed(Action::confirm)) { page_ = Page::details; fb.play(audio::Cue::modal_open, 0.8f); }
    if (in.is_pressed(Action::north)) { act_on(*cur, cur->state == "paused" || cur->state == "error" ? "resume" : "pause"); fb.play(audio::Cue::select, 0.9f); }
}

// ------------------------------------------------------------------ drawing
void TorrentDl::bg(gfx::DrawList &l) const
{
    l.gradient_rect({0, 0, 1920, 1080}, 0, kBg0, kBg1);
    l.circle(1700, 100, 440, kAcc.with_alpha(0.05f));
    l.circle(180, 1020, 400, Color::rgb(0x0e7a55, 0.06f));
}
void TorrentDl::glyph(gfx::DrawList &l, const Item &it, float cx, float cy, Color c) const
{
    if (it.state == "paused")
    {
        l.line(cx - 7, cy - 12, cx - 7, cy + 12, 5, c); l.line(cx + 7, cy - 12, cx + 7, cy + 12, 5, c);
    }
    else if (it.bt)
    {   // the magnet
        l.arc(cx, cy + 2, 14, 7, 0.0f, 3.14159f, c, false);
        l.line(cx - 14, cy + 2, cx - 14, cy - 14, 7, c); l.line(cx + 14, cy + 2, cx + 14, cy - 14, 7, c);
        l.rounded_rect({cx - 18, cy - 20, 8, 7}, 1, kWhite); l.rounded_rect({cx + 10, cy - 20, 8, 7}, 1, kWhite);
    }
    else
    {   // the download arrow
        l.line(cx, cy - 15, cx, cy + 7, 4, c); l.line(cx - 9, cy - 2, cx, cy + 8, 4, c); l.line(cx + 9, cy - 2, cx, cy + 8, 4, c);
        l.line(cx - 13, cy + 15, cx + 13, cy + 15, 4, c);
    }
}
void TorrentDl::header(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    Item mag; mag.bt = true;
    l.rounded_rect({80, 56, 58, 58}, 16, kAcc.with_alpha(0.18f));
    glyph(l, mag, 109, 88, kAcc);
    ui::text(l, f.title.font ? f.title : f.semibold, "TORRENT & DL", 160, 102, 52, kWhite);
    l.bordered_rect({640, 58, 460, 52}, 26, kWhite.with_alpha(0.07f), 2, kAcc.with_alpha(0.45f));
    ui::text(l, f.regular, "Search links and torrents", 680, 92, 21, kSub);
    ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::square, 1066, 84, 20);
    float total = 0.0f; long long fr;
    std::string svc;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const auto &it : items_) if (it.state == "active") total += it.kbps;
        fr = free_;
        svc = svc_note_;
    }
    l.rounded_rect({1330, 58, 292, 52}, 26, kWhite.with_alpha(0.07f));
    ui::text(l, f.semibold, "\xE2\x86\x93 " + speed(total), 1476, 92, 23, kWhite, gfx::Align::center);
    time_t t = ::time(nullptr); struct tm lt; localtime_r(&t, &lt); char hm[8]; std::snprintf(hm, sizeof hm, "%02d:%02d", lt.tm_hour, lt.tm_min);
    l.rounded_rect({1640, 58, 200, 52}, 26, kWhite.with_alpha(0.07f));
    ui::text(l, f.semibold, hm, 1740, 93, 26, kWhite, gfx::Align::center);
    static const char *kTabs[] = {"Downloads", "Torrents", "Completed", "Settings"};
    float x = 80;
    for (int i = 0; i < 4; ++i)
    {
        const std::size_t n = i < 3 ? tab_items(i).size() : 0;
        const std::string lab = kTabs[i] + (i < 3 ? "  " + std::to_string(n) : std::string());
        const float w = 60.0f + static_cast<float>(lab.size()) * 11.5f;
        const bool on = tab_ == i && page_ == Page::queue;
        l.rounded_rect({x, 136, w, 48}, 24, on ? kAcc : kWhite.with_alpha(0.07f));
        ui::text(l, f.semibold, lab, x + w / 2, 168, 22, on ? kAccDk : kSub, gfx::Align::center);
        x += w + 14;
    }
    if (!svc.empty())
    {   // the service of an older build is still the one running, and why: beside the tabs for as long as it lasts
        const float w = f.regular.measure(svc, 18) + 58;
        l.bordered_rect({x + 12, 140, w, 40}, 20, kAcc.with_alpha(0.08f), 1.5f, kAcc.with_alpha(0.40f));
        l.rounded_rect({x + 30, 155, 10, 10}, 5, kAccL);
        ui::text(l, f.regular, svc, x + 52, 166, 18, kAccL);
    }
    char fs[64]; std::snprintf(fs, sizeof fs, "/data  \xC2\xB7  %s free", fr >= 0 ? human(fr).c_str() : "?");
    ui::text(l, f.regular, fs, 1840, 168, 20, kSub, gfx::Align::right);
}
void TorrentDl::hints(gfx::DrawList &l, const std::vector<std::pair<const char *, const char *>> &h) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 990, 1920, 90}, 0, Color::rgb(0x000000, 0.35f));
    float x = 80;
    for (const auto &p : h)
    {
        const std::string k = p.first;
        ui::Button b = ui::Button::cross; bool glyphb = true;
        if (k == "x") b = ui::Button::cross; else if (k == "o") b = ui::Button::circle; else if (k == "sq") b = ui::Button::square; else if (k == "tri") b = ui::Button::triangle; else glyphb = false;
        if (glyphb) { ui::draw_button(l, f, ui::GlyphStyle::dark(), b, x + 15, 1035, 24); x += 38; }
        else { const float w = 18.0f + static_cast<float>(k.size()) * 10.0f; l.rounded_rect({x, 1020, w, 30}, 8, kWhite.with_alpha(0.16f)); ui::text(l, f.semibold, k, x + w / 2, 1041, 15, kWhite, gfx::Align::center); x += w + 10; }
        x += ui::text(l, f.regular, p.second, x, 1043, 20, kSub) + 40;
    }
}
void TorrentDl::draw_qr(gfx::DrawList &l, float x, float y, float size) const
{
    std::string pin, ip;
    { std::lock_guard<std::mutex> lk(mx_); pin = pin_; ip = ip_; }
    const std::string url = "http://" + (ip.empty() ? std::string("0.0.0.0") : ip) + ":7777/?pin=" + pin;
    std::vector<std::uint8_t> m;
    const int n = psplay::qr_encode(url.c_str(), m);
    l.rounded_rect({x, y, size, size}, size * 0.06f, Color::rgb(0xecfdf5));
    if (n <= 0) return;
    const float pad = size * 0.07f, cell = (size - 2 * pad) / static_cast<float>(n);
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < n; ++c)
            if (m[static_cast<std::size_t>(r * n + c)]) l.rounded_rect({x + pad + c * cell, y + pad + r * cell, cell + 0.4f, cell + 0.4f}, cell * 0.25f, kAccDk);
}
void TorrentDl::draw_queue(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const std::vector<Item> list = tab_items(tab_);
    const int sel = list.empty() ? 0 : std::clamp(sel_[tab_], 0, static_cast<int>(list.size()) - 1);
    const int first = std::max(0, sel - 4);
    std::string status;
    { std::lock_guard<std::mutex> lk(mx_); status = status_; }
    if (list.empty())
    {
        l.rounded_rect({80, 214, 1140, 300}, 22, kWhite.with_alpha(0.04f));
        ui::text(l, f.semibold, status.empty() ? (tab_ == 2 ? "Nothing finished yet" : "Nothing here yet") : status, 650, 340, 28, kWhite, gfx::Align::center);
        ui::text(l, f.regular, "Add links, magnets, torrents or any file from your phone or PC: scan the QR code", 650, 386, 20, kSub, gfx::Align::center);
    }
    for (int k = first; k < static_cast<int>(list.size()) && k < first + 5; ++k)
    {
        const Item &it = list[static_cast<std::size_t>(k)];
        const float y = 214 + static_cast<float>(k - first) * 144;
        const bool focus = k == sel;
        if (focus) l.shadow({80, y, 1140, 128}, 22, 18, Color::rgb(0x000000, 0.45f));
        l.bordered_rect({80, y, 1140, 128}, 22, kWhite.with_alpha(focus ? 0.12f : 0.06f), focus ? 3.0f : 0.0f, focus ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        const Color col = it.state == "active" ? kAcc : it.state == "seeding" || it.state == "done" ? kLime : it.state == "error" ? kRed : kDim;
        l.rounded_rect({106, y + 26, 76, 76}, 18, col.with_alpha(0.17f));
        glyph(l, it, 144, y + 64, col);
        ui::text(l, f.semibold, clip(it.label, 50), 210, y + 50, 27, kWhite);
        const bool sent = !it.bt && it.origin == "UPLOAD"; // a file sent from the web panel, not a link
        std::string sub = (it.bt ? "Torrent" : sent ? "Sent from the web panel" : "Direct link") + std::string("  \xC2\xB7  ");
        if (!it.err.empty() && it.state == "error") sub += it.err;
        else if (it.bt) sub += std::to_string(it.peers) + " peers" + (it.dest.empty() ? std::string() : "  \xE2\x86\x92  " + clip_tail(folder_of(it.dest), 40));
        else sub += (it.src.empty() ? std::string() : site_of(it.src) + "  \xE2\x86\x92  ") + clip_tail(folder_of(it.dest), 40);
        ui::text(l, f.regular, sub, 210, y + 84, 19, it.state == "error" ? kRed : kSub);
        if (it.state != "done")
        {
            l.rounded_rect({210, y + 100, 760, 9}, 4.5f, kWhite.with_alpha(0.11f));
            const float fr = std::clamp(static_cast<float>(it.progress) / 100.0f, 0.0f, 1.0f);
            if (fr > 0) l.gradient_rect_h({210, y + 100, std::max(9.0f, 760 * fr), 9}, 4.5f, it.state == "paused" ? kDim : kAcc, it.state == "paused" ? kDim : kAccL);
        }
        const std::string pct = it.state == "done" ? "Done" : it.state == "seeding" ? "Seeding" : it.state == "paused" ? "Paused" : it.state == "queued" ? "Queued" : it.state == "error" ? "Error" : std::to_string(it.progress) + "%";
        ui::text(l, f.semibold, pct, 1190, y + 52, 27, col, gfx::Align::right);
        std::string right;
        if (it.state == "active" && it.kbps > 0) right = speed(it.kbps);
        if (!it.bt && it.total > 0) right += (right.empty() ? "" : "  \xC2\xB7  ") + human(it.have) + " / " + human(it.total);
        ui::text(l, f.regular, right, 1190, y + 88, 19, kSub, gfx::Align::right);
    }
    // the details of the selected item
    l.shadow({1260, 214, 580, 382}, 28, 20, Color::rgb(0x000000, 0.35f));
    l.rounded_rect({1260, 214, 580, 382}, 28, kWhite.with_alpha(0.07f));
    ui::text(l, f.title.font ? f.title : f.semibold, "DETAILS", 1296, 262, 32, kAccL);
    if (!list.empty())
    {
        const Item &it = list[static_cast<std::size_t>(sel)];
        ui::text(l, f.semibold, clip(it.label, 36), 1296, 300, 22, kWhite);
        l.ring(1386, 410, 72, 13, kWhite.with_alpha(0.11f));
        l.arc(1386, 410, 72, 13, -1.5708f, 6.2832f * std::clamp(static_cast<float>(it.progress) / 100.0f, 0.0f, 1.0f), kAcc);
        ui::text(l, f.semibold, std::to_string(it.progress) + "%", 1386, 420, 32, kWhite, gfx::Align::center);
        const std::string a = it.state == "active" ? speed(it.kbps) : it.state;
        ui::text(l, f.regular, "Speed / state", 1490, 360, 16, kDim); ui::text(l, f.semibold, a, 1490, 388, 22, kWhite);
        ui::text(l, f.regular, it.bt ? "Peers" : "Downloaded", 1490, 424, 16, kDim);
        ui::text(l, f.semibold, it.bt ? std::to_string(it.peers) : (it.total > 0 ? human(it.have) + " / " + human(it.total) : human(it.have)), 1490, 452, 22, kWhite);
        const std::string dest = clip_tail(it.dest, 50);
        ui::text(l, f.regular, dest, 1296, 560, 15, kSub);
    }
    // the QR card
    l.bordered_rect({1260, 616, 580, 308}, 28, kAcc.with_alpha(0.10f), 2, kAcc.with_alpha(0.55f));
    draw_qr(l, 1286, 642, 256);
    ui::text(l, f.title.font ? f.title : f.semibold, "ADD FROM YOUR", 1566, 682, 28, kAccL);
    ui::text(l, f.title.font ? f.title : f.semibold, "PHONE OR PC", 1566, 714, 28, kAccL);
    ui::text(l, f.regular, "Paste a link or magnet,", 1566, 752, 17, kSub);
    ui::text(l, f.regular, "send any file, or search.", 1566, 776, 17, kSub);
    std::string pin, ip;
    { std::lock_guard<std::mutex> lk(mx_); pin = pin_; ip = ip_; }
    l.rounded_rect({1566, 790, 250, 36}, 18, Color::rgb(0x000000, 0.28f));
    ui::text(l, f.semibold, (ip.empty() ? std::string("...") : ip) + ":7777", 1691, 815, 17, kWhite, gfx::Align::center);
    ui::text(l, f.regular, "PIN", 1566, 864, 16, kDim);
    std::string sp; for (char c : pin) { sp += c; sp += ' '; }
    ui::text(l, f.semibold, sp.empty() ? "..." : sp, 1610, 868, 26, kWhite);
    ui::text(l, f.regular, "Keeps going with the app closed", 1566, 900, 14, kDim);
}
void TorrentDl::draw_settings(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    int md, mt, cp; bool ask; std::string ip, pin, ddl, dtr; std::vector<Src> srcs;
    { std::lock_guard<std::mutex> lk(mx_); md = max_dl_; mt = max_tr_; cp = cap_; ask = ask_dir_; ddl = dir_dl_; dtr = dir_tr_; ip = ip_; pin = pin_; srcs = srcs_; }
    const std::string capt = cp <= 0 ? std::string("No limit") : cp >= 1024 ? std::to_string(cp / 1024) + " MB/s" : std::to_string(cp) + " KB/s";
    // the numbers (Left/Right), then where downloads go: ask each time (on/off), and the two default folders (Cross)
    const std::pair<std::string, std::string> rows[kSetRows] = {{"Simultaneous downloads", std::to_string(md)}, {"Active torrents at once", std::to_string(mt)},
        {"Total speed limit", capt}, {"Ask where to save each download", ask ? "On" : "Off"}, {"Default folder for links", ddl}, {"Default folder for torrents", dtr}};
    for (int i = 0; i < kSetRows; ++i)
    {
        const float y = 214 + i * 68; const bool on = i == set_sel_;
        l.bordered_rect({80, y, 1140, 58}, 18, kWhite.with_alpha(on ? 0.12f : 0.06f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, rows[i].first, 112, y + 38, 23, kWhite);
        if (i <= 2) ui::text(l, f.semibold, "<  " + rows[i].second + "  >", 1190, y + 38, 23, on ? kAcc : kSub, gfx::Align::right);
        else if (i == 3) ui::text(l, f.semibold, rows[i].second, 1190, y + 38, 23, ask ? kAcc : kDim, gfx::Align::right);
        else
        {   // a folder: its path, and how to change it
            float x = 1190;
            if (on) { x -= ui::text(l, f.regular, "Change", x, y + 37, 18, kAccL, gfx::Align::right) + 8; ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::cross, x - 12, y + 30, 20); x -= 40; }
            ui::text(l, f.regular, clip_tail(rows[i].second, on ? 34 : 44), x, y + 38, 20, on ? kWhite : kSub, gfx::Align::right);
        }
    }
    // the search sources: every row toggles on/off; a custom row is removed with Options
    const int nsrc = static_cast<int>(srcs.size());
    const int sel_src = set_sel_ >= kSetRows ? set_sel_ - kSetRows : -1;
    const int kRows = 6;
    int top = 0;
    if (nsrc > kRows && sel_src >= 0) top = std::clamp(sel_src - kRows / 2, 0, nsrc - kRows);
    l.rounded_rect({80, 632, 1140, 340}, 20, kWhite.with_alpha(0.04f));
    ui::text(l, f.semibold, "SEARCH SOURCES", 112, 668, 20, kAccL);
    ui::text(l, f.regular, sel_src >= 0 && sel_src < nsrc && srcs[static_cast<std::size_t>(sel_src)].custom ? "Left/Right on-off  \xC2\xB7  Options removes" : "Left/Right on-off",
             1190, 668, 17, kDim, gfx::Align::right);
    if (nsrc == 0) ui::text(l, f.regular, "Loading sources from the service...", 112, 728, 20, kSub);
    for (int r = 0; r < kRows && top + r < nsrc; ++r)
    {
        const int si = top + r; const Src &s = srcs[static_cast<std::size_t>(si)]; const bool on = si == sel_src;
        const float y = 690 + r * 44;
        l.bordered_rect({96, y, 1108, 38}, 12, kWhite.with_alpha(on ? 0.12f : 0.035f), on ? 2.5f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, s.custom ? s.name + "  \xC2\xB7 custom" : s.name, 120, y + 26, 22, kWhite);
        if (!s.avail) ui::text(l, f.regular, "no address", 1072, y + 26, 17, kDim, gfx::Align::right);
        ui::text(l, f.semibold, s.on ? "On" : "Off", 1184, y + 26, 22, s.on ? kAcc : kDim, gfx::Align::right);
    }
    if (top > 0) ui::text(l, f.regular, "\xE2\x96\xB2", 1000, 668, 16, kDim, gfx::Align::right);
    if (top + kRows < nsrc) ui::text(l, f.regular, "\xE2\x96\xBC", 1184, 962, 16, kDim, gfx::Align::right);
    // the QR and how to reach the web panel (where sources can also be added)
    draw_qr(l, 1286, 214, 300);
    ui::text(l, f.semibold, "Web panel", 1286, 566, 23, kWhite);
    ui::text(l, f.semibold, "http://" + (ip.empty() ? std::string("...") : ip) + ":7777", 1286, 602, 21, kAccL);
    ui::text(l, f.regular, "PIN " + (pin.empty() ? std::string("...") : pin), 1286, 636, 20, kSub);
    ui::text(l, f.regular, "Add or edit sources from the", 1286, 694, 18, kDim);
    ui::text(l, f.regular, "panel too.", 1286, 718, 18, kDim);
    ui::text(l, f.regular, ask ? "You choose the folder before" : "Downloads go to the default", 1286, 768, 18, kDim);
    ui::text(l, f.regular, ask ? "each download starts." : "folders set here.", 1286, 792, 18, kDim);
    ui::text(l, f.regular, "Keeps running with the app closed.", 1286, 842, 18, kDim);
}
void TorrentDl::draw_details(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const std::vector<Item> list = tab_items(tab_);
    if (list.empty()) return;
    const Item &it = list[static_cast<std::size_t>(std::clamp(sel_[tab_], 0, static_cast<int>(list.size()) - 1))];
    l.rounded_rect({80, 150, 1760, 820}, 30, kWhite.with_alpha(0.06f));
    ui::text(l, f.title.font ? f.title : f.semibold, it.bt ? "TORRENT" : it.origin == "UPLOAD" ? "SENT FROM THE WEB PANEL" : "DIRECT LINK", 130, 220, 40, kAccL);
    ui::text(l, f.semibold, clip(it.label, 96), 130, 280, 32, kWhite);
    l.ring(330, 520, 150, 22, kWhite.with_alpha(0.11f));
    l.arc(330, 520, 150, 22, -1.5708f, 6.2832f * std::clamp(static_cast<float>(it.progress) / 100.0f, 0.0f, 1.0f), kAcc);
    ui::text(l, f.semibold, std::to_string(it.progress) + "%", 330, 540, 56, kWhite, gfx::Align::center);
    const std::pair<std::string, std::string> rows[] = {
        {"State", it.state},
        {"Speed", it.state == "active" ? speed(it.kbps) : std::string("-")},
        {it.bt ? "Peers" : "Downloaded", it.bt ? std::to_string(it.peers) : human(it.have) + (it.total > 0 ? " of " + human(it.total) : std::string())},
        {"Saved to", it.dest.empty() ? std::string("known once the torrent has its files") : it.dest},
        {"Source", !it.src.empty() ? it.src : std::string(it.bt ? "torrent" : it.origin == "UPLOAD" ? "a file sent from the web panel" : "link")},
        {"Error", it.err.empty() ? std::string("none") : it.err}};
    for (int i = 0; i < 6; ++i)
    {
        ui::text(l, f.regular, rows[i].first, 600, 380 + i * 80, 20, kDim);
        ui::text(l, f.semibold, clip_tail(rows[i].second, 78), 600, 412 + i * 80, 26, i == 5 && !it.err.empty() ? kRed : kWhite);
    }
}
void TorrentDl::draw_search(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    std::vector<Hit> hits; bool busy, ok;
    { std::lock_guard<std::mutex> lk(mx_); hits = hits_; busy = searching_; ok = search_ok_; }
    l.bordered_rect({420, 52, 940, 64}, 32, kWhite.with_alpha(0.10f), 3, Color::rgb(0xecfdf5));
    ui::text(l, f.semibold, query_.empty() ? std::string("Type what you are looking for") : query_, 470, 96, 28, query_.empty() ? kDim : kWhite);
    static const char *kF[] = {"All", "Torrents", "Direct links"};
    float x = 1390;
    for (int i = 0; i < 3; ++i)
    {
        const float w = 40.0f + static_cast<float>(std::strlen(kF[i])) * 11.0f;
        l.rounded_rect({x, 60, w, 48}, 24, filter_ == i ? kAcc : kWhite.with_alpha(0.07f));
        ui::text(l, f.semibold, kF[i], x + w / 2, 92, 20, filter_ == i ? kAccDk : kSub, gfx::Align::center);
        x += w + 10;
    }
    std::vector<Hit> shown;
    for (const auto &h : hits)
    {
        const bool mag = h.link.rfind("magnet:", 0) == 0;
        if (filter_ == 0 || (filter_ == 1 && mag) || (filter_ == 2 && !mag)) shown.push_back(h);
    }
    if (busy) ui::text(l, f.semibold, "Searching...", 650, 360, 28, kWhite, gfx::Align::center);
    else if (shown.empty())
    {
        ui::text(l, f.semibold, query_.empty() ? "Press Square to search" : ok ? "No results" : "The search did not answer", 650, 340, 28, kWhite, gfx::Align::center);
        if (query_.empty()) ui::text(l, f.regular, "Searches Torrents-CSV, The Pirate Bay, YTS, EZTV, NYAA and any sources you add in Settings", 650, 384, 20, kSub, gfx::Align::center);
    }
    const int first = std::max(0, hit_sel_ - 7);
    for (int k = first; k < static_cast<int>(shown.size()) && k < first + 8; ++k)
    {
        const Hit &h = shown[static_cast<std::size_t>(k)];
        const float y = 150 + static_cast<float>(k - first) * 88; const bool focus = k == hit_sel_;
        l.bordered_rect({80, y, 1140, 80}, 18, kWhite.with_alpha(focus ? 0.12f : 0.05f), focus ? 3.0f : 0.0f, focus ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        Item fake; fake.bt = h.link.rfind("magnet:", 0) == 0;
        glyph(l, fake, 120, y + 40, kAcc);
        const std::string t = clip(h.title, 58);
        ui::text(l, f.semibold, t, 150, y + 34, 21, kWhite);
        ui::text(l, f.regular, std::string(fake.bt ? "Torrent" : "Direct link") + "  \xC2\xB7  " + h.source, 150, y + 62, 15, kAccL);
        ui::text(l, f.regular, human(h.size), 880, y + 46, 19, kSub);
        ui::text(l, f.semibold, std::to_string(h.seeds) + " / " + std::to_string(h.peers), 1190, y + 46, 19, kLime, gfx::Align::right);
    }
    if (!shown.empty())
    {
        const Hit &h = shown[static_cast<std::size_t>(std::clamp(hit_sel_, 0, static_cast<int>(shown.size()) - 1))];
        l.rounded_rect({1260, 150, 580, 774}, 28, kWhite.with_alpha(0.07f));
        Item fake; fake.bt = h.link.rfind("magnet:", 0) == 0;
        l.rounded_rect({1290, 180, 520, 170}, 22, kAcc.with_alpha(0.12f));
        glyph(l, fake, 1550, 265, kAcc);
        const std::string t = clip(h.title, 34);
        ui::text(l, f.semibold, t, 1296, 400, 22, kWhite);
        ui::text(l, f.regular, std::string(fake.bt ? "Torrent" : "Direct link") + "  \xC2\xB7  " + h.source, 1296, 432, 17, kSub);
        ui::text(l, f.regular, "Size", 1296, 490, 16, kDim); ui::text(l, f.semibold, human(h.size), 1296, 518, 24, kWhite);
        ui::text(l, f.regular, "Seeds / peers", 1556, 490, 16, kDim); ui::text(l, f.semibold, std::to_string(h.seeds) + " / " + std::to_string(h.peers), 1556, 518, 24, kLime);
        bool ask; std::string def;
        { std::lock_guard<std::mutex> lk(mx_); ask = ask_dir_; def = fake.bt ? dir_tr_ : dir_dl_; }
        ui::text(l, f.regular, ask ? std::string("You choose the folder next") : "Saved to " + clip_tail(def, 40), 1296, 600, 17, kSub);
        l.rounded_rect({1296, 760, 508, 60}, 30, kAcc);
        ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::cross, 1334, 790, 24);
        ui::text(l, f.semibold, "Download now", 1362, 798, 22, kAccDk);
        l.rounded_rect({1296, 834, 508, 60}, 30, kWhite.with_alpha(0.08f));
        ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::triangle, 1334, 864, 24);
        ui::text(l, f.semibold, "Later (add to the queue)", 1362, 872, 21, kWhite);
    }
}
void TorrentDl::draw_options(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.55f));
    const float x0 = 1180;
    l.bordered_rect({x0, 60, 660, 930}, 30, Color::rgb(0x08221a, 0.97f), 2, kAcc.with_alpha(0.6f));
    ui::text(l, f.title.font ? f.title : f.semibold, "OPTIONS", x0 + 36, 124, 40, kAccL);
    int md, mt, cp; { std::lock_guard<std::mutex> lk(mx_); md = max_dl_; mt = max_tr_; cp = cap_; }
    const std::string capt = cp <= 0 ? std::string("no limit") : cp >= 1024 ? std::to_string(cp / 1024) + " MB/s" : std::to_string(cp) + " KB/s";
    const std::pair<std::string, std::string> rows[] = {{"Pause / resume", "Triangle does it too"}, {"Retry", "after an error"},
        {"Remove from the list", "the file stays"}, {"Delete with the file", ""}, {"Simultaneous downloads", std::to_string(md) + " of 5"},
        {"Active torrents at once", std::to_string(mt) + " of 3"}, {"Total speed limit", capt}, {"Pause / resume all", "R2"},
        {"Restart the download service", restart_armed_ > 0.0f ? "press again" : "if the web panel stops"}};
    ui::text(l, f.semibold, "THIS DOWNLOAD", x0 + 36, 176, 15, kDim);
    ui::text(l, f.semibold, "ALL DOWNLOADS", x0 + 36, 486, 15, kDim);
    for (int i = 0; i < 9; ++i)
    {
        const float y = i < 4 ? 190 + i * 70 : 500 + (i - 4) * 70; const bool on = i == opt_sel_;
        l.bordered_rect({x0 + 24, y, 612, 60}, 16, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, rows[i].first, x0 + 48, y + 38, 20, i == 3 ? kRed : kWhite);
        const bool steps = i >= 4 && i <= 6;
        ui::text(l, f.regular, steps && on ? "<  " + rows[i].second + "  >" : rows[i].second, x0 + 612, y + 38, 17, steps ? kAcc : i == 8 && restart_armed_ > 0.0f ? kRed : kDim, gfx::Align::right);
    }
    ui::text(l, f.regular, "1 = one at a time  \xC2\xB7  the default is 3", x0 + 36, 958, 15, kDim);
}
void TorrentDl::draw_picker(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const Picker &p = pick_;
    const auto folder_icon = [&](float x, float y, Color c)
    {   // a folder: its tab, then its body
        l.rounded_rect({x, y, 16, 8}, 3, c);
        l.rounded_rect({x, y + 5, 34, 24}, 5, c);
    };
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.6f));
    l.shadow({330, 70, 1260, 900}, 30, 30, Color::rgb(0x000000, 0.5f));
    l.bordered_rect({330, 70, 1260, 900}, 30, Color::rgb(0x08221a, 0.98f), 2, kAcc.with_alpha(0.6f));
    const char *title = p.mode == Picker::add ? "SAVE TO" : p.mode == Picker::dl ? "DEFAULT FOLDER FOR LINKS" : "DEFAULT FOLDER FOR TORRENTS";
    ui::text(l, f.title.font ? f.title : f.semibold, title, 376, 136, 40, kAccL);
    if (p.mode == Picker::add) ui::text(l, f.regular, clip(p.title.empty() ? p.link : p.title, 70), 376, 176, 20, kSub);
    else ui::text(l, f.regular, p.mode == Picker::dl ? "Where links go when you are not asked" : "Where torrents and magnets go when you are not asked", 376, 176, 20, kSub);
    // where we are
    l.rounded_rect({376, 200, 1168, 56}, 16, Color::rgb(0x000000, 0.28f));
    folder_icon(398, 214, kAcc);
    ui::text(l, f.semibold, p.path.empty() ? std::string("Places") : clip_tail(p.path, 64), 450, 238, 22, kWhite);
    if (p.free >= 0) ui::text(l, f.regular, human(p.free) + " free", 1520, 238, 19, kSub, gfx::Align::right);
    if (p.asked && p.rows.empty()) { ui::text(l, f.semibold, "Loading...", 960, 520, 26, kSub, gfx::Align::center); return; }
    const int n = static_cast<int>(p.rows.size());
    const int kVis = 9;
    const int top = n <= kVis ? 0 : std::clamp(p.sel - kVis / 2, 0, n - kVis);
    float y = 274;
    bool recent_head = false;
    for (int i = top; i < n && i < top + kVis; ++i)
    {
        const DirRow &r = p.rows[static_cast<std::size_t>(i)];
        if (r.kind == DirRow::recent && !recent_head)
        {   // the folders used last, under their own heading
            recent_head = true;
            ui::text(l, f.semibold, "RECENT", 380, y + 22, 15, kDim);
            y += 30;
        }
        const bool on = i == p.sel;
        const bool here = r.kind == DirRow::here;
        l.bordered_rect({376, y, 1168, 66}, 16, here ? kAcc.with_alpha(on ? 0.30f : 0.16f) : kWhite.with_alpha(on ? 0.12f : 0.045f), on ? 3.0f : 0.0f,
                        on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        const Color ic = here ? kAccL : r.kind == DirRow::up ? kSub : kAcc;
        if (here)
        {   // a tick
            l.line(402, y + 34, 412, y + 44, 4, ic); l.line(412, y + 44, 430, y + 22, 4, ic);
        }
        else if (r.kind == DirRow::make)
        {   // a plus
            l.line(416, y + 21, 416, y + 47, 4, ic); l.line(403, y + 34, 429, y + 34, 4, ic);
        }
        else if (r.kind == DirRow::up)
        {   // an arrow up
            l.line(416, y + 48, 416, y + 20, 4, ic); l.line(405, y + 31, 416, y + 20, 4, ic); l.line(427, y + 31, 416, y + 20, 4, ic);
        }
        else folder_icon(399, y + 19, ic.with_alpha(r.kind == DirRow::recent ? 0.7f : 1.0f));
        const bool two = !r.sub.empty();
        ui::text(l, f.semibold, clip(r.label, 60), 456, y + (two ? 30 : 41), 22, kWhite);
        if (two) ui::text(l, f.regular, clip_tail(r.sub, 80), 456, y + 54, 16, here ? kAccL : kDim);
        if (r.kind == DirRow::folder || r.kind == DirRow::place || r.kind == DirRow::recent)
        {   // a chevron: it opens
            l.line(1506, y + 24, 1516, y + 33, 3, kDim); l.line(1516, y + 33, 1506, y + 42, 3, kDim);
        }
        y += 72;
    }
    if (!p.path.empty() && n == 3)
        ui::text(l, f.regular, p.mode == Picker::add ? "No folders inside: download here, or make a new one" : "No folders inside: use this one, or make a new one", 960, y + 40, 19, kDim, gfx::Align::center);
    if (top > 0) ui::text(l, f.regular, "\xE2\x96\xB2", 1540, 290, 16, kDim, gfx::Align::right);
    if (top + kVis < n) ui::text(l, f.regular, "\xE2\x96\xBC", 1540, 950, 16, kDim, gfx::Align::right);
}
void TorrentDl::draw_qr_overlay(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x03120d, 0.94f));
    draw_qr(l, 660, 140, 600);
    std::string pin, ip; { std::lock_guard<std::mutex> lk(mx_); pin = pin_; ip = ip_; }
    ui::text(l, f.title.font ? f.title : f.semibold, "SCAN TO ADD DOWNLOADS", 960, 100, 44, kAccL, gfx::Align::center);
    ui::text(l, f.semibold, "http://" + (ip.empty() ? std::string("...") : ip) + ":7777", 960, 810, 32, kWhite, gfx::Align::center);
    std::string sp; for (char c : pin) { sp += c; sp += "  "; }
    ui::text(l, f.semibold, "PIN   " + sp, 960, 880, 44, kWhite, gfx::Align::center);
    ui::text(l, f.regular, "Triangle: new PIN (other devices must type it again)    Circle: close", 960, 950, 21, kSub, gfx::Align::center);
}

void TorrentDl::draw(app::Frame &frame) const
{
    gfx::DrawList &l = frame.scene;
    bg(l);
    if (page_ == Page::search)
    {
        Item mag; mag.bt = true;
        l.rounded_rect({80, 56, 58, 58}, 16, kAcc.with_alpha(0.18f));
        glyph(l, mag, 109, 88, kAcc);
        ui::text(l, context_.fonts.title.font ? context_.fonts.title : context_.fonts.semibold, "SEARCH", 160, 102, 52, kWhite);
        draw_search(l);
        if (!pick_.open) hints(l, {{"x", "Download"}, {"tri", "Later"}, {"sq", "New search"}, {"L1 / R1", "Filter"}, {"o", "Back"}});
    }
    else if (page_ == Page::details)
    {
        header(l);
        draw_details(l);
        if (!pick_.open) hints(l, {{"tri", "Pause / resume"}, {"o", "Back"}});
    }
    else
    {
        header(l);
        if (tab_ == 3) draw_settings(l); else draw_queue(l);
        if (pick_.open) {} // the picker has hints of its own
        else if (tab_ == 3 && (set_sel_ == 4 || set_sel_ == 5)) hints(l, {{"x", "Change the folder"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}, {"o", "Back"}});
        else if (tab_ == 3) hints(l, {{"\xE2\x86\x90 \xE2\x86\x92", "Change / on-off"}, {"OPTIONS", "Remove source"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}, {"o", "Back"}});
        else hints(l, {{"x", "Details"}, {"tri", "Pause / resume"}, {"sq", "Search"}, {"OPTIONS", "Options"}, {"L1 / R1", "Tabs"}, {"o", "Back"}});
    }
    if (opt_open_) draw_options(l);
    if (pick_.open)
    {
        draw_picker(l);
        const bool here = !pick_.rows.empty() && pick_.rows[static_cast<std::size_t>(std::clamp(pick_.sel, 0, static_cast<int>(pick_.rows.size()) - 1))].kind == DirRow::here;
        if (pick_.path.empty()) hints(l, {{"x", "Open"}, {"o", "Cancel"}});
        else hints(l, {{"x", here ? (pick_.mode == Picker::add ? "Download here" : "Use this folder") : "Open"}, {"tri", "Up"}, {"sq", "New folder"}, {"o", "Cancel"}});
    }
    if (kbd_open_)
    {
        l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.45f));
        gfx::DrawList &ov = frame.overlay;
        ov.bordered_rect({300, 120, 1320, 90}, 45, Color::rgb(0x08221a, 0.98f), 3, Color::rgb(0xecfdf5));
        const std::string &t = kbd_folder_ ? folder_name_ : query_;
        const char *hint = kbd_folder_ ? "Name of the new folder" : "Search links and torrents";
        ui::text(ov, context_.fonts.semibold, t.empty() ? std::string(hint) : t + "|", 350, 178, 32, t.empty() ? kDim : kWhite);
        ui::Canvas c{ov, context_.fonts, frame.glass_texture, clock_};
        kbd_.draw(c);
    }
    if (qr_open_) draw_qr_overlay(l);
    if (note_t_ > 0.0f)
    {
        gfx::DrawList &ov = frame.overlay;
        const float w = std::min(1600.0f, std::max(600.0f, context_.fonts.semibold.measure(note_, 21) + 80)); // as wide as its text
        ov.rounded_rect({960 - w / 2, 920, w, 56}, 28, kAcc);
        ui::text(ov, context_.fonts.semibold, note_, 960, 956, 21, kAccDk, gfx::Align::center);
    }
}
} // namespace

std::unique_ptr<app::Concept> make_torrentdl(app::Context &context) { return std::make_unique<TorrentDl>(context); }
} // namespace hui::concepts
