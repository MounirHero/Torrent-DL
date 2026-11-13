// PS Play v1.005 b43 - Android Link, phase 1: the phone's apps from PS Play through Android's wireless debugging
// (Android 11+), no app on the phone. The ADB work is done by the ppadb payload (tools/ppadb: its own Mbed TLS 3.6 for
// TLS 1.3); this module starts it through elfldr (:9021) and talks to it on 127.0.0.1:2140 (one command per connection,
// the answer ends with "\n.END\n"). Screens = a service of the generic grid (kind "android"), full-screen sign-in pages.
// Phase 2 (next): the apps on the TV through scrcpy-server (tools/ppadb/scrcpy-server-v5.0.1).
#pragma once
#include <dirent.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

extern "C" const unsigned char g_ppadb_elf[];
extern "C" const unsigned long g_ppadb_elf_size;

namespace psplay
{
namespace ms
{
namespace alink
{
inline const char *kSaved = "/data/ps_play/config/android_link.txt";   // "ip port" of the last connection

inline int dial(int port, int timeout_s)
{
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    timeval tv{timeout_s, 0};
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) { ::close(s); return -1; }
    return s;
}
// one command to ppadb; false when it is not running / did not answer
inline bool cmd(const std::string &c, std::string &out, int timeout_s = 30)
{
    out.clear();
    const int s = dial(2140, timeout_s);
    if (s < 0) return false;
    const std::string line = c + "\n";
    if (::send(s, line.data(), line.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(line.size())) { ::close(s); return false; }
    char buf[8192];
    for (;;)
    {
        const ssize_t r = ::recv(s, buf, sizeof buf, 0);
        if (r <= 0) break;
        out.append(buf, static_cast<std::size_t>(r));
        if (out.size() >= 6 && out.compare(out.size() - 6, 6, "\n.END\n") == 0) { out.resize(out.size() - 6); break; }
        if (out.size() > (8u << 20)) break;
    }
    ::close(s);
    return !out.empty();
}
// ppadb running? if not, it is sent to elfldr and waited for (a few seconds; the key is made on its first run)
// b48: the version a ppadb answers PING with ("OK ppadb <n> ..."); 1 = the copies before build 48
inline int ppadb_version(const std::string &o) { return o.rfind("OK ppadb ", 0) == 0 ? std::atoi(o.c_str() + 9) : 0; }
constexpr int kPpadbVersion = 48;
// b48: an OLDER ppadb is still running (it outlives PS Play: the log showed build 48 talking to the morning's copy, one
// command at a time, "server not copied: ERR send" and PINGs that time out): it is told QUIT and the new one is sent
inline bool ppadb_retire(std::string &why)
{
    std::string o;
    cmd("QUIT", o, 25);   // an old copy busy with a long command answers when that one ends
    for (int i = 0; i < 40; ++i)   // until the port is free (10 s)
    {
        const int s = dial(2140, 1);
        if (s < 0) { PPL_I("alink", "old ppadb stopped (%s)", why.c_str()); return true; }
        ::close(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    PPL_W("alink", "old ppadb did not stop (%s): kept", why.c_str());
    return false;
}
inline bool ensure(std::string &err)
{
    std::string o;
    bool retire = false;
    if (cmd("PING", o, 3) && o.rfind("OK", 0) == 0)
    {
        if (ppadb_version(o) >= kPpadbVersion) return true;
        std::string why = "version " + std::to_string(ppadb_version(o));
        retire = ppadb_retire(why);
        if (!retire) return true;   // better the old one than none
    }
    else
    {   // b47: listening but slow to answer = it IS running (busy with a long command): never send a second copy (it could
        // not bind the port, quit, and the wait below ended in "the helper did not start")
        const int s = dial(2140, 1);
        if (s >= 0)
        {
            ::close(s);
            if (cmd("PING", o, 20) && o.rfind("OK", 0) == 0 && ppadb_version(o) >= kPpadbVersion) return true;
            // b48: no answer in 20 s, or an old version: an old single-threaded copy - retire it and send ours
            std::string why = o.empty() ? std::string("no PING answer") : "version " + std::to_string(ppadb_version(o));
            if (!ppadb_retire(why)) { PPL_W("alink", "ppadb listens but does not answer - used anyway"); return true; }
        }
    }
    const int s = dial(9021, 5);
    if (s < 0) { err = L("The ELF loader (port 9021) is not running: Android Link cannot start its helper"); return false; }
    std::size_t off = 0;
    while (off < g_ppadb_elf_size)
    {
        const ssize_t w = ::send(s, g_ppadb_elf + off, g_ppadb_elf_size - off, MSG_NOSIGNAL);
        if (w <= 0) break;
        off += static_cast<std::size_t>(w);
    }
    ::close(s);
    PPL_I("alink", "ppadb sent to elfldr (%zu/%lu bytes)", off, g_ppadb_elf_size);
    for (int i = 0; i < 60; ++i)   // b47: 15 s (its key is made on the first run)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (cmd("PING", o, 2) && o.rfind("OK", 0) == 0) return true;
    }
    err = L("The Android Link helper did not start (see ppadb.log)");
    return false;
}
inline bool connected()
{
    std::string o;
    return cmd("PING", o, 3) && o.find("connected") != std::string::npos;
}
inline std::string answer_err(const std::string &o) { return o.rfind("ERR ", 0) == 0 ? o.substr(4) : o.empty() ? std::string(L("no answer")) : o; }
inline bool ends_with(const std::string &s, const char *suf) { const std::size_t n = std::strlen(suf); return s.size() >= n && std::equal(s.end() - n, s.end(), suf, [](char a, char b) { return std::tolower(a) == b; }); }
inline std::string human_size(long long b) { char t[32]; std::snprintf(t, sizeof t, b >= (1LL << 30) ? "%.1f GB" : "%.0f MB", b >= (1LL << 30) ? b / 1073741824.0 : b / 1048576.0); return t; }
// files with an extension under the PS5's usual places (USB drives, PS Play's folders), a few levels down
inline void scan(const std::string &dir, int depth, const char *ext, std::vector<std::pair<std::string, long long>> &out)
{
    DIR *d = ::opendir(dir.c_str());
    if (!d) return;
    while (dirent *e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if (n.empty() || n[0] == '.') continue;
        const std::string p = dir + "/" + n;
        struct stat st;
        if (::stat(p.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (depth > 0) scan(p, depth - 1, ext, out); }
        else if (ends_with(n, ext)) out.push_back({p, static_cast<long long>(st.st_size)});
        if (out.size() > 400) break;
    }
    ::closedir(d);
}
inline std::vector<std::string> roots()
{
    std::vector<std::string> r = {"/data/ps_play/apk", "/data/ps_play/downloads", "/data/homebrew"};
    for (int i = 0; i < 8; ++i) r.push_back("/mnt/usb" + std::to_string(i));
    r.push_back("/mnt/ext0"); r.push_back("/mnt/ext1");
    return r;
}
} // namespace alink

inline bool android_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto act = [&](const std::string &id, const std::string &title, const std::string &sub = std::string(), bool folder = true) {
        Item it; it.id = id; it.title = title; it.sub = sub; it.folder = folder && !id.empty(); out.push_back(std::move(it));
    };
    auto login_page = [&](const char *id, const char *title, const char *sub) {
        Item it; it.id = id; it.type = "LoginPage"; it.title = title; it.sub = sub; out.push_back(std::move(it));
    };
    auto split = [](const std::string &v) { std::vector<std::string> f; std::size_t a = 0; for (;;) { const std::size_t b = v.find('\x1f', a); f.push_back(v.substr(a, b == std::string::npos ? b : b - a)); if (b == std::string::npos) break; a = b + 1; } return f; };
    auto trim = [](std::string s) { while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back(); while (!s.empty() && s.front() == ' ') s.erase(0, 1); return s; };
    std::string o;

    if (node == "and:help")
    {
        for (const char *l : {L("1. On the phone: Settings > About phone > tap Build number 7 times (Developer options are now on)."),
                              L("2. Settings > Developer options (on Honor: System > Developer options) > turn on Wireless debugging."),
                              L("3. Phone and PS5 on the same Wi-Fi network."),
                              L("4. First time: in Wireless debugging tap Pair device with pairing code, then in PS Play: Pair the phone."),
                              L("5. Every time: PS Play connects by itself; if not, use the IP address and port shown on the Wireless debugging screen."),
                              L("Nothing is installed on the phone. Wireless debugging may switch off when the phone changes network or restarts."),
                              L("Android 11 or newer is needed.")})
            act("", l);
        return true;
    }
    if (!alink::ensure(err)) return false;

    if (node.empty())
    {
        bool up = alink::connected();
        if (!up)   // reconnect to the last phone by itself
            if (FILE *f = std::fopen(alink::kSaved, "rb"))
            {
                char ip[64] = {0}; int port = 0;
                const int got = std::fscanf(f, "%63s %d", ip, &port);
                std::fclose(f);
                if (got == 2 && alink::cmd("CONNECT " + std::string(ip) + " " + std::to_string(port), o, 20) && o.rfind("OK", 0) == 0) up = true;
            }
        if (up)
        {
            act("and:apps", L("Apps on the phone"), L("Open them on the TV, copy their OBB, uninstall"));
            act("and:apks", L("Install an APK"), L("APK files on the PS5 and on USB drives"));
            act("and:obbs", L("Copy a game's OBB folder"), L("Android/obb folders on the PS5 and on USB drives"));
            act("", L("Apps on the phone > an app > Open it on the TV: it runs on the phone, on a screen of its own at TV size."));
            act("and:pair", L("Pair another phone"), "");
            act("and:disc", L("Disconnect"), L("Wireless debugging stays on on the phone"));
            act("and:help", L("How to turn on wireless debugging"), "");
            return true;
        }
        act("and:pair", L("Pair the phone (first time)"), L("Wireless debugging > Pair device with pairing code"));
        act("and:conn", L("Connect to the phone"), L("The IP address and port on the Wireless debugging screen"));
        act("and:help", L("How to turn on wireless debugging"), L("Android 11 or newer - nothing to install on the phone"));
        return true;
    }
    if (node == "and:pair") { login_page("adbpair:search", L("Pair the phone"), L("On the phone: Developer options > Wireless debugging > Pair device with pairing code. Type the IP address, the port and the 6-digit code it shows.")); return true; }
    if (node == "and:conn") { login_page("adbconn:search", L("Connect to the phone"), L("On the phone: Developer options > Wireless debugging. Use the IP address and port shown at the top (not the pairing ones).")); return true; }
    if (node.rfind("adbpair:q:", 0) == 0)
    {
        const auto f = split(node.substr(10));
        if (f.size() < 3 || trim(f[0]).empty() || std::atoi(f[1].c_str()) <= 0 || trim(f[2]).size() != 6) { err = L("Write the IP address, the pairing port and the 6-digit code"); return false; }
        if (!alink::cmd("PAIR " + trim(f[0]) + " " + trim(f[1]) + " " + trim(f[2]), o, 40) || o.rfind("OK", 0) != 0) { err = alink::answer_err(o); return false; }
        PPL_I("alink", "paired with %s", o.c_str());
        act("", L("Paired: the phone lists PS Play (PS5) under Paired devices."));
        act("and:conn", L("Connect to the phone"), L("Use the IP address and port at the top of Wireless debugging (they differ from the pairing ones)"));
        return true;
    }
    if (node.rfind("adbconn:q:", 0) == 0)
    {
        const auto f = split(node.substr(10));
        if (f.size() < 2 || trim(f[0]).empty() || std::atoi(f[1].c_str()) <= 0) { err = L("Write the IP address and the port"); return false; }
        if (!alink::cmd("CONNECT " + trim(f[0]) + " " + trim(f[1]), o, 25) || o.rfind("OK", 0) != 0) { err = alink::answer_err(o); return false; }
        if (FILE *sf = std::fopen(alink::kSaved, "wb")) { std::fprintf(sf, "%s %d\n", trim(f[0]).c_str(), std::atoi(f[1].c_str())); std::fclose(sf); }
        PPL_I("alink", "connected: %s", o.c_str());
        return android_list("", out, err);
    }
    if (node == "and:disc") { alink::cmd("QUIT", o, 3); std::remove(alink::kSaved); act("", L("Disconnected.")); return true; }
    if (!alink::connected()) { err = L("The phone is not connected: open Android Link again"); return false; }

    if (node == "and:apps")
    {
        if (!alink::cmd("APPS", o, 30) || o.rfind("OK", 0) != 0) { err = alink::answer_err(o); return false; }
        std::vector<std::string> pk;
        std::size_t a = o.find('\n');
        while (a != std::string::npos)
        {
            const std::size_t b = o.find('\n', a + 1);
            std::string l = trim(o.substr(a + 1, b == std::string::npos ? b : b - a - 1));
            if (l.rfind("package:", 0) == 0) pk.push_back(l.substr(8));
            a = b;
        }
        std::sort(pk.begin(), pk.end());
        if (pk.empty()) act("", L("No app installed by you on the phone"));
        for (const auto &p : pk) act("and:app:" + p, p, "");
        return true;
    }
    if (node.rfind("and:app:", 0) == 0)
    {
        const std::string p = node.substr(8);
        act("and:tv:" + p, L("Open it on the TV"), L("Left stick: pointer - Cross: touch - Circle: back - touchpad: leave"), false);   // b44: psplay.cpp
        act("and:launch:" + p, L("Open it on the phone"), L("On the phone's own screen"));
        act("and:obbfor:" + p, L("Copy its OBB from the PS5"), "Android/obb/" + p);
        act("and:uninst:" + p, L("Uninstall it"), L("Asks for confirmation"));
        return true;
    }
    if (node.rfind("and:launch:", 0) == 0)
    {
        const std::string p = node.substr(11);
        alink::cmd("SHELL monkey -p " + p + " -c android.intent.category.LAUNCHER 1", o, 20);
        act("", o.rfind("OK", 0) == 0 && o.find("No activities") == std::string::npos ? std::string(L("Opened on the phone: ")) + p : std::string(L("Could not open it: ")) + alink::answer_err(o));
        return true;
    }
    if (node.rfind("and:uninst:", 0) == 0) { act("and:uninstyes:" + node.substr(11), std::string(L("Yes, uninstall ")) + node.substr(11), L("Its data on the phone is deleted too")); return true; }
    if (node.rfind("and:uninstyes:", 0) == 0)
    {
        alink::cmd("SHELL pm uninstall " + node.substr(14), o, 60);
        act("", o.find("Success") != std::string::npos ? std::string(L("Uninstalled: ")) + node.substr(14) : std::string(L("Not uninstalled: ")) + alink::answer_err(o));
        return true;
    }
    if (node == "and:apks")
    {
        std::vector<std::pair<std::string, long long>> f;
        for (const auto &r : alink::roots()) alink::scan(r, 3, ".apk", f);
        if (f.empty()) act("", L("No .apk file found: put them in /data/ps_play/apk or on a USB drive"));
        for (const auto &x : f) act("and:inst:" + x.first, x.first.substr(x.first.rfind('/') + 1), alink::human_size(x.second) + "  \xC2\xB7  " + x.first.substr(0, x.first.rfind('/')));
        return true;
    }
    if (node.rfind("and:inst:", 0) == 0)
    {
        const std::string path = node.substr(9);
        PPL_I("alink", "install %s", path.c_str());
        if (!alink::cmd("INSTALL " + path, o, 3600) || o.rfind("OK", 0) != 0) { err = std::string(L("Not installed: ")) + alink::answer_err(o); return false; }
        act("", std::string(L("Installed on the phone: ")) + path.substr(path.rfind('/') + 1));
        act("and:obbs", L("Copy its OBB folder too"), L("If the game has one"));
        return true;
    }
    // OBB: a folder named like the package (com.company.game) holding .obb files
    auto obb_dirs = [&]() {
        std::vector<std::pair<std::string, long long>> files;
        for (const auto &r : alink::roots()) alink::scan(r, 4, ".obb", files);
        std::vector<std::string> dirs;
        for (const auto &x : files) { const std::string d = x.first.substr(0, x.first.rfind('/')); if (std::find(dirs.begin(), dirs.end(), d) == dirs.end()) dirs.push_back(d); }
        return dirs;
    };
    auto copy_dir = [&](const std::string &dir, const std::string &pkg) -> bool {
        std::vector<std::pair<std::string, long long>> files;
        alink::scan(dir, 0, ".obb", files);
        int n = 0;
        for (const auto &x : files)
        {
            const std::string name = x.first.substr(x.first.rfind('/') + 1);
            PPL_I("alink", "obb %s -> %s", x.first.c_str(), pkg.c_str());
            if (!alink::cmd("COPY " + x.first + "\t/sdcard/Android/obb/" + pkg + "/" + name, o, 7200) || o.rfind("OK", 0) != 0)
            { err = std::string(L("OBB not copied: ")) + alink::answer_err(o); return false; }
            ++n;
        }
        act("", std::to_string(n) + L(" OBB file(s) copied to Android/obb/") + pkg);
        return true;
    };
    if (node == "and:obbs")
    {
        const auto dirs = obb_dirs();
        if (dirs.empty()) act("", L("No OBB folder found: copy the game's folder (com.company.game with its .obb files) to a USB drive"));
        for (const auto &d : dirs) act("and:obbdir:" + d, d.substr(d.rfind('/') + 1), d);
        return true;
    }
    if (node.rfind("and:obbdir:", 0) == 0) { const std::string d = node.substr(11); return copy_dir(d, d.substr(d.rfind('/') + 1)); }
    if (node.rfind("and:obbfor:", 0) == 0)
    {
        const std::string pkg = node.substr(11);
        for (const auto &d : obb_dirs()) if (d.substr(d.rfind('/') + 1) == pkg) return copy_dir(d, pkg);
        err = std::string(L("No OBB folder named ")) + pkg + L(" on the PS5 or on USB");
        return false;
    }
    err = "unknown node";
    return false;
}
} // namespace ms
} // namespace psplay
