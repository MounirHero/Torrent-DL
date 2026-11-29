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
#include <map>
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
// as much of s as fits in w pixels (the start, then "..."; or "..." and the end with tail)
std::string fit(const ui::FontRef &font, const std::string &s, float size, float w, bool tail = false)
{
    if (font.measure(s, size) <= w) return s;
    std::size_t n = s.size();
    std::string t;
    do { n = n > 6 ? n - 3 : 3; t = tail ? clip_tail(s, n) : clip(s, n); } while (n > 3 && font.measure(t, size) > w);
    return t;
}
// words laid out on lines no wider than w
std::vector<std::string> wrap(const ui::FontRef &font, const std::string &s, float size, float w)
{
    std::vector<std::string> out;
    std::string line;
    for (const auto &word : split(s, ' '))
    {
        const std::string t = line.empty() ? word : line + " " + word;
        if (!line.empty() && font.measure(t, size) > w) { out.push_back(line); line = word; }
        else line = t;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}
std::string duration(int s)
{
    if (s < 0) return "-";
    if (s < 60) return std::to_string(s) + " s";
    if (s < 3600) return std::to_string(s / 60) + " min";
    if (s < 86400) return std::to_string(s / 3600) + " h " + std::to_string(s / 60 % 60) + " min";
    return std::to_string(s / 86400) + " d " + std::to_string(s / 3600 % 24) + " h";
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

struct Peer
{
    std::string addr, client;
    float kbps = 0.0f;
    int pct = 0;
};
struct TFile
{
    std::string name;
    long long size = 0;
    int pct = 0;
    bool wanted = true;
};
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
    // a torrent's detail panel (ptdld's TINFO): sizes, upload, ratio, the piece map, the fastest peers, the files
    bool info = false, meta = false;
    float up_kbps = 0.0f;
    int ratio = -1, eta = -1, peers_send = 0, pieces = 0, piece_kb = 0, files_total = 0;
    long long elapsed = -1; // seconds spent downloading it (LIST's last field, TINFO's S line); -1 = an older service
    std::string map; // '2' have, '1' part, '0' none
    std::vector<Peer> peer_list;
    std::vector<TFile> files;
    // a torrent waiting for its files to be chosen; its pieces in order
    bool await = false, seq = false;
    // a torrent a cloud account is downloading on its servers (ptdld's CJOBS): its phase there and the service
    bool cloud = false;
    int phase = 0; // 0 sending, 1 in the cloud, 2 getting the links, 3 sent to the PS5, 4 moved to the torrent engine, 5 failed
    std::string prov;
};
// a cloud account (ptdld's ACCTS): Real-Debrid, AllDebrid, Premiumize, TorBox, Debrid-Link, Offcloud, put.io
struct Acct
{
    std::string id, name, state, user, note, kind; // state: none ok expired error; kind: code (QR to the service) / key
    std::string login;                              // a sign-in in progress: "code <code> <url> <qr url> <s>" / "key <page> <s>"
    long long premium = 0;                          // premium until (unix); -1 = not premium, 0 = not known
    bool on = false, cache = false;
};
// a row of a service's cloud (ptdld's CLOUD): a torrent or folder to open (d), or a file (f)
struct CItem
{
    char kind = 'd';
    std::string id, name, status;
    long long size = 0;
    int pct = 0;
};
// a file of a torrent, to choose it (ptdld's TFILES)
struct FileRow
{
    int index = 0, prio = 0, pct = 0; // prio: -1 low, 0 normal, 1 high
    bool wanted = true;
    long long size = 0;
    std::string name;
};
// a row of the Settings tab: they scroll as one list, under section headings
struct SetRow
{
    enum Kind { num, toggle, folder, acct, src } kind = num;
    int sub = 0;    // num: 0-4; toggle: 0 ask, 1 choose files, 2 in order, 3 cloud torrents, 4 cloud links; folder: 0/1; acct/src: index
    int group = 0;  // 0 general, 1 torrents, 2 cloud accounts, 3 search sources
    std::string label, value;
    bool lit = false; // the value in the accent colour (On, a connected account)
};
// seconds left at the present speed: the torrent engine's own estimate rests on a speed meter that reads 0 on the
// console, so it is computed here from what is left and the measured speed whenever that one is unknown
int time_left(const Item &it)
{
    if (it.state != "active" || it.kbps <= 0.0f || it.total <= 0 || it.have >= it.total) return -1;
    const double s = static_cast<double>(it.total - it.have) / 1024.0 / static_cast<double>(it.kbps);
    return s < 3.0e7 ? static_cast<int>(s) : -1;
}
std::string state_word(const Item &it)
{
    if (it.cloud)
        return it.phase == 0 ? "To the cloud" : it.phase == 1 ? "In the cloud" : it.phase == 2 ? "Getting links" : it.phase == 3 ? "Sent to the PS5"
             : it.phase == 4 ? "As a torrent" : "Error";
    if (it.bt && it.await) return "Choose files";
    return it.state == "done" ? "Finished" : it.state == "seeding" ? "Seeding" : it.state == "paused" ? "Paused"
         : it.state == "queued" ? (it.err.find("network") != std::string::npos ? "No network" : "Waiting")
         : it.state == "error" ? "Error" : "Downloading";
}
struct Hit
{
    long long size = 0;
    int seeds = 0, peers = 0;
    std::string source, title, link;
    std::string cloud; // the connected cloud account that already has it: ready at once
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
        asker_ = std::thread([this] { ask_loop(); });
    }
    ~TorrentDl() override
    {
        quit_ = true;
        if (worker_.joinable()) worker_.join();
        if (asker_.joinable()) asker_.join();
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
    enum class Page { queue, search };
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
    int conns_ = 8, dns_ = 1;                                        // connections per download by link; DNS (0 network, 1-3 public)
    bool cloud_tr_ = true, cloud_links_ = true;                      // torrents through a cloud account; hosters' links unlocked by it
    bool pick_files_ = false, seq_ = false;                          // a new torrent waits for its files; pieces in order
    std::vector<Acct> accts_;                                        // the cloud accounts
    std::string portmap_;                                            // whether the torrent port is open on the router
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
    // Requests that take long (a cloud account's sign-in, a cloud's listing, a torrent's files): asked by the UI, done by
    // the asker thread one at a time, the answer picked up by its number. The worker's pass (the queue) goes on meanwhile.
    struct Ask { int seq; std::string cmd; int timeout; };
    std::vector<Ask> asks_;
    std::map<int, std::string> answers_;
    int ask_seq_ = 0;
    std::thread asker_;
    int ask(const std::string &cmd, int timeout_ms = 30000) { std::lock_guard<std::mutex> lk(mx_); asks_.push_back({++ask_seq_, cmd, timeout_ms}); return ask_seq_; }
    bool answered(int seq, std::string &out)
    {
        std::lock_guard<std::mutex> lk(mx_);
        const auto it = answers_.find(seq);
        if (it == answers_.end()) return false;
        out = std::move(it->second); answers_.erase(it);
        return true;
    }
    void ask_loop();
    // a cloud account: signing in (the QR), or what can be done with it
    struct AcctView
    {
        bool open = false;
        int p = 0, sel = 0, asked = 0; // asked: the sign-in request awaited
        std::string start;             // ptdld's answer to ACCLOGIN: CODE ... / KEY ... / ERR ...
        bool was_on = false;           // connected when it opened: the success is shown when it changes
    } acv_;
    // a service's cloud: its torrents and folders, then the files in one
    struct CloudView
    {
        bool open = false;
        int p = 0, sel = 0, asked = 0;
        std::vector<std::pair<std::string, std::string>> path; // (item, name) of the folders opened, root first
        std::vector<CItem> items;
    } clv_;
    // a torrent's files, to choose them and their priority
    struct FileView
    {
        bool open = false;
        int slot = 0, sel = 0, asked = 0;
        float again = 0.0f; // the list is asked for again every few seconds (the progress of each file)
        std::string name;
        std::vector<FileRow> rows;
    } fv_;
    std::vector<SetRow> set_rows() const;
    void open_files(int slot, const std::string &name);
    void open_cloud(int p);
    void list_cloud();
    void acct_input(const InputFrame &in, app::Feedback &fb);
    void cloud_input(const InputFrame &in, app::Feedback &fb);
    void files_input(const InputFrame &in, app::Feedback &fb);
    void settings_input(const InputFrame &in, app::Feedback &fb);
    void draw_acct(gfx::DrawList &l) const;
    void draw_cloud(gfx::DrawList &l) const;
    void draw_files(gfx::DrawList &l) const;
    void draw_qr_text(gfx::DrawList &l, const std::string &text, float x, float y, float size) const;
    void draw_cloud_panel(gfx::DrawList &l, const Item &it) const;
    // Options: the rows for the download selected (they differ for a link, a torrent, a cloud job), then the ones for all
    enum class Opt { pause, retry, files, seq, astorrent, remove, del, max_dl, max_tr, cap, restart };
    std::vector<Opt> opt_rows(const Item *cur) const;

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
    // drawing
    void bg(gfx::DrawList &l) const;
    void header(gfx::DrawList &l) const;
    void hints(gfx::DrawList &l, const std::vector<std::pair<const char *, const char *>> &h) const;
    void glyph(gfx::DrawList &l, const Item &it, float cx, float cy, Color c) const;
    void draw_queue(gfx::DrawList &l) const;
    void draw_settings(gfx::DrawList &l) const;
    void draw_panel(gfx::DrawList &l, const Item &it) const;  // the detail panel beside the list
    void draw_invite(gfx::DrawList &l) const;                 // the panel when nothing is listed: the QR
    void progress_ring(gfx::DrawList &l, float cx, float cy, float r, float th, float frac, Color c) const;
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
//  - torrents: the new service starts again the ones the old one had (pp_bt_dl_restore, from their saved progress).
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

// The asker: the slow requests, one at a time, on a thread of their own (a cloud can take seconds to answer)
void TorrentDl::ask_loop()
{
    while (!quit_)
    {
        Ask a{0, {}, 0};
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (!asks_.empty()) { a = asks_.front(); asks_.erase(asks_.begin()); }
        }
        if (!a.seq) { ::usleep(50000); continue; }
        std::string out;
        if (!ctl(a.cmd, &out, a.timeout)) out = "ERR\tThe download service did not answer\n";
        std::lock_guard<std::mutex> lk(mx_);
        answers_[a.seq] = std::move(out);
        while (answers_.size() > 16) answers_.erase(answers_.begin()); // answers nobody waits for any more
    }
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
            {   // this app's own takes its place (once: whatever answers after, stays). Unfinished torrents no longer
                // hold it back: the new service starts them again from libtransmission's saved progress
                // (pp_bt_dl_restore), so nothing is taken away.
                build_settled = true;
                const Update r = update_service();
                old_kept = r == Update::no_loader;
                up = r != Update::failed;
                tried_start = up; // the old one left and the new one did not come: the start below has its one go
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
                if (f.size() > 6) h.cloud = f[6];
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
                if (f.size() > 10) it.elapsed = std::atoll(f[10].c_str());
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
                if (f.size() > 11) { it.await = f[10] == "1"; it.seq = f[11] == "1"; }
                std::string ti;
                if (ctl("TINFO " + f[0], &ti)) // an older service has no TINFO: the panel then shows what TLIST gives
                    for (const auto &tl : split(ti, '\n'))
                    {
                        const auto g = split(tl, '\t');
                        if (g.size() >= 12 && g[0] == "S")
                        {
                            it.info = true;
                            it.total = std::atoll(g[1].c_str()); it.have = std::atoll(g[2].c_str()); it.up_kbps = static_cast<float>(std::atof(g[3].c_str()));
                            it.ratio = std::atoi(g[4].c_str()); it.eta = std::atoi(g[5].c_str()); it.peers_send = std::atoi(g[7].c_str());
                            it.meta = std::atoi(g[8].c_str()) != 0; it.pieces = std::atoi(g[9].c_str()); it.piece_kb = std::atoi(g[10].c_str());
                            it.files_total = std::atoi(g[11].c_str());
                            if (g.size() >= 13) it.elapsed = std::atoll(g[12].c_str());
                        }
                        else if (g.size() >= 2 && g[0] == "M") it.map = g[1];
                        else if (g.size() >= 5 && g[0] == "P") { Peer pe; pe.addr = g[1]; pe.client = g[2]; pe.kbps = static_cast<float>(std::atof(g[3].c_str())); pe.pct = std::atoi(g[4].c_str()); it.peer_list.push_back(std::move(pe)); }
                        else if (g.size() >= 5 && g[0] == "F") { TFile tf; tf.wanted = g[1] != "0"; tf.size = std::atoll(g[2].c_str()); tf.pct = std::atoi(g[3].c_str()); tf.name = g[4]; it.files.push_back(std::move(tf)); }
                    }
                items.push_back(std::move(it));
            }
        }
        out.clear();
        if (up && ctl("CJOBS", &out))
        {   // torrents a cloud account is downloading: jid service phase pct size kbps name err folder
            for (const auto &ln : split(out, '\n'))
            {
                const auto f = split(ln, '\t');
                if (f.size() < 9 || ln == ".") continue;
                Item it;
                it.cloud = true; it.id = "c" + f[0]; it.prov = f[1]; it.phase = std::atoi(f[2].c_str());
                it.progress = std::atoi(f[3].c_str()); it.total = std::atoll(f[4].c_str()); it.kbps = static_cast<float>(std::atof(f[5].c_str()));
                it.label = f[6]; it.err = f[7]; it.dest = f[8];
                it.state = it.phase == 1 ? "active" : it.phase == 5 ? "error" : it.phase >= 3 ? "sent" : "queued";
                it.have = it.total > 0 ? it.total / 100 * it.progress : 0;
                items.push_back(std::move(it));
            }
        }
        std::vector<Acct> accts; bool have_accts = false; int otr = -1, olk = -1;
        out.clear();
        if (up && ctl("ACCTS", &out))
        {   // OPTS torrents links, then: id name state user premium on kind note login cache
            for (const auto &ln : split(out, '\n'))
            {
                const auto f = split(ln, '\t');
                if (f.size() >= 3 && f[0] == "OPTS") { otr = std::atoi(f[1].c_str()); olk = std::atoi(f[2].c_str()); continue; }
                if (f.size() < 9 || ln == ".") continue;
                Acct a;
                a.id = f[0]; a.name = f[1]; a.state = f[2]; a.user = f[3]; a.premium = std::atoll(f[4].c_str()); a.on = f[5] == "1";
                a.kind = f[6]; a.note = f[7]; a.login = f[8]; a.cache = f.size() > 9 && f[9] == "1";
                accts.push_back(std::move(a));
            }
            have_accts = !accts.empty();
        }
        std::string pin, sets, srcl, pmap;
        if (up && (tick % 5 == 0 || pin_.empty())) { ctl("PIN", &pin); ctl("SETTINGS", &sets); ctl("SRCLIST", &srcl); ctl("PORTMAP", &pmap); }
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
        // free space from the service: the app's own statvfs("/data") answers for its sandbox (the same figure always),
        // not for the console storage; an older service without FREE leaves it unknown rather than wrong
        std::string fo;
        const long long fr = up && ctl("FREE", &fo) && !fo.empty() && fo[0] >= '0' && fo[0] <= '9' ? std::atoll(fo.c_str()) : -1;
        {
            std::lock_guard<std::mutex> lk(mx_);
            online_ = up;
            items_ = std::move(items);
            free_ = fr;
            if (!pin.empty()) pin_ = pin.substr(0, pin.find('\n'));
            if (!pmap.empty() && pmap.rfind("Router", 0) == 0) portmap_ = pmap.substr(0, pmap.find('\n'));
            if (!ip.empty()) ip_ = ip;
            if (!sets.empty())
            {
                const auto f = split(sets.substr(0, sets.find('\n')), '\t');
                if (f.size() >= 3) { max_dl_ = std::atoi(f[0].c_str()); max_tr_ = std::atoi(f[1].c_str()); cap_ = std::atoi(f[2].c_str()); idx_set_ = f.size() >= 5 && (!f[3].empty() || !f[4].empty()); }
                if (f.size() >= 10) { ask_dir_ = std::atoi(f[7].c_str()) != 0; if (!f[8].empty()) dir_dl_ = f[8]; if (!f[9].empty()) dir_tr_ = f[9]; }
                if (f.size() >= 12) { conns_ = std::atoi(f[10].c_str()); dns_ = std::atoi(f[11].c_str()); }
                if (f.size() >= 16) { pick_files_ = f[14] == "1"; seq_ = f[15] == "1"; }
            }
            if (have_accts) accts_ = std::move(accts);
            if (otr >= 0) { cloud_tr_ = otr != 0; cloud_links_ = olk != 0; }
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
        // Downloading: links, torrents and what the cloud is fetching together, torrents first (they last longer);
        // Completed: what is finished
        if ((tab == 0 && !done && it.state != "canceled") || (tab == 1 && done)) v.push_back(it);
    }
    if (tab == 0) std::stable_partition(v.begin(), v.end(), [](const Item &it) { return it.bt || it.cloud; });
    return v;
}
void TorrentDl::act_on(const Item &it, const char *verb)
{
    const std::string v = verb;
    if (it.cloud)
    {   // a job in the cloud: removed (it stays in the account's cloud), or handed to the torrent engine
        const std::string id = it.id.substr(1);
        if (v == "remove" || v == "cancel") push("CJOB\tremove\t" + id);
        else if (v == "torrent") push("CJOB\ttorrent\t" + id);
        else if (v == "resume" && it.state == "error") push("CJOB\tretry\t" + id);
    }
    else if (it.bt)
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
std::vector<TorrentDl::Opt> TorrentDl::opt_rows(const Item *cur) const
{
    std::vector<Opt> r;
    if (cur && cur->cloud) r = {Opt::astorrent, Opt::remove};
    else if (cur && cur->bt) r = {Opt::pause, Opt::files, Opt::seq, Opt::remove, Opt::del};
    else if (cur) r = {Opt::pause, Opt::retry, Opt::remove, Opt::del};
    for (Opt o : {Opt::max_dl, Opt::max_tr, Opt::cap, Opt::restart}) r.push_back(o);
    return r;
}

// ------------------------------------------------------------------ Settings: one list, in sections
std::vector<SetRow> TorrentDl::set_rows() const
{
    std::vector<SetRow> v;
    std::lock_guard<std::mutex> lk(mx_);
    static const char *kDns[] = {"Network's own", "Cloudflare 1.1.1.1", "Google 8.8.8.8", "Quad9 9.9.9.9"};
    const auto add = [&](SetRow::Kind k, int sub, int group, const std::string &label, const std::string &value, bool lit)
    { SetRow r; r.kind = k; r.sub = sub; r.group = group; r.label = label; r.value = value; r.lit = lit; v.push_back(std::move(r)); };
    const std::string capt = cap_ <= 0 ? std::string("No limit") : cap_ >= 1024 ? std::to_string(cap_ / 1024) + " MB/s" : std::to_string(cap_) + " KB/s";
    add(SetRow::num, 0, 0, "Simultaneous downloads", std::to_string(max_dl_), false);
    add(SetRow::num, 1, 0, "Active torrents at once", std::to_string(max_tr_), false);
    add(SetRow::num, 2, 0, "Total speed limit", capt, false);
    add(SetRow::num, 3, 0, "Connections per download", std::to_string(conns_), false);
    add(SetRow::num, 4, 0, "DNS", kDns[std::clamp(dns_, 0, 3)], false);
    add(SetRow::toggle, 0, 0, "Ask where to save each download", ask_dir_ ? "On" : "Off", ask_dir_);
    add(SetRow::folder, 0, 0, "Default folder for links", dir_dl_, false);
    add(SetRow::folder, 1, 0, "Default folder for torrents", dir_tr_, false);
    add(SetRow::toggle, 1, 1, "Choose the files before a torrent starts", pick_files_ ? "On" : "Off", pick_files_);
    add(SetRow::toggle, 2, 1, "Download pieces in order (to watch sooner)", seq_ ? "On" : "Off", seq_);
    add(SetRow::toggle, 3, 2, "Torrents through the cloud", cloud_tr_ ? "On" : "Off", cloud_tr_);
    add(SetRow::toggle, 4, 2, "Unlock hoster links with the cloud", cloud_links_ ? "On" : "Off", cloud_links_);
    const long long now = static_cast<long long>(std::time(nullptr));
    for (std::size_t i = 0; i < accts_.size(); ++i)
    {
        const Acct &a = accts_[i];
        std::string val; bool lit = false;
        if (!a.login.empty()) { val = "Signing in..."; lit = true; }
        else if (a.state == "none") val = "Not connected";
        else if (a.state == "error") val = "Sign in again";
        else if (a.state == "expired") val = "Free account";
        else if (a.premium > now) { val = "Premium  \xC2\xB7  " + std::to_string((a.premium - now) / 86400) + " days"; lit = true; }
        else { val = "Connected"; lit = true; }
        if (a.state != "none" && !a.on) { val = "Off  \xC2\xB7  " + val; lit = false; }
        add(SetRow::acct, static_cast<int>(i), 2, a.name, val, lit);
    }
    for (std::size_t i = 0; i < srcs_.size(); ++i)
    {
        const Src &s = srcs_[i];
        add(SetRow::src, static_cast<int>(i), 3, s.custom ? s.name + "  \xC2\xB7 custom" : s.name, s.on ? "On" : "Off", s.on);
        if (!s.avail) v.back().value = "no address  \xC2\xB7  " + v.back().value;
    }
    return v;
}
void TorrentDl::settings_input(const InputFrame &in, app::Feedback &fb)
{
    const std::vector<SetRow> rows = set_rows();
    const int n = static_cast<int>(rows.size());
    if (in.is_pressed(Action::down)) { if (set_sel_ + 1 < n) { ++set_sel_; fb.play(audio::Cue::select, 0.35f); } }
    if (in.is_pressed(Action::up)) { if (set_sel_ > 0) { --set_sel_; fb.play(audio::Cue::select, 0.35f); } }
    if (in.is_pressed(Action::jump_next)) set_sel_ = std::min(n - 1, set_sel_ + 8); // R2 / L2: a page at a time
    if (in.is_pressed(Action::jump_prev)) set_sel_ = std::max(0, set_sel_ - 8);
    set_sel_ = std::clamp(set_sel_, 0, std::max(0, n - 1));
    if (!n) return;
    const SetRow &r = rows[static_cast<std::size_t>(set_sel_)];
    const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
    if (r.kind == SetRow::toggle)
    {   // Left = off, Right = on, Cross = flip
        static const char *kKey[] = {"ask_dir", "pick_files", "seq", "cloud_tr", "cloud_links"};
        std::lock_guard<std::mutex> lk(mx_);
        bool *val[] = {&ask_dir_, &pick_files_, &seq_, &cloud_tr_, &cloud_links_};
        bool &b = *val[r.sub];
        const bool want = in.is_pressed(Action::confirm) ? !b : d > 0 ? true : d < 0 ? false : b;
        if (want != b) { b = want; pending_.push_back(std::string("SET\t") + kKey[r.sub] + "\t" + (want ? "1" : "0")); fb.play(audio::Cue::select, 0.6f); }
        return;
    }
    if (r.kind == SetRow::folder)
    {   // a default folder: Cross opens the picker on it
        if (in.is_pressed(Action::confirm))
        {
            std::string start; { std::lock_guard<std::mutex> lk(mx_); start = r.sub == 0 ? dir_dl_ : dir_tr_; }
            open_picker(r.sub == 0 ? Picker::dl : Picker::tr, start);
            fb.play(audio::Cue::modal_open, 0.8f);
        }
        return;
    }
    if (r.kind == SetRow::acct)
    {   // Cross: sign in (the QR), or what can be done with it; Left/Right: used or not
        Acct a; { std::lock_guard<std::mutex> lk(mx_); if (r.sub < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(r.sub)]; }
        if (d && a.state != "none")
        {
            const bool want = d > 0;
            if (want != a.on) { push("ACCUSE\t" + a.id + "\t" + (want ? "1" : "0")); { std::lock_guard<std::mutex> lk(mx_); accts_[static_cast<std::size_t>(r.sub)].on = want; } fb.play(audio::Cue::select, 0.6f); }
            return;
        }
        if (!in.is_pressed(Action::confirm)) return;
        acv_ = AcctView{};
        acv_.open = true; acv_.p = r.sub; acv_.was_on = a.state != "none";
        if (a.state == "none" || a.state == "error") acv_.asked = ask("ACCLOGIN\t" + a.id, 20000);
        fb.play(audio::Cue::modal_open, 0.8f);
        return;
    }
    if (r.kind == SetRow::num)
    {
        if (!d) return;
        static const int kCaps[] = {0, 512, 1024, 2048, 5120, 10240};
        std::lock_guard<std::mutex> lk(mx_);
        if (r.sub == 0) { max_dl_ = std::clamp(max_dl_ + d, 1, 5); pending_.push_back("SET\tmax_dl\t" + std::to_string(max_dl_)); }
        if (r.sub == 1) { max_tr_ = std::clamp(max_tr_ + d, 1, 5); pending_.push_back("SET\tmax_tr\t" + std::to_string(max_tr_)); }
        if (r.sub == 2) { int k = 0; while (k < 5 && kCaps[k] != cap_) ++k; k = std::clamp(k + d, 0, 5); cap_ = kCaps[k]; pending_.push_back("SET\tcap\t" + std::to_string(cap_)); }
        if (r.sub == 3)
        {   // connections per download: 1 2 4 8 16
            static const int kConns[] = {1, 2, 4, 8, 16};
            int k = 0; while (k < 4 && kConns[k] < conns_) ++k;
            k = std::clamp(k + d, 0, 4); conns_ = kConns[k]; pending_.push_back("SET\tconns\t" + std::to_string(conns_));
        }
        if (r.sub == 4) { dns_ = std::clamp(dns_ + d, 0, 3); pending_.push_back("SET\tdns\t" + std::to_string(dns_)); }
        fb.play(audio::Cue::select, 0.6f);
        return;
    }
    // a search source: Left = off, Right = on, Cross = flip, Options = remove (custom only)
    std::lock_guard<std::mutex> lk(mx_);
    const int si = r.sub;
    if (si >= static_cast<int>(srcs_.size())) return;
    Src &s = srcs_[static_cast<std::size_t>(si)];
    if (s.custom && in.is_pressed(Action::menu))
    {
        pending_.push_back("SRCDEL\t" + s.key);
        const std::string nm = s.name;
        srcs_.erase(srcs_.begin() + si);
        set_sel_ = std::max(0, set_sel_ - 1);
        note_ = "Removed " + nm; note_t_ = 3.0f;
        fb.play(audio::Cue::select, 0.8f);
        return;
    }
    const bool want = in.is_pressed(Action::confirm) ? !s.on : d > 0 ? true : d < 0 ? false : s.on;
    if (want != s.on)
    {
        s.on = want;
        if (s.custom) pending_.push_back("SRCTOGGLE\t" + s.key);
        else pending_.push_back(std::string("SET\t") + s.key + "\t" + (want ? "1" : "0"));
        fb.play(audio::Cue::select, 0.6f);
    }
}

// ------------------------------------------------------------------ a cloud account: sign in, or use it
void TorrentDl::acct_input(const InputFrame &in, app::Feedback &fb)
{
    AcctView &v = acv_;
    if (v.asked) { std::string out; if (answered(v.asked, out)) { v.asked = 0; v.start = out.substr(0, out.find('\n')); } }
    Acct a; { std::lock_guard<std::mutex> lk(mx_); if (v.p < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(v.p)]; }
    const bool connected = a.state != "none" && a.state != "error" && a.login.empty();
    if (in.is_pressed(Action::back))
    {
        if (!a.login.empty()) push("ACCCANCEL\t" + a.id);
        v.open = false; fb.play(audio::Cue::modal_close, 0.8f);
        return;
    }
    if (!connected)
    {   // signing in: Triangle asks for a new code
        if (in.is_pressed(Action::north) && !v.asked) { v.start.clear(); v.asked = ask("ACCLOGIN\t" + a.id, 20000); fb.play(audio::Cue::select, 0.8f); }
        return;
    }
    // connected: Your files / used for downloads / sign out
    const int n = 3;
    if (in.is_pressed(Action::down)) v.sel = std::min(v.sel + 1, n - 1);
    if (in.is_pressed(Action::up)) v.sel = std::max(v.sel - 1, 0);
    const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
    if (v.sel == 1 && (d || in.is_pressed(Action::confirm)))
    {
        const bool want = in.is_pressed(Action::confirm) ? !a.on : d > 0;
        if (want != a.on) { push("ACCUSE\t" + a.id + "\t" + (want ? "1" : "0")); std::lock_guard<std::mutex> lk(mx_); accts_[static_cast<std::size_t>(v.p)].on = want; }
        fb.play(audio::Cue::select, 0.6f);
        return;
    }
    if (!in.is_pressed(Action::confirm)) return;
    fb.play(audio::Cue::select, 0.9f);
    if (v.sel == 0) { v.open = false; open_cloud(v.p); }
    else if (v.sel == 2)
    {
        push("ACCOFF\t" + a.id);
        { std::lock_guard<std::mutex> lk(mx_); accts_[static_cast<std::size_t>(v.p)].state = "none"; accts_[static_cast<std::size_t>(v.p)].user.clear(); }
        v.open = false; notify("Signed out of " + a.name);
    }
}

// ------------------------------------------------------------------ a service's cloud
void TorrentDl::open_cloud(int p)
{
    clv_ = CloudView{};
    clv_.open = true; clv_.p = p;
    list_cloud();
}
void TorrentDl::list_cloud()
{
    std::string id; { std::lock_guard<std::mutex> lk(mx_); if (clv_.p < static_cast<int>(accts_.size())) id = accts_[static_cast<std::size_t>(clv_.p)].id; }
    clv_.items.clear(); clv_.sel = 0;
    clv_.asked = ask("CLOUD\t" + id + "\t" + (clv_.path.empty() ? std::string() : clv_.path.back().first), 40000);
}
void TorrentDl::cloud_input(const InputFrame &in, app::Feedback &fb)
{
    CloudView &v = clv_;
    if (v.asked)
    {
        std::string out;
        if (answered(v.asked, out))
        {
            v.asked = 0;
            for (const auto &ln : split(out, '\n'))
            {   // kind item size pct status name
                const auto f = split(ln, '\t');
                if (ln == "." || f.size() < 6) continue;
                CItem c; c.kind = f[0].empty() ? 'f' : f[0][0]; c.id = f[1]; c.size = std::atoll(f[2].c_str()); c.pct = std::atoi(f[3].c_str()); c.status = f[4]; c.name = f[5];
                v.items.push_back(std::move(c));
            }
        }
    }
    std::string id; { std::lock_guard<std::mutex> lk(mx_); if (v.p < static_cast<int>(accts_.size())) id = accts_[static_cast<std::size_t>(v.p)].id; }
    if (in.is_pressed(Action::back))
    {   // up one folder; from the top, closed
        if (!v.path.empty()) { v.path.pop_back(); list_cloud(); }
        else v.open = false;
        fb.play(audio::Cue::modal_close, 0.7f);
        return;
    }
    if (v.asked) return;
    const int n = static_cast<int>(v.items.size());
    if (in.is_pressed(Action::down) && v.sel + 1 < n) { ++v.sel; fb.play(audio::Cue::select, 0.35f); }
    if (in.is_pressed(Action::up) && v.sel > 0) { --v.sel; fb.play(audio::Cue::select, 0.35f); }
    if (!n) return;
    const CItem &c = v.items[static_cast<std::size_t>(std::clamp(v.sel, 0, n - 1))];
    std::string dir; { std::lock_guard<std::mutex> lk(mx_); dir = dir_dl_; }
    if (in.is_pressed(Action::confirm))
    {
        if (c.kind == 'd') { v.path.push_back({c.id, c.name}); list_cloud(); fb.play(audio::Cue::select, 0.8f); }
        else { push("CLOUDGET\t" + id + "\tf\t" + c.id + "\t" + dir + "\t0"); notify(clip("Downloading " + c.name, 50) + " \xE2\x86\x92 " + clip_tail(dir, 24)); fb.play(audio::Cue::select, 0.9f); }
    }
    if (in.is_pressed(Action::west))
    {   // Square: a whole torrent or folder (the one selected, or the one open)
        const bool here = c.kind != 'd' && !v.path.empty();
        const std::string item = here ? v.path.back().first : c.id, name = here ? v.path.back().second : c.name;
        if (c.kind == 'd' || here) { push("CLOUDGET\t" + id + "\td\t" + item + "\t" + dir + "\t0"); notify(clip("Downloading all of " + name, 54)); fb.play(audio::Cue::select, 0.9f); }
    }
}

// ------------------------------------------------------------------ a torrent's files
void TorrentDl::open_files(int slot, const std::string &name)
{
    fv_ = FileView{};
    fv_.open = true; fv_.slot = slot; fv_.name = name;
    fv_.asked = ask("TFILES " + std::to_string(slot), 8000);
}
void TorrentDl::files_input(const InputFrame &in, app::Feedback &fb)
{
    FileView &v = fv_;
    v.again -= 1.0f / 60.0f;
    if (v.asked)
    {
        std::string out;
        if (answered(v.asked, out))
        {
            v.asked = 0; v.again = 3.0f;
            std::vector<FileRow> rows;
            for (const auto &ln : split(out, '\n'))
            {   // index wanted priority size pct name
                const auto f = split(ln, '\t');
                if (ln == "." || f.size() < 6) continue;
                FileRow r; r.index = std::atoi(f[0].c_str()); r.wanted = f[1] == "1"; r.prio = std::atoi(f[2].c_str());
                r.size = std::atoll(f[3].c_str()); r.pct = std::atoi(f[4].c_str()); r.name = f[5];
                rows.push_back(std::move(r));
            }
            v.rows = std::move(rows);
        }
    }
    else if (v.again <= 0.0f) v.asked = ask("TFILES " + std::to_string(v.slot), 8000);
    Item cur; bool found = false;
    { std::lock_guard<std::mutex> lk(mx_); for (const auto &it : items_) if (it.bt && it.id == "t" + std::to_string(v.slot)) { cur = it; found = true; } }
    if (in.is_pressed(Action::back))
    {
        v.open = false;
        if (found && cur.await) notify("Waiting: open it again to choose its files and start it");
        fb.play(audio::Cue::modal_close, 0.8f);
        return;
    }
    const int n = static_cast<int>(v.rows.size());
    if (in.is_pressed(Action::down) && v.sel + 1 < n) { ++v.sel; fb.play(audio::Cue::select, 0.3f); }
    if (in.is_pressed(Action::up) && v.sel > 0) { --v.sel; fb.play(audio::Cue::select, 0.3f); }
    if (in.is_pressed(Action::jump_next)) v.sel = std::min(n - 1, v.sel + 8);
    if (in.is_pressed(Action::jump_prev)) v.sel = std::max(0, v.sel - 8);
    const std::string slot = std::to_string(v.slot);
    const auto mode_of = [](const FileRow &r) { return !r.wanted ? 0 : r.prio < 0 ? 1 : r.prio > 0 ? 3 : 2; };
    const auto set = [&](FileRow &r, int mode)
    {
        r.wanted = mode != 0; r.prio = mode == 1 ? -1 : mode == 3 ? 1 : 0;
        push("TFSET " + slot + " " + std::to_string(r.index) + " " + std::to_string(mode));
    };
    if (n && (in.is_pressed(Action::confirm) || in.is_pressed(Action::left) || in.is_pressed(Action::right)))
    {   // Cross: in or out; Left/Right: skip < low < normal < high
        FileRow &r = v.rows[static_cast<std::size_t>(std::clamp(v.sel, 0, n - 1))];
        const int m = mode_of(r);
        const int want = in.is_pressed(Action::confirm) ? (m ? 0 : 2) : std::clamp(m + (in.is_pressed(Action::right) ? 1 : -1), 0, 3);
        if (want != m) { set(r, want); fb.play(audio::Cue::select, 0.6f); }
        v.again = 3.0f;
    }
    if (n && in.is_pressed(Action::west))
    {   // Square: all of them, or none when all are in
        bool all = true; for (const auto &r : v.rows) all &= r.wanted;
        for (auto &r : v.rows) { r.wanted = !all; r.prio = 0; }
        push("TFSET " + slot + " -1 " + (all ? "0" : "2"));
        fb.play(audio::Cue::select, 0.7f); v.again = 3.0f;
    }
    if (in.is_pressed(Action::menu) && found)
    {   // Options: pieces in order, on or off
        push("TSEQ " + slot + " " + (cur.seq ? "0" : "1"));
        { std::lock_guard<std::mutex> lk(mx_); for (auto &it : items_) if (it.id == cur.id) it.seq = !cur.seq; }
        notify(cur.seq ? "Pieces: the rarest first (fastest)" : "Pieces in order: the start of each file comes first");
        fb.play(audio::Cue::select, 0.7f);
    }
    if (in.is_pressed(Action::north) && found && cur.await)
    {   // Triangle: start it with the files chosen
        bool any = false; for (const auto &r : v.rows) any |= r.wanted;
        if (!any) { notify("Choose at least one file"); return; }
        push("TPAUSE " + slot + " 0");
        { std::lock_guard<std::mutex> lk(mx_); for (auto &it : items_) if (it.id == cur.id) { it.await = false; it.state = "active"; } }
        v.open = false; notify("Started with the files you chose"); fb.play(audio::Cue::select, 1.0f);
    }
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
    if (acv_.open) { acct_input(in, fb); return; }
    if (clv_.open) { cloud_input(in, fb); return; }
    if (fv_.open) { files_input(in, fb); return; }
    if (in.is_pressed(Action::touch)) { qr_open_ = true; fb.play(audio::Cue::modal_open, 0.8f); return; }
    std::vector<Item> list = tab_items(tab_);
    int &sel = sel_[tab_];
    sel = list.empty() ? 0 : std::clamp(sel, 0, static_cast<int>(list.size()) - 1);
    const Item *cur = list.empty() || tab_ == 2 ? nullptr : &list[static_cast<std::size_t>(sel)];
    // the OPTIONS menu
    if (opt_open_)
    {
        const std::vector<Opt> rows = opt_rows(cur);
        const int n = static_cast<int>(rows.size());
        if (in.is_pressed(Action::back) || in.is_pressed(Action::menu)) { opt_open_ = false; restart_armed_ = 0.0f; fb.play(audio::Cue::modal_close, 0.8f); return; }
        if (in.is_pressed(Action::down)) opt_sel_ = (opt_sel_ + 1) % n;
        if (in.is_pressed(Action::up)) opt_sel_ = (opt_sel_ + n - 1) % n;
        opt_sel_ = std::clamp(opt_sel_, 0, n - 1);
        const Opt o = rows[static_cast<std::size_t>(opt_sel_)];
        const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
        static const int kCaps[] = {0, 512, 1024, 2048, 5120, 10240};
        if (d)
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (o == Opt::max_dl) { max_dl_ = std::clamp(max_dl_ + d, 1, 5); pending_.push_back("SET\tmax_dl\t" + std::to_string(max_dl_)); }
            if (o == Opt::max_tr) { max_tr_ = std::clamp(max_tr_ + d, 1, 5); pending_.push_back("SET\tmax_tr\t" + std::to_string(max_tr_)); }
            if (o == Opt::cap) { int k = 0; while (k < 5 && kCaps[k] != cap_) ++k; k = std::clamp(k + d, 0, 5); cap_ = kCaps[k]; pending_.push_back("SET\tcap\t" + std::to_string(cap_)); }
            if (o == Opt::seq && cur && cur->bt && (d > 0) != cur->seq)
            {
                pending_.push_back("TSEQ " + cur->id.substr(1) + " " + (d > 0 ? "1" : "0"));
                for (auto &it : items_) if (it.id == cur->id) it.seq = d > 0;
            }
        }
        if (in.is_pressed(Action::confirm))
        {
            fb.play(audio::Cue::select, 0.9f);
            if (o == Opt::pause && cur) { act_on(*cur, cur->state == "paused" || cur->state == "error" ? "resume" : "pause"); opt_open_ = false; }
            else if (o == Opt::retry && cur) { act_on(*cur, "resume"); opt_open_ = false; notify("Trying again"); }
            else if (o == Opt::files && cur) { opt_open_ = false; open_files(std::atoi(cur->id.c_str() + 1), cur->label); }
            else if (o == Opt::seq && cur)
            {
                push("TSEQ " + cur->id.substr(1) + " " + (cur->seq ? "0" : "1"));
                std::lock_guard<std::mutex> lk(mx_);
                for (auto &it : items_) if (it.id == cur->id) it.seq = !cur->seq;
            }
            else if (o == Opt::astorrent && cur) { act_on(*cur, "torrent"); opt_open_ = false; notify("Downloading it with the torrent engine instead"); }
            else if (o == Opt::remove && cur)
            {
                act_on(*cur, cur->bt || cur->cloud ? "remove" : (cur->state == "done" ? "remove" : "cancel")); opt_open_ = false;
                notify(cur->cloud ? "Removed from the list: it stays in your cloud" : "Removed from the list: the file stays");
            }
            else if (o == Opt::del && cur)
            {   // delete with the file
                act_on(*cur, cur->bt ? "remove" : (cur->state == "done" ? "remove" : "cancel"));
                if (!cur->bt && !cur->dest.empty()) ::unlink(cur->dest.c_str());
                opt_open_ = false; notify("Deleted with the file");
            }
            else if (o == Opt::restart)
            {   // restart the service: what was coming down, links and torrents, goes on in the new one by itself
                restart_armed_ = 0.0f; restart_req_ = true; opt_open_ = false; notify("Restarting the download service: downloads go on after");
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
            bool ask_d; std::string start;
            { std::lock_guard<std::mutex> lk(mx_); ask_d = ask_dir_; start = h.link.rfind("magnet:", 0) == 0 ? dir_tr_ : dir_dl_; }
            if (ask_d) { open_picker(Picker::add, start, h.link, h.title, later); fb.play(audio::Cue::modal_open, 0.8f); return; }
            push((later ? "ADD2P\t" : "ADD2\t") + h.link); // ADD2P: added paused (ptdld)
            notify(later ? "Added to the queue, paused: Triangle starts it" : "Downloading: " + h.title);
            fb.play(audio::Cue::select, 0.9f);
        }
        return;
    }
    // the queue and the settings tab
    if (in.is_pressed(Action::page_next)) { tab_ = (tab_ + 1) % 3; fb.play(audio::Cue::select, 0.5f); }
    if (in.is_pressed(Action::page_prev)) { tab_ = (tab_ + 2) % 3; fb.play(audio::Cue::select, 0.5f); }
    if (in.is_pressed(Action::west)) { page_ = Page::search; if (query_.empty()) { kbd_open_ = true; kbd_.enter(); } fb.play(audio::Cue::modal_open, 0.8f); return; }
    if (tab_ == 2) { settings_input(in, fb); return; }
    if (in.is_pressed(Action::down) && !list.empty()) sel = std::min(sel + 1, static_cast<int>(list.size()) - 1);
    if (in.is_pressed(Action::up)) sel = std::max(sel - 1, 0);
    if (in.is_pressed(Action::menu)) { opt_open_ = true; opt_sel_ = 0; fb.play(audio::Cue::modal_open, 0.8f); return; }
    if (!cur) return;
    // the detail panel is always open beside the list: Cross opens what can be done with the selected download (a torrent
    // waiting for its files: the files)
    if (in.is_pressed(Action::confirm))
    {
        if (cur->bt && cur->await) open_files(std::atoi(cur->id.c_str() + 1), cur->label);
        else { opt_open_ = true; opt_sel_ = 0; }
        fb.play(audio::Cue::modal_open, 0.8f);
        return;
    }
    if (in.is_pressed(Action::north) && !cur->cloud) { act_on(*cur, cur->state == "paused" || cur->state == "error" ? "resume" : "pause"); fb.play(audio::Cue::select, 0.9f); }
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
    if (it.cloud)
    {   // a cloud: three round puffs on a flat base
        l.circle(cx - 8, cy + 3, 8, c); l.circle(cx + 9, cy + 3, 8, c); l.circle(cx + 1, cy - 5, 11, c);
        l.rounded_rect({cx - 16, cy + 2, 33, 9}, 4, c);
    }
    else if (it.state == "paused" && !it.await)
    {
        l.line(cx - 7, cy - 12, cx - 7, cy + 12, 5, c); l.line(cx + 7, cy - 12, cx + 7, cy + 12, 5, c);
    }
    else if (it.bt)
    {   // the magnet: a horseshoe opening upwards, the curve built from short capsules so its orientation does not
        // depend on the arc shape's angle convention
        const float r = 11.0f, w = 8.0f, by = cy + 2.0f;
        float px = cx + r, py = by;
        for (int k = 1; k <= 12; ++k)
        {
            const float a = 3.14159265f * static_cast<float>(k) / 12.0f;
            const float nx = cx + r * std::cos(a), ny = by + r * std::sin(a);
            l.line(px, py, nx, ny, w, c); px = nx; py = ny;
        }
        l.line(cx - r, by, cx - r, cy - 8, w, c); l.line(cx + r, by, cx + r, cy - 8, w, c);
        l.line(cx - r, cy - 9, cx - r, cy - 14, w, kWhite); l.line(cx + r, cy - 9, cx + r, cy - 14, w, kWhite);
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
    ui::text(l, f.title.font ? f.title : f.semibold, "TORRENT & DL", 160, 100, 44, kWhite);
    l.bordered_rect({640, 58, 460, 52}, 26, kWhite.with_alpha(0.07f), 2, kAcc.with_alpha(0.45f));
    ui::text(l, f.regular, "Search links and torrents", 680, 92, 21, kSub);
    ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::square, 1066, 84, 20);
    // right: what comes in, what goes out, the free space (the service's figures: see loop())
    float down = 0.0f, up = 0.0f; long long fr; std::string svc;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const auto &it : items_)
        {
            if (it.state == "active" && !it.cloud) down += it.kbps; // a cloud's speed is on its servers, not on the PS5's line
            if (it.bt && (it.state == "active" || it.state == "seeding")) up += it.up_kbps;
        }
        fr = free_;
        svc = svc_note_;
    }
    float x = 1840;
    x -= ui::text(l, f.regular, "/data  \xC2\xB7  " + (fr >= 0 ? human(fr) + " free" : std::string("? free")), x, 94, 21, kSub, gfx::Align::right) + 34;
    x -= ui::text(l, f.semibold, "\xE2\x86\x91 " + speed(up), x, 94, 22, up > 0 ? kLime : kDim, gfx::Align::right) + 30;
    ui::text(l, f.semibold, "\xE2\x86\x93 " + speed(down), x, 94, 22, down > 0 ? kWhite : kDim, gfx::Align::right);
    // the tabs: what is coming down (links and torrents together), what is finished, the settings
    static const char *kTabs[] = {"Downloading", "Completed", "Settings"};
    x = 80;
    for (int i = 0; i < 3; ++i)
    {
        const std::string lab = kTabs[i] + (i < 2 ? "  " + std::to_string(tab_items(i).size()) : std::string());
        const float w = f.semibold.measure(lab, 20) + 44;
        const bool on = tab_ == i && page_ == Page::queue;
        l.rounded_rect({x, 150, w, 44}, 22, on ? kAcc : kWhite.with_alpha(0.07f));
        ui::text(l, f.semibold, lab, x + w / 2, 179, 20, on ? kAccDk : kSub, gfx::Align::center);
        x += w + 12;
    }
    if (!svc.empty())
    {   // the service of an older build is still the one running, and why: beside the tabs for as long as it lasts
        const float w = f.regular.measure(svc, 18) + 58;
        l.bordered_rect({x + 12, 152, w, 40}, 20, kAcc.with_alpha(0.08f), 1.5f, kAcc.with_alpha(0.40f));
        l.rounded_rect({x + 30, 167, 10, 10}, 5, kAccL);
        ui::text(l, f.regular, svc, x + 52, 178, 18, kAccL);
    }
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
        if (glyphb) { ui::draw_button(l, f, ui::GlyphStyle::dark(), b, x + 15, 1035, 24); x += 50; }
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
void TorrentDl::progress_ring(gfx::DrawList &l, float cx, float cy, float r, float th, float frac, Color c) const
{   // the track, then the done part as a chain of short capsules from the top, clockwise: the arc shape came out bent
    // on the console (the old magnet), these do not depend on it
    l.ring(cx, cy, r, th, kWhite.with_alpha(0.10f));
    frac = std::clamp(frac, 0.0f, 1.0f);
    if (frac <= 0.0f) return;
    const float rc = r - th / 2;
    const int n = std::max(2, static_cast<int>(96 * frac));
    float px = cx, py = cy - rc;
    for (int k = 1; k <= n; ++k)
    {
        const float a = -1.5707963f + 6.2831853f * frac * static_cast<float>(k) / static_cast<float>(n);
        const float nx = cx + rc * std::cos(a), ny = cy + rc * std::sin(a);
        l.line(px, py, nx, ny, th, c); px = nx; py = ny;
    }
}
void TorrentDl::draw_queue(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const std::vector<Item> list = tab_items(tab_);
    const int sel = list.empty() ? 0 : std::clamp(sel_[tab_], 0, static_cast<int>(list.size()) - 1);
    constexpr int kVis = 7;
    const int first = std::clamp(sel - 3, 0, std::max(0, static_cast<int>(list.size()) - kVis));
    std::string status;
    { std::lock_guard<std::mutex> lk(mx_); status = status_; }
    if (list.empty())
    {
        l.rounded_rect({80, 214, 700, 300}, 22, kWhite.with_alpha(0.04f));
        ui::text(l, f.semibold, !status.empty() ? fit(f.semibold, status, 24, 640) : tab_ == 1 ? "Nothing finished yet" : "Nothing downloading", 430, 344, 26, kWhite, gfx::Align::center);
        ui::text(l, f.regular, "Add links, magnets, torrents or any file", 430, 392, 20, kSub, gfx::Align::center);
        ui::text(l, f.regular, "from your phone or PC, or search with Square", 430, 422, 20, kSub, gfx::Align::center);
        draw_invite(l);
        return;
    }
    for (int k = first; k < static_cast<int>(list.size()) && k < first + kVis; ++k)
    {
        const Item &it = list[static_cast<std::size_t>(k)];
        const float y = 214 + static_cast<float>(k - first) * 104;
        const bool focus = k == sel;
        if (focus) l.shadow({80, y, 700, 92}, 20, 16, Color::rgb(0x000000, 0.40f));
        l.bordered_rect({80, y, 700, 92}, 20, kWhite.with_alpha(focus ? 0.12f : 0.045f), focus ? 3.0f : 0.0f, focus ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        const Color col = it.await ? Color::rgb(0xfcd34d) : it.cloud && it.phase >= 3 && it.phase <= 4 ? kLime
                        : it.state == "active" ? kAcc : it.state == "seeding" || it.state == "done" ? kLime : it.state == "error" ? kRed : kDim;
        l.rounded_rect({102, y + 18, 56, 56}, 16, col.with_alpha(0.16f));
        glyph(l, it, 130, y + 46, col);
        // right: the speed while it comes down, otherwise the state as a chip
        float rx = 755;
        if (it.state == "active" && it.kbps > 0 && !it.cloud) rx -= ui::text(l, f.semibold, speed(it.kbps), rx, y + 40, 17, kWhite, gfx::Align::right);
        else
        {
            const std::string w = state_word(it);
            const float cw = f.semibold.measure(w, 14) + 24;
            l.rounded_rect({rx - cw, y + 20, cw, 28}, 14, col.with_alpha(0.16f));
            ui::text(l, f.semibold, w, rx - cw / 2, y + 39, 14, it.state == "paused" || it.state == "queued" ? kSub : col, gfx::Align::center);
            rx -= cw;
        }
        ui::text(l, f.semibold, fit(f.semibold, it.label, 20, rx - 179 - 16), 179, y + 35, 20, kWhite);
        {   // how much of how much, and how long it still takes
            std::string m;
            if (it.total > 0) m = (it.state == "done" || it.state == "seeding" ? human(it.total) : human(it.have) + " of " + human(it.total));
            else if (it.have > 0) m = human(it.have);
            else if (it.bt) m = std::to_string(it.peers) + " peers";
            const int left = time_left(it);
            if (left >= 0) m += (m.empty() ? "" : "  \xC2\xB7  ") + duration(left) + " left";
            if (it.cloud)
            {   // where it is: the service, how far it got there, then what happened to it
                m = it.prov + "  \xC2\xB7  " + (it.phase == 1 ? std::to_string(it.progress) + "% in the cloud" + (it.kbps > 0 ? "  \xC2\xB7  " + speed(it.kbps) : std::string())
                                                : it.phase == 0 ? std::string("sending it to the cloud") : it.phase == 2 ? std::string("ready: getting the direct links") : it.err);
                if (it.total > 0 && it.phase <= 2) m += "  \xC2\xB7  " + human(it.total);
            }
            else if (it.await) m = "Waiting for you: Cross chooses its files";
            else if ((it.state == "error" || it.state == "queued") && !it.err.empty()) m = it.err;   // why it waits, or why it failed
            else if (it.state == "active" && !it.err.empty()) m = "Reconnecting (" + it.err + ")";
            ui::text(l, f.regular, fit(f.regular, m, 15, 576), 179, y + 60, 15, it.state == "error" ? kRed : it.await ? Color::rgb(0xfcd34d) : kSub);
        }
        l.rounded_rect({179, y + 72, 576, 6}, 3.0f, kWhite.with_alpha(0.10f));
        const float fr = it.state == "done" || it.state == "seeding" || (it.cloud && it.phase >= 2 && it.phase <= 4) ? 1.0f : std::clamp(static_cast<float>(it.progress) / 100.0f, 0.0f, 1.0f);
        if (fr > 0) l.gradient_rect_h({179, y + 72, std::max(6.0f, 576 * fr), 6}, 3.0f, it.state == "error" ? kRed : it.state == "paused" || it.state == "queued" ? kDim : kAcc,
                                      it.state == "error" ? kRed : it.state == "paused" || it.state == "queued" ? kDim : it.state == "done" || it.state == "seeding" ? kLime : kAccL);
    }
    if (first > 0) ui::text(l, f.regular, "\xE2\x96\xB2", 780, 206, 16, kDim, gfx::Align::right);
    if (first + kVis < static_cast<int>(list.size())) ui::text(l, f.regular, "\xE2\x96\xBC  " + std::to_string(static_cast<int>(list.size()) - first - kVis) + " more", 780, 960, 16, kDim, gfx::Align::right);
    draw_panel(l, list[static_cast<std::size_t>(sel)]);
}
void TorrentDl::draw_panel(gfx::DrawList &l, const Item &it) const
{
    if (it.cloud) { draw_cloud_panel(l, it); return; }
    const ui::Fonts &f = context_.fonts;
    const float X = 820, Y = 150, W = 1020, H = 810;
    l.bordered_rect({X, Y, W, H}, 30, kWhite.with_alpha(0.06f), 2, kAcc.with_alpha(0.25f));
    const bool done = it.state == "done" || it.state == "seeding";
    const Color col = it.state == "active" ? kAcc : done ? kLime : it.state == "error" ? kRed : kDim;
    const int pct = done ? 100 : std::clamp(it.progress, 0, 100);
    // top: the ring, the name, what it is and where it goes, the state
    progress_ring(l, X + 98, Y + 92, 56, 12, static_cast<float>(pct) / 100.0f, col);
    ui::text(l, f.semibold, std::to_string(pct) + "%", X + 98, Y + 102, pct >= 100 ? 24 : 28, kWhite, gfx::Align::center);
    const std::string word = state_word(it);
    const float cw = f.semibold.measure(word, 16) + 30;
    l.rounded_rect({X + W - 40 - cw, Y + 74, cw, 32}, 16, col.with_alpha(0.16f));
    ui::text(l, f.semibold, word, X + W - 40 - cw / 2, Y + 96, 16, it.state == "paused" || it.state == "queued" ? kSub : col, gfx::Align::center);
    ui::text(l, f.semibold, fit(f.semibold, it.label, 30, W - 220 - cw - 40), X + 178, Y + 88, 30, kWhite);
    const bool sent = !it.bt && it.origin == "UPLOAD";
    std::string sub = it.bt ? "Torrent" : sent ? "Sent from the web panel" : "Direct link";
    if (it.total > 0) sub += "  \xC2\xB7  " + human(it.total);
    if (!it.dest.empty()) sub += std::string("  \xC2\xB7  ") + (done ? "in " : "saving to ") + folder_of(it.dest);
    ui::text(l, f.regular, fit(f.regular, sub, 18, W - 220), X + 178, Y + 122, 18, kAccL);
    // the numbers
    const float sy = Y + 180;
    l.rounded_rect({X + 42, sy, W - 84, 114}, 20, Color::rgb(0x000000, 0.18f));
    struct Stat { std::string label, value, unit; };
    std::vector<Stat> st;
    const auto sp = [](float k) { Stat s; const std::string v = speed(k); const auto c = v.find(' '); s.value = v.substr(0, c); s.unit = c == std::string::npos ? "" : v.substr(c + 1); return s; };
    const auto sz = [](long long b) { Stat s; const std::string v = human(b); const auto c = v.find(' '); s.value = v.substr(0, c); s.unit = c == std::string::npos ? "" : v.substr(c + 1); return s; };
    int eta = it.eta >= 0 ? it.eta : time_left(it);
    if (eta < 0) eta = time_left(it);
    const auto split2 = [](const std::string &v) { Stat s; const auto c = v.find(' '); s.value = v.substr(0, c); s.unit = c == std::string::npos ? "" : v.substr(c + 1); return s; };
    if (!done) { Stat s = sp(it.state == "active" ? it.kbps : 0.0f); s.label = "DOWN"; st.push_back(s); }
    if (it.bt && it.info) { Stat s = sp(it.up_kbps); s.label = "UP"; st.push_back(s); }
    if (!done) { Stat s = split2(it.state == "active" && eta >= 0 ? duration(eta) : "-"); s.label = "TIME LEFT"; st.push_back(s); }
    if (!done && (it.have > 0 || it.total > 0)) { Stat s = sz(it.have); s.label = "DOWNLOADED"; st.push_back(s); }
    if (it.total > 0) { Stat s = sz(it.total); s.label = "SIZE"; st.push_back(s); }
    else if (done && it.have > 0) { Stat s = sz(it.have); s.label = "SIZE"; st.push_back(s); }
    if (done && it.elapsed > 0) { Stat s = split2(duration(static_cast<int>(std::min<long long>(it.elapsed, 99 * 86400LL)))); s.label = "TOOK"; st.push_back(s); }
    if (it.bt) { Stat s; s.label = "PEERS"; s.value = std::to_string(it.peers); if (it.info) s.unit = std::to_string(it.peers_send) + " sending"; st.push_back(s); }
    // equal columns, each unit cut to what is left of its column
    const float colw = (W - 84 - 52) / static_cast<float>(std::max<std::size_t>(st.size(), 1));
    float cx = X + 68;
    for (const auto &s : st)
    {
        ui::text(l, f.semibold, s.label, cx, sy + 36, 13, kDim);
        const float vw = ui::text(l, f.semibold, s.value, cx, sy + 76, 30, kWhite);
        if (!s.unit.empty()) ui::text(l, f.regular, fit(f.regular, s.unit, 17, colw - vw - 18), cx + vw + 7, sy + 76, 17, kSub);
        if (s.label == "TIME LEFT" && it.elapsed >= 0) // and, small, the time it has been coming down so far
            ui::text(l, f.regular, fit(f.regular, duration(static_cast<int>(std::min<long long>(it.elapsed, 99 * 86400LL))) + " elapsed", 14, colw - 8), cx, sy + 100, 14, kDim);
        cx += colw;
    }
    float y = sy + 154;
    if (it.bt && it.info && it.meta && !it.map.empty())
    {   // the pieces: one square per piece (or per run of them), have / arriving / missing
        const int n = static_cast<int>(std::min<std::size_t>(it.map.size(), 600));
        const int per = std::max(1, (it.pieces + n - 1) / std::max(1, n));
        std::string lab = std::to_string(it.pieces) + " PIECES OF " + (it.piece_kb >= 1024 ? std::to_string(it.piece_kb / 1024) + " MB" : std::to_string(it.piece_kb) + " KB");
        if (per > 1) lab += "  \xC2\xB7  ONE SQUARE = " + std::to_string(per);
        if (it.ratio >= 0) { char t[24]; std::snprintf(t, sizeof t, "  \xC2\xB7  RATIO %.2f", it.ratio / 100.0); lab += t; }
        ui::text(l, f.semibold, lab, X + 42, y, 15, kDim);
        float lx = X + W - 42;
        const std::pair<const char *, Color> legend[] = {{"missing", kWhite.with_alpha(0.15f)}, {"arriving", Color::rgb(0xfcd34d)}, {"have", kAcc}};
        for (const auto &g : legend)
        {
            lx -= ui::text(l, f.regular, g.first, lx, y, 15, kDim, gfx::Align::right) + 8;
            l.rounded_rect({lx - 12, y - 12, 12, 12}, 3, g.second); lx -= 30;
        }
        const int cols = 60, rows = (n + cols - 1) / cols;
        const float pitch = (W - 84) / static_cast<float>(cols), cell = pitch - 4;
        for (int i = 0; i < n; ++i)
        {
            const char c = it.map[static_cast<std::size_t>(i)];
            const Color cc = c == '2' ? kAcc : c == '1' ? Color::rgb(0xfcd34d) : kWhite.with_alpha(0.08f);
            l.rounded_rect({X + 42 + static_cast<float>(i % cols) * pitch, y + 18 + static_cast<float>(i / cols) * 17, cell, 13}, 3, cc);
        }
        y += 18 + static_cast<float>(std::max(rows, 1)) * 17 + 40;
    }
    else
    {   // a link (or a torrent still without its details): the progress as one wide bar, and what is known
        ui::text(l, f.semibold, it.bt ? "GETTING THE TORRENT'S DETAILS FROM PEERS..." : "PROGRESS", X + 42, y, 15, kDim);
        l.rounded_rect({X + 42, y + 20, W - 84, 18}, 9, kWhite.with_alpha(0.10f));
        if (pct > 0) l.gradient_rect_h({X + 42, y + 20, std::max(18.0f, (W - 84) * static_cast<float>(pct) / 100.0f), 18}, 9, col, done ? kLime : it.state == "active" ? kAccL : col);
        y += 90;
        std::vector<std::pair<std::string, std::string>> rows;
        rows.push_back({"Saved to", it.dest.empty() ? std::string(it.bt ? "known once the torrent has its files" : "-") : it.dest});
        if (!it.bt) rows.push_back({"From", sent ? std::string("a file sent from the web panel") : it.src.empty() ? std::string("-") : site_of(it.src)});
        if (!it.err.empty()) rows.push_back({it.state == "error" ? "Error" : "Status", it.err});
        for (const auto &r : rows)
        {
            ui::text(l, f.regular, r.first, X + 42, y, 17, kDim);
            ui::text(l, f.semibold, fit(f.semibold, r.second, 22, W - 84, r.first == "Saved to"), X + 42, y + 32, 22, r.first == "Error" ? kRed : kWhite);
            y += 82;
        }
        // the room left: how to add more from a phone or a PC
        const float qy = Y + H - 240;
        l.rounded_rect({X + 42, qy, W - 84, 198}, 22, kAcc.with_alpha(0.08f));
        draw_qr(l, X + 62, qy + 20, 158);
        std::string pin, ip;
        { std::lock_guard<std::mutex> lk(mx_); pin = pin_; ip = ip_; }
        ui::text(l, f.semibold, "Add more from your phone or PC", X + 250, qy + 62, 23, kAccL);
        ui::text(l, f.regular, "Scan the code, or open  http://" + (ip.empty() ? std::string("...") : ip) + ":7777", X + 250, qy + 100, 18, kSub);
        ui::text(l, f.regular, "PIN  " + (pin.empty() ? std::string("...") : pin) + "   \xC2\xB7   Touchpad: the code full screen", X + 250, qy + 132, 18, kSub);
        return;
    }
    // peers and files side by side
    const float c1 = X + 42, c2 = X + 508, w1 = 430, w2 = W - 42 - 508;
    ui::text(l, f.semibold, "PEERS  \xC2\xB7  FASTEST", c1, y, 15, kDim);
    ui::text(l, f.semibold, "FILES  \xC2\xB7  " + std::to_string(it.files_total) + (it.files_total == 1 ? " FILE" : " FILES"), c2, y, 15, kDim);
    {   // how its pieces come, and where the files are chosen
        const std::string how = it.await ? "CROSS: CHOOSE THEM" : it.seq ? "IN ORDER  \xC2\xB7  OPTIONS" : "OPTIONS: CHOOSE";
        ui::text(l, f.semibold, how, c2 + w2, y, 13, it.await ? Color::rgb(0xfcd34d) : kDim, gfx::Align::right);
    }
    const float ry = y + 14;
    if (it.peer_list.empty()) ui::text(l, f.regular, it.state == "paused" ? "Paused: no peers" : "Looking for peers...", c1, ry + 34, 17, kSub);
    for (std::size_t i = 0; i < it.peer_list.size() && i < 4; ++i)
    {
        const Peer &p = it.peer_list[i];
        const float yy = ry + static_cast<float>(i) * 44;
        l.rounded_rect({c1, yy, w1, 1}, 0, kWhite.with_alpha(0.09f));
        ui::text(l, f.regular, fit(f.regular, p.addr, 16, 132), c1, yy + 29, 16, kSub);
        ui::text(l, f.regular, fit(f.regular, p.client, 16, 150), c1 + 138, yy + 29, 16, kWhite);
        ui::text(l, f.semibold, speed(p.kbps), c1 + 380, yy + 29, 16, p.kbps > 0 ? kWhite : kDim, gfx::Align::right);
        l.rounded_rect({c1 + 390, yy + 19, 40, 6}, 3, kWhite.with_alpha(0.10f));   // how much of the torrent it has
        l.rounded_rect({c1 + 390, yy + 19, std::max(6.0f, 40.0f * std::clamp(p.pct, 0, 100) / 100.0f), 6}, 3, kAcc);
    }
    for (std::size_t i = 0; i < it.files.size() && i < 4; ++i)
    {
        const TFile &tf = it.files[i];
        const float yy = ry + static_cast<float>(i) * 44;
        l.rounded_rect({c2, yy, w2, 1}, 0, kWhite.with_alpha(0.09f));
        if (tf.wanted) { l.rounded_rect({c2, yy + 11, 22, 22}, 6, kAcc); l.line(c2 + 5, yy + 22, c2 + 10, yy + 27, 3, kAccDk); l.line(c2 + 10, yy + 27, c2 + 17, yy + 17, 3, kAccDk); }
        else l.bordered_rect({c2, yy + 11, 22, 22}, 6, kWhite.with_alpha(0.0f), 2, kDim);
        const std::string pc = tf.wanted ? std::to_string(std::clamp(tf.pct, 0, 100)) + "%" : "-";
        ui::text(l, f.semibold, pc, c2 + w2, yy + 29, 16, kWhite, gfx::Align::right);
        const float szw = ui::text(l, f.regular, human(tf.size), c2 + w2 - 62, yy + 29, 16, kSub, gfx::Align::right);
        ui::text(l, f.regular, fit(f.regular, tf.name, 16, w2 - 34 - 62 - szw - 14, true), c2 + 34, yy + 29, 16, tf.wanted ? kWhite : kDim);
    }
    if (it.files_total > 4) ui::text(l, f.regular, "+ " + std::to_string(it.files_total - 4) + " more", c2, ry + 4 * 44 + 22, 15, kDim);
}
void TorrentDl::draw_invite(gfx::DrawList &l) const
{   // nothing listed: the panel invites to add something from a phone or a PC
    const ui::Fonts &f = context_.fonts;
    const float X = 820, Y = 150, W = 1020, H = 810;
    l.bordered_rect({X, Y, W, H}, 30, kAcc.with_alpha(0.07f), 2, kAcc.with_alpha(0.45f));
    draw_qr(l, X + 60, Y + 150, 420);
    ui::text(l, f.title.font ? f.title : f.semibold, "ADD FROM YOUR", X + 530, Y + 210, 38, kAccL);
    ui::text(l, f.title.font ? f.title : f.semibold, "PHONE OR PC", X + 530, Y + 254, 38, kAccL);
    ui::text(l, f.regular, "Scan the code, then paste a link or a magnet,", X + 530, Y + 312, 19, kSub);
    ui::text(l, f.regular, "send a .torrent or any other file.", X + 530, Y + 340, 19, kSub);
    std::string pin, ip;
    { std::lock_guard<std::mutex> lk(mx_); pin = pin_; ip = ip_; }
    l.rounded_rect({X + 530, Y + 380, 400, 48}, 24, Color::rgb(0x000000, 0.28f));
    ui::text(l, f.semibold, "http://" + (ip.empty() ? std::string("...") : ip) + ":7777", X + 730, Y + 412, 21, kWhite, gfx::Align::center);
    ui::text(l, f.regular, "PIN", X + 530, Y + 486, 18, kDim);
    std::string sp; for (char c : pin) { sp += c; sp += ' '; }
    ui::text(l, f.semibold, sp.empty() ? "..." : sp, X + 580, Y + 490, 32, kWhite);
    ui::text(l, f.regular, "Touchpad: the code full screen", X + 530, Y + 548, 18, kDim);
    ui::text(l, f.regular, "Downloads keep going with the app closed", X + 530, Y + 576, 18, kDim);
}
void TorrentDl::draw_settings(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const std::vector<SetRow> rows = set_rows();
    const int n = static_cast<int>(rows.size());
    const int sel = std::clamp(set_sel_, 0, std::max(0, n - 1));
    // one list in sections, scrolled so the row selected stays in view: the lines (headings and rows) laid out first
    static const char *kHead[] = {"GENERAL", "TORRENTS", "CLOUD ACCOUNTS", "SEARCH SOURCES"};
    struct Line { int row; int head; float y, h; };
    std::vector<Line> lines;
    float y = 0;
    int group = -1;
    for (int i = 0; i < n; ++i)
    {
        if (rows[static_cast<std::size_t>(i)].group != group)
        {
            group = rows[static_cast<std::size_t>(i)].group;
            if (group > 0) { lines.push_back({-1, group, y, 52}); y += 52; }
        }
        lines.push_back({i, -1, y, 52}); y += 52;
    }
    const float top = 208, bottom = 972, view = bottom - top;
    float sy = 0;
    for (const auto &ln : lines)
        if (ln.row == sel)
        {   // keep the selected row (and the heading above it) in view, with a row of room around it
            sy = std::clamp(ln.y - view * 0.45f, 0.0f, std::max(0.0f, y - view));
            if (ln.y - sy < 60 && ln.y > 0) sy = std::max(0.0f, ln.y - 60);
        }
    if (sy > 0)
        for (const auto &ln : lines)
            if (ln.y >= sy - 0.5f) { sy = ln.y; break; } // the first line shown starts at the top, never cut
    for (const auto &ln : lines)
    {
        const float yy = top + ln.y - sy;
        if (yy < top - 2 || yy + 46 > bottom + 4) continue;
        if (ln.head >= 0)
        {
            ui::text(l, f.semibold, kHead[ln.head], 96, yy + 34, 18, kAccL);
            l.rounded_rect({96 + f.semibold.measure(kHead[ln.head], 18) + 16, yy + 27, 1124 - f.semibold.measure(kHead[ln.head], 18) - 32, 1.5f}, 0, kAcc.with_alpha(0.25f));
            continue;
        }
        const SetRow &r = rows[static_cast<std::size_t>(ln.row)];
        const bool on = ln.row == sel;
        l.bordered_rect({80, yy, 1140, 46}, 15, kWhite.with_alpha(on ? 0.12f : 0.06f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        float lx = 112;
        if (r.kind == SetRow::acct)
        {   // a dot: connected (green), signed out (dim), needs signing in again (red)
            Acct a; { std::lock_guard<std::mutex> lk(mx_); if (r.sub < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(r.sub)]; }
            const Color dc = a.state == "none" ? kWhite.with_alpha(0.22f) : a.state == "error" ? kRed : a.state == "expired" ? Color::rgb(0xfcd34d) : kAcc;
            l.circle(lx + 6, yy + 23, 6, dc);
            lx += 24;
            ui::text(l, f.semibold, r.label, lx, yy + 31, 21, kWhite);
            const float lw = f.semibold.measure(r.label, 21);
            const char *how = a.kind == "code" ? "QR sign-in" : "API key";
            const float cw = f.semibold.measure(how, 13) + 20;
            l.rounded_rect({lx + lw + 14, yy + 12, cw, 22}, 11, kWhite.with_alpha(0.08f));
            ui::text(l, f.semibold, how, lx + lw + 14 + cw / 2, yy + 28, 13, kDim, gfx::Align::center);
            if (a.cache)
            {
                const float c2 = f.semibold.measure("Ready-at-once", 13) + 20;
                l.rounded_rect({lx + lw + 22 + cw, yy + 12, c2, 22}, 11, kAcc.with_alpha(0.12f));
                ui::text(l, f.semibold, "Ready-at-once", lx + lw + 22 + cw + c2 / 2, yy + 28, 13, kAccL, gfx::Align::center);
            }
        }
        else ui::text(l, f.semibold, r.label, lx, yy + 31, 21, kWhite);
        if (r.kind == SetRow::num) ui::text(l, f.semibold, "<  " + r.value + "  >", 1190, yy + 31, 21, on ? kAcc : kSub, gfx::Align::right);
        else if (r.kind == SetRow::folder)
        {   // a folder: its path, and how to change it
            float x = 1190;
            if (on) { x -= ui::text(l, f.regular, "Change", x, yy + 30, 18, kAccL, gfx::Align::right) + 8; ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::cross, x - 12, yy + 24, 20); x -= 40; }
            ui::text(l, f.regular, clip_tail(r.value, on ? 34 : 44), x, yy + 31, 19, on ? kWhite : kSub, gfx::Align::right);
        }
        else if (r.kind == SetRow::acct)
        {
            float x = 1190;
            if (on) { x -= ui::text(l, f.regular, r.value == "Not connected" || r.value == "Sign in again" ? "Connect" : "Manage", x, yy + 30, 18, kAccL, gfx::Align::right) + 18; ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::cross, x - 10, yy + 24, 20); x -= 50; }
            const bool warn = r.value == "Sign in again" || r.value == "Free account";
            ui::text(l, f.semibold, r.value, x, yy + 31, 19, r.lit ? kAcc : warn ? Color::rgb(0xfcd34d) : kDim, gfx::Align::right);
        }
        else ui::text(l, f.semibold, r.value, 1190, yy + 31, 21, r.lit ? kAcc : kDim, gfx::Align::right);
    }
    if (sy > 1) ui::text(l, f.regular, "\xE2\x96\xB2", 1212, 202, 15, kDim, gfx::Align::right);
    if (sy + view < y - 1) ui::text(l, f.regular, "\xE2\x96\xBC", 1212, 986, 15, kDim, gfx::Align::right);
    // the right side: about the row selected (an account, the cloud, the torrents' options), otherwise the web panel
    const SetRow *cur = n ? &rows[static_cast<std::size_t>(sel)] : nullptr;
    const float X = 1286;
    if (cur && cur->kind == SetRow::acct)
    {
        Acct a; { std::lock_guard<std::mutex> lk(mx_); if (cur->sub < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(cur->sub)]; }
        l.rounded_rect({X - 20, 208, 574, 470}, 26, kWhite.with_alpha(0.05f));
        ui::text(l, f.title.font ? f.title : f.semibold, a.name, X + 8, 262, 34, kWhite);
        const long long now = static_cast<long long>(std::time(nullptr));
        std::string st, st2; Color sc = kDim;
        if (a.state == "none") { st = "Not connected"; st2 = a.kind == "code" ? "Cross shows a QR: scan it, approve, done" : "Cross shows a QR: it opens the web panel on your phone, where you paste the API key"; }
        else if (a.state == "error") { st = "Sign in again"; st2 = a.note.empty() ? "The service refused the key" : a.note; sc = kRed; }
        else
        {
            st = a.premium > now ? "Premium until " : a.state == "expired" ? "Free account" : "Connected";
            if (a.premium > now) { char t[32]; const std::time_t tt = static_cast<std::time_t>(a.premium); std::strftime(t, sizeof t, "%d %b %Y", std::gmtime(&tt)); st += t; }
            st2 = a.user.empty() ? std::string() : "Signed in as " + a.user;
            sc = a.state == "expired" ? Color::rgb(0xfcd34d) : kAcc;
        }
        ui::text(l, f.semibold, st, X + 8, 306, 21, sc);
        {   // the line under it, on two lines when it is long
            const auto ls = wrap(f.regular, st2, 18, 520);
            for (std::size_t i = 0; i < ls.size() && i < 2; ++i) ui::text(l, f.regular, ls[i], X + 8, 338 + 24.0f * static_cast<float>(i), 18, kSub);
        }
        float yy = 412;
        const std::pair<const char *, bool> can[] = {{"Torrents downloaded on its servers", true}, {"Hoster links unlocked", a.id != "tb" && a.id != "oc" && a.id != "pio"},
                                                     {"Marks search results ready at once", a.cache}, {"Browse and download your cloud", true}};
        for (const auto &c : can)
        {
            if (c.second) { l.rounded_rect({X + 8, yy - 16, 20, 20}, 6, kAcc); l.line(X + 12, yy - 6, X + 16, yy - 2, 3, kAccDk); l.line(X + 16, yy - 2, X + 24, yy - 11, 3, kAccDk); }
            else l.bordered_rect({X + 8, yy - 16, 20, 20}, 6, kWhite.with_alpha(0.0f), 2, kDim);
            ui::text(l, f.regular, c.first, X + 42, yy, 18, c.second ? kWhite : kDim);
            yy += 40;
        }
        ui::text(l, f.regular, a.state == "none" ? "Not connected: nothing is sent to it." : a.on ? "Used for downloads.  Left/Right: off." : "Off: not used.  Left/Right: on.", X + 8, yy + 20, 17, kDim);
        draw_qr(l, X + 8, 706, 200);
        ui::text(l, f.regular, "Web panel: the accounts", X + 228, 760, 17, kDim);
        ui::text(l, f.regular, "are there too.", X + 228, 784, 17, kDim);
        return;
    }
    if (cur && cur->kind == SetRow::toggle && cur->sub >= 1)
    {
        static const char *kWhat[][4] = {
            {"Choose the files first", "A new torrent stops as soon as it knows", "its files. You pick the ones you want and", "how urgent each is, then it starts."},
            {"Pieces in order", "The start of each file comes first, so a", "video can be watched while it downloads.", "Off: the rarest pieces first (fastest)."},
            {"Torrents through the cloud", "A connected account downloads the torrent", "on its servers, then the files come to the", "PS5 as direct links, with no peers needed."},
            {"Hoster links", "Links to file hosters are unlocked by your", "account first: premium speed, no waiting", "pages, no captchas."}};
        const auto &w = kWhat[cur->sub - 1];
        l.rounded_rect({X - 20, 208, 574, 260}, 26, kWhite.with_alpha(0.05f));
        ui::text(l, f.semibold, w[0], X + 8, 262, 26, kWhite);
        for (int i = 1; i < 4; ++i) ui::text(l, f.regular, w[i], X + 8, 262 + 40.0f * static_cast<float>(i) + 8, 19, kSub);
        if (cur->sub >= 3)
        {   // which accounts would take it
            std::vector<std::string> names;
            { std::lock_guard<std::mutex> lk(mx_); for (const auto &a : accts_) if (a.state != "none" && a.state != "error" && a.on) names.push_back(a.name); }
            std::string t = names.empty() ? "No account connected yet: below." : "Connected: ";
            for (std::size_t i = 0; i < names.size(); ++i) t += (i ? ", " : "") + names[i];
            ui::text(l, f.semibold, fit(f.semibold, t, 18, 530), X + 8, 510, 18, names.empty() ? kDim : kAcc);
        }
        return;
    }
    std::string ip, pin, pm; bool ask;
    { std::lock_guard<std::mutex> lk(mx_); ip = ip_; pin = pin_; pm = portmap_; ask = ask_dir_; }
    draw_qr(l, 1286, 214, 300);
    ui::text(l, f.semibold, "Web panel", 1286, 566, 23, kWhite);
    ui::text(l, f.semibold, "http://" + (ip.empty() ? std::string("...") : ip) + ":7777", 1286, 602, 21, kAccL);
    ui::text(l, f.regular, "PIN " + (pin.empty() ? std::string("...") : pin), 1286, 636, 20, kSub);
    ui::text(l, f.regular, "Add or edit sources and accounts", 1286, 694, 18, kDim);
    ui::text(l, f.regular, "from the panel too.", 1286, 718, 18, kDim);
    ui::text(l, f.regular, ask ? "You choose the folder before" : "Downloads go to the default", 1286, 768, 18, kDim);
    ui::text(l, f.regular, ask ? "each download starts." : "folders set here.", 1286, 792, 18, kDim);
    ui::text(l, f.regular, "Keeps running with the app closed.", 1286, 842, 18, kDim);
    if (!pm.empty())
    {   // the torrent port on the router (UPnP / NAT-PMP): open means peers can reach the PS5 too
        const bool open = pm.find(" open (") != std::string::npos;   // "port N open (UPnP)", not "not opened"
        ui::text(l, f.semibold, "Torrent port", 1286, 898, 19, kWhite);
        ui::text(l, f.regular, fit(f.regular, pm.substr(pm.rfind("Router: ", 0) == 0 ? 8 : 0), 17, 540), 1286, 926, 17, open ? kAcc : kDim);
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
        const float sw = ui::text(l, f.regular, std::string(fake.bt ? "Torrent" : "Direct link") + "  \xC2\xB7  " + h.source, 150, y + 62, 15, kAccL);
        if (!h.cloud.empty())
        {   // a connected cloud account has it already: ready at once
            const std::string b = "Ready in " + h.cloud;
            const float bw = f.semibold.measure(b, 13) + 22;
            l.rounded_rect({150 + sw + 14, y + 47, bw, 22}, 11, kAcc);
            ui::text(l, f.semibold, b, 150 + sw + 14 + bw / 2, y + 63, 13, kAccDk, gfx::Align::center);
        }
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
        if (!h.cloud.empty())
        {
            l.rounded_rect({1296, 636, 508, 92}, 20, kAcc.with_alpha(0.12f));
            ui::text(l, f.semibold, "Ready at once in your " + h.cloud, 1320, 674, 19, kAcc);
            ui::text(l, f.regular, "No peers needed: it comes down at full speed", 1320, 704, 16, kSub);
        }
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
    const std::vector<Item> list = tab_items(tab_);
    const Item *cur = list.empty() || tab_ == 2 ? nullptr : &list[static_cast<std::size_t>(std::clamp(sel_[tab_], 0, static_cast<int>(list.size()) - 1))];
    const std::vector<Opt> rows = opt_rows(cur);
    int md, mt, cp; { std::lock_guard<std::mutex> lk(mx_); md = max_dl_; mt = max_tr_; cp = cap_; }
    const std::string capt = cp <= 0 ? std::string("no limit") : cp >= 1024 ? std::to_string(cp / 1024) + " MB/s" : std::to_string(cp) + " KB/s";
    float y = 190;
    bool all_head = false;
    if (cur) ui::text(l, f.semibold, cur->cloud ? "IN THE CLOUD" : cur->bt ? "THIS TORRENT" : "THIS DOWNLOAD", x0 + 36, 176, 15, kDim);
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const Opt o = rows[i];
        if (o == Opt::max_dl && !all_head) { all_head = true; y += 28; ui::text(l, f.semibold, "ALL DOWNLOADS", x0 + 36, y - 14, 15, kDim); }
        std::string lab, val; bool steps = false; Color lc = kWhite;
        switch (o)
        {
        case Opt::pause: lab = "Pause / resume"; val = "Triangle does it too"; break;
        case Opt::retry: lab = "Retry"; val = "after an error"; break;
        case Opt::files: lab = "Choose files"; val = cur && cur->await ? "waiting for you" : "and their priority"; break;
        case Opt::seq: lab = "Pieces in order"; val = cur && cur->seq ? "On" : "Off"; steps = true; break;
        case Opt::astorrent: lab = "Download it as a torrent instead"; val = "peers, not the cloud"; break;
        case Opt::remove: lab = "Remove from the list"; val = cur && cur->cloud ? "it stays in your cloud" : "the file stays"; break;
        case Opt::del: lab = "Delete with the file"; lc = kRed; break;
        case Opt::max_dl: lab = "Simultaneous downloads"; val = std::to_string(md) + " of 5"; steps = true; break;
        case Opt::max_tr: lab = "Active torrents at once"; val = std::to_string(mt) + " of 5"; steps = true; break;
        case Opt::cap: lab = "Total speed limit"; val = capt; steps = true; break;
        case Opt::restart: lab = "Restart the download service"; val = "if the web panel stops"; break;
        }
        const bool on = static_cast<int>(i) == opt_sel_;
        l.bordered_rect({x0 + 24, y, 612, 60}, 16, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, lab, x0 + 48, y + 38, 20, lc);
        ui::text(l, f.regular, steps && on ? "<  " + val + "  >" : val, x0 + 612, y + 38, 17, steps ? kAcc : kDim, gfx::Align::right);
        y += 70;
    }
    ui::text(l, f.regular, "1 = one at a time  \xC2\xB7  the default is 3", x0 + 36, 958, 15, kDim);
}
// a QR for any text (a service's sign-in page, the web panel's account page)
void TorrentDl::draw_qr_text(gfx::DrawList &l, const std::string &text, float x, float y, float size) const
{
    std::vector<std::uint8_t> m;
    const int n = psplay::qr_encode(text.c_str(), m);
    l.rounded_rect({x, y, size, size}, size * 0.06f, Color::rgb(0xecfdf5));
    if (n <= 0) return;
    const float pad = size * 0.07f, cell = (size - 2 * pad) / static_cast<float>(n);
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < n; ++c)
            if (m[static_cast<std::size_t>(r * n + c)]) l.rounded_rect({x + pad + c * cell, y + pad + r * cell, cell + 0.4f, cell + 0.4f}, cell * 0.25f, kAccDk);
}
void TorrentDl::draw_acct(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const AcctView &v = acv_;
    Acct a; std::string ip, pin;
    { std::lock_guard<std::mutex> lk(mx_); if (v.p < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(v.p)]; ip = ip_; pin = pin_; }
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020d09, 0.92f));
    l.shadow({250, 90, 1420, 880}, 30, 30, Color::rgb(0x000000, 0.5f));
    l.bordered_rect({250, 90, 1420, 880}, 32, Color::rgb(0x08221a, 0.98f), 2, kAcc.with_alpha(0.6f));
    const bool connected = a.state != "none" && a.state != "error" && a.login.empty();
    if (connected)
    {   // what the account is, and what can be done with it
        ui::text(l, f.title.font ? f.title : f.semibold, a.name, 310, 180, 48, kWhite);
        const long long now = static_cast<long long>(std::time(nullptr));
        std::string st = a.premium > now ? "Premium" : a.state == "expired" ? "Free account" : "Connected";
        if (a.premium > now) { char t[40]; const std::time_t tt = static_cast<std::time_t>(a.premium); std::strftime(t, sizeof t, " until %d %b %Y", std::gmtime(&tt)); st += t; st += "  \xC2\xB7  " + std::to_string((a.premium - now) / 86400) + " days left"; }
        const float cw = f.semibold.measure(st, 20) + 36;
        l.rounded_rect({310, 210, cw, 40}, 20, (a.state == "expired" ? Color::rgb(0xfcd34d) : kAcc).with_alpha(0.16f));
        ui::text(l, f.semibold, st, 328, 237, 20, a.state == "expired" ? Color::rgb(0xfcd34d) : kAcc);
        if (!a.user.empty()) ui::text(l, f.regular, "Signed in as " + a.user, 310 + cw + 20, 237, 20, kSub);
        const std::pair<std::string, std::string> rows[] = {
            {"Your files", "What is in your " + a.name + " cloud: download any of it"},
            {"Use it for downloads", a.on ? "On" : "Off"},
            {"Sign out", "Forget the key on this PS5"}};
        for (int i = 0; i < 3; ++i)
        {
            const float y = 300 + 96.0f * static_cast<float>(i); const bool on = i == v.sel;
            l.bordered_rect({310, y, 1300, 80}, 20, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
            ui::text(l, f.semibold, rows[i].first, 350, y + 50, 24, i == 2 ? kRed : kWhite);
            const bool sw = i == 1;
            ui::text(l, sw ? f.semibold : f.regular, sw && on ? "<  " + rows[i].second + "  >" : rows[i].second, 1570, y + 50, sw ? 22 : 19, sw ? (a.on ? kAcc : kDim) : kSub, gfx::Align::right);
        }
        l.rounded_rect({310, 620, 1300, 300}, 22, kAcc.with_alpha(0.06f));
        ui::text(l, f.semibold, "WHAT IT DOES HERE", 350, 664, 16, kAccL);
        const char *how[] = {"Torrents go to " , "Links to file hosters are unlocked by it first: full speed, no waiting.", "Search results it already has are marked: they are ready at once.", "Then the files come to the PS5 as direct links, several connections each."};
        ui::text(l, f.regular, std::string(how[0]) + a.name + " first: it downloads them on its servers, even with no seeds near you.", 350, 712, 20, kWhite);
        ui::text(l, f.regular, how[3], 350, 752, 20, kWhite);
        if (a.id != "tb" && a.id != "oc" && a.id != "pio") ui::text(l, f.regular, how[1], 350, 792, 20, kWhite);
        if (a.cache) ui::text(l, f.regular, how[2], 350, a.id != "tb" && a.id != "oc" && a.id != "pio" ? 832 : 792, 20, kWhite);
        ui::text(l, f.regular, "If it cannot take a torrent, the console's own torrent engine downloads it.", 350, 890, 18, kDim);
        return;
    }
    // signing in: the QR (the service's own page, or the web panel's account page), the code, and what is happening
    ui::text(l, f.title.font ? f.title : f.semibold, "CONNECT " + a.name, 310, 180, 44, kAccL);
    std::string code, vurl, qurl, keypage, err; long long left = 0;
    const auto lf = split(a.login, ' ');
    if (lf.size() >= 5 && lf[0] == "code") { code = lf[1]; vurl = lf[2]; qurl = lf[3]; left = std::atoll(lf[4].c_str()); }
    else if (lf.size() >= 3 && lf[0] == "key") { keypage = lf[1]; left = std::atoll(lf[2].c_str()); }
    if (code.empty() && keypage.empty() && !v.start.empty())
    {   // the answer to ACCLOGIN, before ACCTS shows the sign-in
        const auto sf = split(v.start, '\t');
        if (sf.size() >= 5 && sf[0] == "CODE") { code = sf[1]; vurl = sf[2]; qurl = sf[3]; left = std::atoll(sf[4].c_str()); }
        else if (sf.size() >= 2 && sf[0] == "KEY") keypage = sf[1];
        else if (sf.size() >= 2 && sf[0] == "ERR") err = sf[1];
    }
    if (err.empty() && a.login.empty() && !a.note.empty() && v.start.empty() && !v.asked) err = a.note;
    const float qx = 310, qy = 236, qs = 500;
    if (!code.empty())
    {
        draw_qr_text(l, qurl.empty() ? vurl : qurl, qx, qy, qs);
        const float X = 880;
        ui::text(l, f.semibold, "1", X, 280, 26, kAcc); ui::text(l, f.semibold, "Scan the code with your phone", X + 40, 280, 26, kWhite);
        ui::text(l, f.regular, "or open  " + vurl, X + 40, 316, 20, kSub);
        ui::text(l, f.semibold, "2", X, 386, 26, kAcc); ui::text(l, f.semibold, "Sign in to " + a.name + " and approve", X + 40, 386, 26, kWhite);
        ui::text(l, f.regular, "If it asks for a code, type this one:", X + 40, 422, 20, kSub);
        std::string sp; for (char c : code) { sp += c; sp += ' '; }
        l.rounded_rect({X + 40, 446, 620, 96}, 22, Color::rgb(0x000000, 0.3f));
        ui::text(l, f.semibold, sp, X + 350, 512, 48, kWhite, gfx::Align::center);
        ui::text(l, f.semibold, "3", X, 600, 26, kAcc); ui::text(l, f.semibold, "That is all: the PS5 connects by itself", X + 40, 600, 26, kWhite);
        // waiting, with a dot that moves
        const int dots = static_cast<int>(clock_ * 2.0f) % 4;
        l.rounded_rect({X + 40, 640, 620, 58}, 29, kAcc.with_alpha(0.12f));
        ui::text(l, f.semibold, "Waiting for your approval" + std::string(static_cast<std::size_t>(dots), '.'), X + 70, 677, 20, kAccL);
        if (left > 0) ui::text(l, f.regular, "code valid " + std::to_string(left / 60) + " min", X + 640, 677, 18, kSub, gfx::Align::right);
    }
    else if (!keypage.empty())
    {
        const std::string url = "http://" + (ip.empty() ? std::string("0.0.0.0") : ip) + ":7777/?pin=" + pin + "#acct=" + a.id;
        draw_qr_text(l, url, qx, qy, qs);
        const float X = 880;
        ui::text(l, f.semibold, "1", X, 280, 26, kAcc); ui::text(l, f.semibold, "Scan the code with your phone", X + 40, 280, 26, kWhite);
        ui::text(l, f.regular, "It opens this PS5's web panel, on " + a.name + "'s page", X + 40, 316, 20, kSub);
        ui::text(l, f.semibold, "2", X, 386, 26, kAcc); ui::text(l, f.semibold, "Copy your API key from " + a.name, X + 40, 386, 26, kWhite);
        ui::text(l, f.regular, fit(f.regular, keypage, 20, 620), X + 40, 422, 20, kAccL);
        ui::text(l, f.regular, "The panel has a button that opens that page", X + 40, 452, 20, kSub);
        ui::text(l, f.semibold, "3", X, 520, 26, kAcc); ui::text(l, f.semibold, "Paste it in the panel and press Connect", X + 40, 520, 26, kWhite);
        ui::text(l, f.regular, "The key goes to this PS5 only, and is checked with " + a.name, X + 40, 556, 20, kSub);
        const int dots = static_cast<int>(clock_ * 2.0f) % 4;
        l.rounded_rect({X + 40, 640, 620, 58}, 29, kAcc.with_alpha(0.12f));
        ui::text(l, f.semibold, "Waiting for the key" + std::string(static_cast<std::size_t>(dots), '.'), X + 70, 677, 20, kAccL);
        ui::text(l, f.regular, "PIN " + pin, X + 640, 677, 18, kSub, gfx::Align::right);
    }
    else
    {
        l.rounded_rect({qx, qy, qs, qs}, 30, kWhite.with_alpha(0.05f));
        ui::text(l, f.semibold, v.asked ? "Asking " + a.name + "..." : err.empty() ? "..." : "Not connected", qx + qs / 2, qy + qs / 2, 26, kSub, gfx::Align::center);
        if (!err.empty()) ui::text(l, f.regular, fit(f.regular, err, 20, 700), 880, 300, 20, kRed);
    }
    l.rounded_rect({310, 790, 1300, 130}, 22, kWhite.with_alpha(0.04f));
    ui::text(l, f.semibold, "WHY", 350, 832, 16, kDim);
    ui::text(l, f.regular, a.name + " downloads torrents on its own servers, then the PS5 gets each file as a direct link:", 350, 868, 19, kSub);
    ui::text(l, f.regular, "full speed with several connections, and no need for peers near you.", 350, 898, 19, kSub);
}
void TorrentDl::draw_cloud(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const CloudView &v = clv_;
    Acct a; std::string dir;
    { std::lock_guard<std::mutex> lk(mx_); if (v.p < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(v.p)]; dir = dir_dl_; }
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020d09, 0.92f));
    l.bordered_rect({200, 70, 1520, 900}, 32, Color::rgb(0x08221a, 0.98f), 2, kAcc.with_alpha(0.6f));
    Item cl; cl.cloud = true;
    l.rounded_rect({250, 108, 64, 64}, 18, kAcc.with_alpha(0.16f));
    glyph(l, cl, 282, 142, kAcc);
    ui::text(l, f.title.font ? f.title : f.semibold, a.name + "  \xC2\xB7  YOUR FILES", 340, 156, 38, kAccL);
    std::string crumb = "Your cloud";
    for (const auto &p : v.path) crumb += "   /   " + p.second;
    l.rounded_rect({250, 196, 1420, 52}, 16, Color::rgb(0x000000, 0.28f));
    ui::text(l, f.semibold, fit(f.semibold, crumb, 21, 1000, true), 276, 230, 21, kWhite);
    ui::text(l, f.regular, "to " + clip_tail(dir, 34), 1644, 230, 18, kSub, gfx::Align::right);
    if (v.asked && v.items.empty()) { ui::text(l, f.semibold, "Asking " + a.name + "...", 960, 520, 26, kSub, gfx::Align::center); return; }
    if (v.items.empty()) { ui::text(l, f.semibold, v.path.empty() ? "Nothing in your cloud yet" : "Empty", 960, 500, 26, kSub, gfx::Align::center); return; }
    const int n = static_cast<int>(v.items.size());
    const int kVis = 9;
    const int top = n <= kVis ? 0 : std::clamp(v.sel - kVis / 2, 0, n - kVis);
    for (int i = top; i < n && i < top + kVis; ++i)
    {
        const CItem &c = v.items[static_cast<std::size_t>(i)];
        const float y = 268 + 74.0f * static_cast<float>(i - top); const bool on = i == v.sel;
        l.bordered_rect({250, y, 1420, 66}, 16, kWhite.with_alpha(on ? 0.12f : 0.045f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        if (c.kind == 'd')
        {   // a torrent or a folder: it opens
            l.rounded_rect({272, y + 14, 38, 38}, 10, kAcc.with_alpha(0.16f));
            l.rounded_rect({281, y + 22, 12, 6}, 2, kAcc); l.rounded_rect({281, y + 26, 22, 17}, 4, kAcc);
            l.line(1636, y + 24, 1646, y + 33, 3, kDim); l.line(1646, y + 33, 1636, y + 42, 3, kDim);
        }
        else
        {
            l.rounded_rect({272, y + 14, 38, 38}, 10, kWhite.with_alpha(0.08f));
            l.line(291, y + 20, 291, y + 38, 3, kAccL); l.line(284, y + 31, 291, y + 38, 3, kAccL); l.line(298, y + 31, 291, y + 38, 3, kAccL); l.line(283, y + 44, 299, y + 44, 3, kAccL);
        }
        const float rw = c.kind == 'd' ? 1600 : 1640;
        float rx = rw;
        if (c.pct < 100 && c.kind == 'd')
        {   // still downloading in the cloud
            const std::string pc = std::to_string(c.pct) + "%";
            rx -= ui::text(l, f.semibold, pc, rx, y + 41, 18, kAcc, gfx::Align::right) + 16;
            l.rounded_rect({rx - 120, y + 30, 120, 8}, 4, kWhite.with_alpha(0.1f));
            l.rounded_rect({rx - 120, y + 30, std::max(8.0f, 120.0f * static_cast<float>(c.pct) / 100.0f), 8}, 4, kAcc);
            rx -= 140;
        }
        if (c.size > 0) rx -= ui::text(l, f.regular, human(c.size), rx, y + 41, 18, kSub, gfx::Align::right) + 24;
        ui::text(l, f.semibold, fit(f.semibold, c.name, 21, rx - 336), 330, y + 41, 21, kWhite);
    }
    if (top > 0) ui::text(l, f.regular, "\xE2\x96\xB2", 1670, 262, 16, kDim, gfx::Align::right);
    if (top + kVis < n) ui::text(l, f.regular, "\xE2\x96\xBC", 1670, 958, 16, kDim, gfx::Align::right);
}
void TorrentDl::draw_files(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const FileView &v = fv_;
    Item cur;
    { std::lock_guard<std::mutex> lk(mx_); for (const auto &it : items_) if (it.bt && it.id == "t" + std::to_string(v.slot)) cur = it; }
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020d09, 0.92f));
    l.bordered_rect({200, 70, 1520, 900}, 32, Color::rgb(0x08221a, 0.98f), 2, kAcc.with_alpha(0.6f));
    ui::text(l, f.title.font ? f.title : f.semibold, "CHOOSE FILES", 250, 150, 40, kAccL);
    ui::text(l, f.regular, fit(f.regular, v.name, 21, 900), 250, 190, 21, kSub);
    // the pieces' order, and what is chosen
    long long chosen = 0; int nchosen = 0;
    for (const auto &r : v.rows) if (r.wanted) { chosen += r.size; ++nchosen; }
    const std::string ord = cur.seq ? "Pieces in order" : "Rarest pieces first";
    const float ow = f.semibold.measure(ord, 17) + 30;
    l.rounded_rect({1670 - ow, 120, ow, 36}, 18, cur.seq ? kAcc.with_alpha(0.16f) : kWhite.with_alpha(0.07f));
    ui::text(l, f.semibold, ord, 1670 - ow / 2, 144, 17, cur.seq ? kAcc : kSub, gfx::Align::center);
    ui::text(l, f.semibold, std::to_string(nchosen) + " of " + std::to_string(v.rows.size()) + " files  \xC2\xB7  " + human(chosen), 1670, 190, 20, kWhite, gfx::Align::right);
    if (cur.await)
    {
        l.rounded_rect({250, 214, 1420, 50}, 16, Color::rgb(0xfcd34d, 0.12f));
        ui::text(l, f.semibold, "Nothing comes down until you start it: choose the files, then Triangle", 276, 247, 19, Color::rgb(0xfcd34d));
    }
    const float top0 = cur.await ? 280 : 228;
    if (v.rows.empty()) { ui::text(l, f.semibold, v.asked ? "Reading the torrent's files..." : "The torrent does not know its files yet", 960, 520, 24, kSub, gfx::Align::center); return; }
    const int n = static_cast<int>(v.rows.size());
    const int kVis = cur.await ? 9 : 10;
    const int top = n <= kVis ? 0 : std::clamp(v.sel - kVis / 2, 0, n - kVis);
    static const char *kPri[] = {"Skip", "Low", "Normal", "High"};
    for (int i = top; i < n && i < top + kVis; ++i)
    {
        const FileRow &r = v.rows[static_cast<std::size_t>(i)];
        const float y = top0 + 68.0f * static_cast<float>(i - top); const bool on = i == v.sel;
        l.bordered_rect({250, y, 1420, 60}, 16, kWhite.with_alpha(on ? 0.12f : 0.045f), on ? 3.0f : 0.0f, on ? Color::rgb(0xecfdf5) : kWhite.with_alpha(0.0f));
        if (r.wanted) { l.rounded_rect({274, y + 17, 26, 26}, 7, kAcc); l.line(280, y + 30, 286, y + 36, 3.5f, kAccDk); l.line(286, y + 36, 295, y + 23, 3.5f, kAccDk); }
        else l.bordered_rect({274, y + 17, 26, 26}, 7, kWhite.with_alpha(0.0f), 2, kDim);
        const int m = !r.wanted ? 0 : r.prio < 0 ? 1 : r.prio > 0 ? 3 : 2;
        const Color pc = m == 3 ? Color::rgb(0xfcd34d) : m == 2 ? kAcc : m == 1 ? kSub : kDim;
        const std::string pl = on ? std::string("<  ") + kPri[m] + "  >" : kPri[m];
        const float pw = std::max(110.0f, f.semibold.measure(pl, 16) + 28);
        l.rounded_rect({1646 - pw, y + 14, pw, 32}, 16, pc.with_alpha(0.14f));
        ui::text(l, f.semibold, pl, 1646 - pw / 2, y + 36, 16, pc, gfx::Align::center);
        float rx = 1646 - pw - 24;
        if (r.wanted && r.pct > 0)
        {
            rx -= ui::text(l, f.semibold, std::to_string(std::clamp(r.pct, 0, 100)) + "%", rx, y + 37, 17, kWhite, gfx::Align::right) + 20;
        }
        rx -= ui::text(l, f.regular, human(r.size), rx, y + 37, 18, kSub, gfx::Align::right) + 24;
        ui::text(l, f.regular, fit(f.regular, r.name, 20, rx - 326, true), 322, y + 38, 20, r.wanted ? kWhite : kDim);
    }
    if (top > 0) ui::text(l, f.regular, "\xE2\x96\xB2", 1670, top0 - 6, 16, kDim, gfx::Align::right);
    if (top + kVis < n) ui::text(l, f.regular, "\xE2\x96\xBC  " + std::to_string(n - top - kVis) + " more", 1670, 958, 16, kDim, gfx::Align::right);
}
// the panel beside the list for a torrent the cloud is downloading: how far it is there, and the way it comes down
void TorrentDl::draw_cloud_panel(gfx::DrawList &l, const Item &it) const
{
    const ui::Fonts &f = context_.fonts;
    const float X = 820, Y = 150, W = 1020, H = 810;
    l.bordered_rect({X, Y, W, H}, 30, kWhite.with_alpha(0.06f), 2, kAcc.with_alpha(0.25f));
    const bool sent = it.phase == 3 || it.phase == 4;
    const Color col = it.phase == 5 ? kRed : sent ? kLime : it.phase == 1 ? kAcc : kDim;
    const int pct = it.phase >= 2 && it.phase <= 4 ? 100 : std::clamp(it.progress, 0, 100);
    progress_ring(l, X + 98, Y + 92, 56, 12, static_cast<float>(pct) / 100.0f, col);
    ui::text(l, f.semibold, std::to_string(pct) + "%", X + 98, Y + 102, pct >= 100 ? 24 : 28, kWhite, gfx::Align::center);
    const std::string word = state_word(it);
    const float cw = f.semibold.measure(word, 16) + 30;
    l.rounded_rect({X + W - 40 - cw, Y + 74, cw, 32}, 16, col.with_alpha(0.16f));
    ui::text(l, f.semibold, word, X + W - 40 - cw / 2, Y + 96, 16, col, gfx::Align::center);
    ui::text(l, f.semibold, fit(f.semibold, it.label, 30, W - 220 - cw - 40), X + 178, Y + 88, 30, kWhite);
    std::string sub = "Torrent  \xC2\xB7  in your " + it.prov + " cloud";
    if (it.total > 0) sub += "  \xC2\xB7  " + human(it.total);
    ui::text(l, f.regular, fit(f.regular, sub, 18, W - 220), X + 178, Y + 122, 18, kAccL);
    // the numbers
    const float sy = Y + 180;
    l.rounded_rect({X + 42, sy, W - 84, 114}, 20, Color::rgb(0x000000, 0.18f));
    int conns; { std::lock_guard<std::mutex> lk(mx_); conns = conns_; }
    const std::string sp = speed(it.phase == 1 ? it.kbps : 0.0f);
    const std::pair<std::string, std::string> st[] = {
        {"IN THE CLOUD", std::to_string(pct) + " %"}, {"CLOUD SPEED", it.phase == 1 && it.kbps > 0 ? sp : "-"},
        {"SIZE", it.total > 0 ? human(it.total) : "-"}, {"TO THE PS5", std::to_string(conns) + " conn."}};
    const float colw = (W - 84 - 52) / 4.0f;
    float cx = X + 68;
    for (const auto &s : st)
    {
        ui::text(l, f.semibold, s.first, cx, sy + 36, 13, kDim);
        const auto c = s.second.find(' ');
        const float vw = ui::text(l, f.semibold, s.second.substr(0, c), cx, sy + 76, 30, kWhite);
        if (c != std::string::npos) ui::text(l, f.regular, s.second.substr(c + 1), cx + vw + 7, sy + 76, 17, kSub);
        cx += colw;
    }
    // the way it comes down: the cloud downloads it, then direct links, then the PS5 (the step it is at, lit)
    const float py = sy + 170;
    ui::text(l, f.semibold, "HOW IT COMES DOWN", X + 42, py, 15, kDim);
    const char *steps[] = {it.prov.c_str(), "Direct links", "This PS5"};
    const char *what[] = {"downloads it on its servers", "one for each file", "several connections each"};
    const int at = it.phase <= 1 ? 0 : it.phase == 2 ? 1 : 2;
    const float bw = 270, gap = (W - 84 - 3 * bw) / 2.0f;
    for (int i = 0; i < 3; ++i)
    {
        const float bx = X + 42 + static_cast<float>(i) * (bw + gap), by = py + 24;
        const bool lit = i == at && it.phase != 5, done = i < at;
        l.bordered_rect({bx, by, bw, 150}, 22, lit ? kAcc.with_alpha(0.16f) : kWhite.with_alpha(0.05f), lit ? 2.5f : 0.0f, kAcc.with_alpha(lit ? 0.8f : 0.0f));
        Item g; g.cloud = i == 0; g.bt = false;
        if (i == 0) glyph(l, g, bx + 46, by + 50, lit || done ? kAcc : kDim);
        else if (i == 1) { l.line(bx + 30, by + 50, bx + 62, by + 50, 5, lit || done ? kAcc : kDim); l.line(bx + 50, by + 38, bx + 62, by + 50, 5, lit || done ? kAcc : kDim); l.line(bx + 50, by + 62, bx + 62, by + 50, 5, lit || done ? kAcc : kDim); }
        else glyph(l, g, bx + 46, by + 50, lit || done ? kAcc : kDim);
        if (done) { l.circle(bx + bw - 34, by + 34, 14, kAcc); l.line(bx + bw - 41, by + 34, bx + bw - 36, by + 39, 3, kAccDk); l.line(bx + bw - 36, by + 39, bx + bw - 27, by + 29, 3, kAccDk); }
        ui::text(l, f.semibold, fit(f.semibold, steps[i], 22, bw - 40), bx + 24, by + 104, 22, kWhite);
        ui::text(l, f.regular, what[i], bx + 24, by + 132, 16, kSub);
        if (i < 2) { const float ax = bx + bw + 10, ay = by + 75; l.line(ax, ay, ax + gap - 20, ay, 3, kWhite.with_alpha(0.25f)); l.line(ax + gap - 30, ay - 8, ax + gap - 20, ay, 3, kWhite.with_alpha(0.25f)); l.line(ax + gap - 30, ay + 8, ax + gap - 20, ay, 3, kWhite.with_alpha(0.25f)); }
    }
    float y = py + 220;
    std::vector<std::pair<std::string, std::string>> rows;
    rows.push_back({"Saved to", it.dest + "/" + it.label});
    if (!it.err.empty()) rows.push_back({it.phase == 5 ? "Error" : "Status", it.err});
    else if (it.phase <= 1) rows.push_back({"If it gets stuck", "At 0% for 15 minutes, the console's own torrent engine takes it over"});
    for (const auto &r : rows)
    {
        ui::text(l, f.regular, r.first, X + 42, y, 17, kDim);
        ui::text(l, f.semibold, fit(f.semibold, r.second, 21, W - 84, r.first == "Saved to"), X + 42, y + 31, 21, r.first == "Error" ? kRed : kWhite);
        y += 78;
    }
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
    else
    {
        header(l);
        if (tab_ == 2) draw_settings(l); else draw_queue(l);
        if (pick_.open) {} // the picker has hints of its own
        else if (acv_.open || clv_.open || fv_.open) {}
        else if (tab_ == 2)
        {
            const std::vector<SetRow> rows = set_rows();
            const SetRow *r = rows.empty() ? nullptr : &rows[static_cast<std::size_t>(std::clamp(set_sel_, 0, static_cast<int>(rows.size()) - 1))];
            if (r && r->kind == SetRow::folder) hints(l, {{"x", "Change the folder"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}, {"o", "Back"}});
            else if (r && r->kind == SetRow::acct) hints(l, {{"x", r->value == "Not connected" || r->value == "Sign in again" ? "Connect with a QR" : "Manage"}, {"\xE2\x86\x90 \xE2\x86\x92", "Use it on / off"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}});
            else if (r && r->kind == SetRow::src) hints(l, {{"\xE2\x86\x90 \xE2\x86\x92", "On / off"}, {"OPTIONS", "Remove source"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}});
            else hints(l, {{"\xE2\x86\x90 \xE2\x86\x92", "Change / on-off"}, {"L2 / R2", "Page"}, {"L1 / R1", "Tabs"}, {"sq", "Search"}});
        }
        else
        {
            const std::vector<Item> list = tab_items(tab_);
            const bool cl = !list.empty() && list[static_cast<std::size_t>(std::clamp(sel_[tab_], 0, static_cast<int>(list.size()) - 1))].cloud;
            if (cl) hints(l, {{"x", "Actions"}, {"sq", "Search"}, {"OPTIONS", "Options"}, {"L1 / R1", "Tabs"}, {"TOUCHPAD", "Phone panel"}});
            else hints(l, {{"tri", "Pause / resume"}, {"x", "Actions"}, {"sq", "Search"}, {"OPTIONS", "Options"}, {"L1 / R1", "Tabs"}, {"TOUCHPAD", "Phone panel"}});
        }
    }
    if (opt_open_) draw_options(l);
    if (acv_.open)
    {
        draw_acct(l);
        Acct a; { std::lock_guard<std::mutex> lk(mx_); if (acv_.p < static_cast<int>(accts_.size())) a = accts_[static_cast<std::size_t>(acv_.p)]; }
        if (a.state != "none" && a.state != "error" && a.login.empty()) hints(l, {{"x", "Choose"}, {"\xE2\x86\x90 \xE2\x86\x92", "On / off"}, {"o", "Close"}});
        else if (a.kind == "code") hints(l, {{"tri", "New code"}, {"o", "Cancel"}});
        else hints(l, {{"o", "Cancel"}});
    }
    if (clv_.open)
    {
        draw_cloud(l);
        const bool file = !clv_.items.empty() && clv_.items[static_cast<std::size_t>(std::clamp(clv_.sel, 0, static_cast<int>(clv_.items.size()) - 1))].kind == 'f';
        hints(l, {{"x", file ? "Download this file" : "Open"}, {"sq", file ? "Download all of it" : "Download all of it"}, {"o", clv_.path.empty() ? "Close" : "Back"}});
    }
    if (fv_.open)
    {
        draw_files(l);
        bool aw = false; { std::lock_guard<std::mutex> lk(mx_); for (const auto &it : items_) if (it.bt && it.id == "t" + std::to_string(fv_.slot)) aw = it.await; }
        if (aw) hints(l, {{"tri", "Start"}, {"x", "In / out"}, {"\xE2\x86\x90 \xE2\x86\x92", "Priority"}, {"sq", "All / none"}, {"OPTIONS", "Pieces in order"}, {"o", "Later"}});
        else hints(l, {{"x", "In / out"}, {"\xE2\x86\x90 \xE2\x86\x92", "Priority"}, {"sq", "All / none"}, {"OPTIONS", "Pieces in order"}, {"o", "Close"}});
    }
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
