// PS Play b101: the Spotify tile on Spot5's engine (the logic of Spot5's app/controller.cpp, without its screens).
// One engine thread owns the session and the pairing; the tile's pages read snapshots and queue commands.
// First time: Spotify on the phone -> devices -> "PS Play" (the pairing helper goes to the ELF loader, port 9021);
// then the saved login (app::paths::kCredentials) connects by itself. Playing needs Spotify Premium (cspot).
#include "psplay_spotify.hpp"
#include "app/config.hpp"
#include "audio/player.hpp"
#include "platform/ps5/system.hpp"
#include "screens/model.hpp"
#include "service/browser.hpp"
#include "service/pairing.hpp"
#include "service/session.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

// civetweb's "run as user" option (set_uid_option, never used on the PS5) calls setgid, which the PS5's libkernel does
// not have: the link stopped on it (b101). A stand-in that refuses, as setgid would without the privilege.
extern "C" int setgid(unsigned int) { return -1; }

extern const unsigned char spot5_mdns_helper[];
extern const unsigned int spot5_mdns_helper_len;
extern const unsigned char spot5_x509_bundle[];
extern const unsigned int spot5_x509_bundle_len;

namespace psplay_spotify
{
namespace
{
const char *const kDevice = "PS Play";
std::string tr(const char *s) { return sp_tr() ? std::string(sp_tr()(s)) : std::string(s); }
struct Page { bool done = false; std::string error, title, image; std::vector<std::string> tracks; std::vector<screens::TrackRow> rows; };
struct State
{
    std::mutex mx;
    std::condition_variable cv;
    std::string stage = "idle";   // idle, pairing, connecting, ready, error
    std::string note, user;
    NowPlaying np;
    std::shared_ptr<const screens::HomePage> home;
    std::shared_ptr<const screens::Library> lib;
    std::map<std::string, Page> pages;
    std::deque<std::string> cmds;
    int pending = 0;              // commands queued or running
    bool started = false;
};
State &st() { static State s; return s; }

void put_file(const std::string &path, const unsigned char *d, unsigned n)
{
    struct stat sb{};
    if (::stat(path.c_str(), &sb) == 0 && sb.st_size == static_cast<off_t>(n)) return;
    if (FILE *f = std::fopen(path.c_str(), "wb")) { std::fwrite(d, 1, n, f); std::fclose(f); }
}
void stage(const char *sg, const std::string &note = std::string())
{
    State &s = st();
    { std::lock_guard<std::mutex> lk(s.mx); s.stage = sg; s.note = note; }
    s.cv.notify_all();
    hui::sys::log("spotify: %s %s", sg, note.c_str());
}
void done_cmd() { State &s = st(); { std::lock_guard<std::mutex> lk(s.mx); if (s.pending > 0) --s.pending; } s.cv.notify_all(); }

void engine()
{
    ::mkdir("/data/ps_play", 0777);
    ::mkdir(app::paths::kDataDir, 0777);
    put_file(std::string(app::paths::kDataDir) + "/mdns-helper.elf", spot5_mdns_helper, spot5_mdns_helper_len);
    put_file(app::paths::kCertBundle, spot5_x509_bundle, spot5_x509_bundle_len);
    app::Config config;
    { std::string e; app::load_config(config, e); }   // optional file
    screens::Settings settings;
    settings.device_name = kDevice;
    State &s = st();
    std::unique_ptr<service::Session> session;
    std::unique_ptr<service::Pairing> pairing;
    std::vector<std::string> rest;
    std::string opening, describing;
    int play_from = 0;
    auto start_session = [&](std::shared_ptr<cspot::LoginBlob> login, bool hold) {
        stage("connecting");
        std::string e;
        for (int t = 0; t < 3 && !session; ++t)   // the console's network is often not ready at the first try
        {
            session = service::Session::start(config, settings, "UTC", login, e, [](auto) {});
            if (!session) std::this_thread::sleep_for(std::chrono::seconds(2));
        }
        if (!session) { stage("error", e); return; }
        if (hold) session->hold_play(true);   // after pairing the music arrives paused (Spot5)
        { std::lock_guard<std::mutex> lk(s.mx); s.user = session->username(); }
        stage("ready");
    };
    for (;;)
    {
        std::string cmd;
        { std::lock_guard<std::mutex> lk(s.mx); if (!s.cmds.empty()) { cmd = s.cmds.front(); s.cmds.pop_front(); } }
        if (cmd == "logout")
        {
            session.reset(); pairing.reset(); rest.clear();
            ::unlink(app::paths::kCredentials.c_str());
            { std::lock_guard<std::mutex> lk(s.mx); s.home.reset(); s.lib.reset(); s.pages.clear(); s.np = NowPlaying(); s.user.clear(); }
            stage("idle"); done_cmd(); continue;
        }
        if (cmd == "retry") { pairing.reset(); stage("idle"); done_cmd(); continue; }
        if (!session)
        {
            if (!cmd.empty()) done_cmd();   // nothing to play with yet
            if (!pairing)
            {
                std::string cur;
                { std::lock_guard<std::mutex> lk(s.mx); cur = s.stage; }
                if (cur == "error") { std::this_thread::sleep_for(std::chrono::milliseconds(300)); continue; }   // until "retry"
                if (auto login = service::Session::saved_login(kDevice)) { start_session(login, false); continue; }
                std::string e;
                pairing = service::Pairing::start(kDevice, e);
                if (!pairing) { stage("error", e); continue; }
                stage("pairing");
                continue;
            }
            std::string e;
            if (auto login = pairing->take_login(e)) { pairing.reset(); start_session(login, true); continue; }
            if (!e.empty()) { pairing.reset(); stage("error", e); continue; }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        if (!cmd.empty())
        {
            auto &br = session->browser();
            if (cmd == "home") br.refresh(false);
            else if (cmd == "lib") br.refresh_library();
            else if (cmd.rfind("open:", 0) == 0) { opening = cmd.substr(5); br.open(opening); }
            else if (cmd.rfind("play:", 0) == 0)
            {   // play:<uri>|<index>|<shuffle>
                std::string a = cmd.substr(5);
                screens::PlayRequest r;
                const std::size_t p1 = a.find('|'), p2 = p1 == std::string::npos ? p1 : a.find('|', p1 + 1);
                r.uri = a.substr(0, p1);
                play_from = p1 == std::string::npos ? 0 : std::atoi(a.c_str() + p1 + 1);
                r.index = play_from;
                r.shuffle = p2 != std::string::npos && a.compare(p2 + 1, 1, "1") == 0;
                br.resolve(r);
            }
            else if (cmd == "toggle") session->set_paused(!session->now_playing().paused);
            else if (cmd == "next") session->next();
            else if (cmd == "prev") session->previous();
            done_cmd();
        }
        session->pump();   // waits up to 200 ms for a packet
        auto &br = session->browser();
        if (auto pg = br.take_page()) { std::lock_guard<std::mutex> lk(s.mx); s.home = pg; s.cv.notify_all(); }
        if (auto lb = br.take_library()) { std::lock_guard<std::mutex> lk(s.mx); s.lib = lb; s.cv.notify_all(); }
        if (auto op = br.take_opened())
        {
            std::vector<std::string> first(op->tracks.begin(), op->tracks.begin() + std::min<std::size_t>(op->tracks.size(), 60));
            {
                std::lock_guard<std::mutex> lk(s.mx);
                Page &p = s.pages[opening];
                p.tracks = op->tracks; p.error = op->error;
                if (op->card) { p.title = op->card->title; p.image = op->card->image; }
                if (first.empty()) p.done = true;
            }
            if (!first.empty()) { describing = opening; br.describe(first); }
            s.cv.notify_all();
        }
        {
            auto rows = br.take_described();
            if (!rows.empty() && !describing.empty())
            {
                { std::lock_guard<std::mutex> lk(s.mx); Page &p = s.pages[describing]; p.rows = std::move(rows); p.done = true; }
                describing.clear();
                s.cv.notify_all();
            }
        }
        if (auto rs = br.take_resolved())
        {
            if (!rs->tracks.empty()) { rest.clear(); session->play(*rs, rest, static_cast<std::size_t>(std::max(0, play_from))); }
            else hui::sys::log("spotify: nothing to play: %s", rs->error.c_str());
        }
        if (!rest.empty() && session->tracks_remaining() < 3)
        {
            const std::size_t n = std::min<std::size_t>(rest.size(), 50);
            session->append(std::vector<std::string>(rest.begin(), rest.begin() + static_cast<long>(n)));
            rest.erase(rest.begin(), rest.begin() + static_cast<long>(n));
        }
        { NowPlaying np = session->now_playing(); std::lock_guard<std::mutex> lk(s.mx); s.np = np; }
        if (!session->connected())
        {   // the link dropped: the saved login connects again
            session.reset();
            stage("connecting", "reconnecting");
        }
    }
}
void ensure_started()
{
    State &s = st();
    std::lock_guard<std::mutex> lk(s.mx);
    if (s.started) return;
    s.started = true;
    std::thread(engine).detach();
}
bool queue_and_wait(const std::string &cmd, int ms)
{
    State &s = st();
    std::unique_lock<std::mutex> lk(s.mx);
    s.cmds.push_back(cmd);
    ++s.pending;
    return s.cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return s.pending == 0; });
}
SpItem info(const std::string &title, const std::string &sub = std::string(), const std::string &image = std::string())
{
    SpItem it; it.title = title; it.sub = sub; it.image = image; it.folder = true;   // folder + no id = an information row
    return it;
}
SpItem action(const std::string &id, const std::string &title, const std::string &sub = std::string(), const std::string &image = std::string())
{
    SpItem it; it.id = id; it.title = title; it.sub = sub; it.image = image; it.type = "Action";
    return it;
}
SpItem folder(const std::string &id, const std::string &title, const std::string &sub = std::string(), const std::string &image = std::string(), const std::string &section = std::string())
{
    SpItem it; it.id = id; it.title = title; it.sub = sub; it.image = image; it.folder = true; it.section = section;
    return it;
}
std::string card_node(const screens::Card &c) { return "sp:page:" + c.uri; }
} // namespace

bool list(const std::string &node, std::vector<SpItem> &out, std::string &err)
{
    ensure_started();
    State &s = st();
    std::unique_lock<std::mutex> lk(s.mx);
    s.cv.wait_for(lk, std::chrono::milliseconds(1500), [&] { return s.pending == 0 && s.stage != "idle"; });
    const std::string sg = s.stage;
    if (sg != "ready")
    {
        if (sg == "pairing")
        {
            out.push_back(info(tr("Open Spotify on your phone (same Wi-Fi as the PS5)")));
            out.push_back(info(tr("Tap the devices icon and choose \"PS Play\""), tr("Spotify Premium is needed to play")));
            out.push_back(info(tr("Waiting for the phone...")));
        }
        else if (sg == "error")
        {
            out.push_back(info(tr("Could not start Spotify"), s.note));
            out.push_back(action("sp:act:retry", tr("Try again"), tr("The pairing needs the ELF loader (port 9021)")));
        }
        else out.push_back(info(tr("Connecting to Spotify..."), s.note));
        err.clear();
        return true;
    }
    if (node.empty())
    {
        const NowPlaying np = s.np;
        if (!np.title.empty()) out.push_back(info(np.title, np.artist + (np.album.empty() ? std::string() : "  \xC2\xB7  " + np.album), np.image_url));
        else out.push_back(info(tr("Nothing playing: choose something here or from your phone")));
        out.push_back(action("sp:act:toggle", np.paused ? tr("Play") : tr("Pause")));
        out.push_back(action("sp:act:next", tr("Next track")));
        out.push_back(action("sp:act:prev", tr("Previous track")));
        out.push_back(folder("sp:home", tr("Home")));
        out.push_back(folder("sp:lib", tr("Your Library")));
        out.push_back(action("sp:act:logout", tr("Sign out of Spotify"), std::string(tr("Signed in as ")) + s.user));
        return true;
    }
    if (node == "sp:home" || node == "sp:lib")
    {
        const bool home = node == "sp:home";
        if (home ? !s.home : !s.lib)
        {
            s.cmds.push_back(home ? "home" : "lib");
            ++s.pending;
            s.cv.wait_for(lk, std::chrono::seconds(15), [&] { return home ? s.home != nullptr : s.lib != nullptr; });
        }
        if (home && s.home)
            for (const auto &sh : s.home->shelves)
                for (const auto &c : sh.cards) out.push_back(folder(card_node(c), c.title, c.subtitle, c.image, sh.title));
        if (!home && s.lib)
            for (const auto &li : s.lib->items)
            {
                const char *k = li.kind == screens::LibraryItem::Kind::album ? "Album" : li.kind == screens::LibraryItem::Kind::artist ? "Artist" : "Playlist";
                out.push_back(folder(card_node(li.card), li.card.title, tr(k) + (li.creator.empty() ? std::string() : "  \xC2\xB7  " + li.creator), li.card.image));
            }
        if (out.empty()) out.push_back(info(tr("Loading...")));
        return true;
    }
    if (node.rfind("sp:page:", 0) == 0)
    {
        const std::string uri = node.substr(8);
        if (!s.pages[uri].done)
        {
            s.cmds.push_back("open:" + uri);
            ++s.pending;
            s.cv.wait_for(lk, std::chrono::seconds(15), [&] { return s.pages[uri].done; });
        }
        const Page p = s.pages[uri];
        if (!p.error.empty() && p.tracks.empty()) { out.push_back(info(p.error)); return true; }
        out.push_back(action("sp:act:play:" + uri, tr("Play all"), p.title, p.image));
        out.push_back(action("sp:act:shuffle:" + uri, tr("Shuffle")));
        for (std::size_t i = 0; i < p.rows.size(); ++i)
        {
            const auto &r = p.rows[i];
            out.push_back(action("sp:act:playat:" + uri + "|" + std::to_string(i), r.title, r.artists, r.image));
        }
        if (p.rows.empty() && !p.done) out.push_back(info(tr("Loading...")));
        return true;
    }
    err = "unknown page";
    return false;
}

bool act(const std::string &id, std::string &err)
{
    ensure_started();
    if (id.rfind("sp:act:", 0) != 0) { err = "not a command"; return false; }
    const std::string a = id.substr(7);
    std::string cmd;
    if (a == "toggle" || a == "next" || a == "prev" || a == "logout" || a == "retry") cmd = a;
    else if (a.rfind("play:", 0) == 0) cmd = "play:" + a.substr(5) + "|0|0";
    else if (a.rfind("shuffle:", 0) == 0) cmd = "play:" + a.substr(8) + "|0|1";
    else if (a.rfind("playat:", 0) == 0) cmd = "play:" + a.substr(7) + "|0";   // <uri>|<index>|0
    else { err = "unknown command"; return false; }
    queue_and_wait(cmd, 2500);
    return true;
}
} // namespace psplay_spotify
