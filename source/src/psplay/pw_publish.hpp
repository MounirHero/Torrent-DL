// PS Play - Windows programs through prospero-win (the Wine port Playden uses).
//
// A Windows program becomes its own PS5 title, the way Playden does it with the same runtime kit:
//
//   /data/homebrew/<FAKE789NN>/            the kit's any-title shell + the kit runtime under win/wine,
//                                          param.json naming this title, game-launch.json (descriptor)
//   /data/playden/games/<install_id>/      the private tree prospero-win admits before it starts Wine:
//       .playden-control/publication.lock      0600, empty
//       .playden-control/publication-state.v1  the receipt (JSON)
//       library/profiles/<id>.profile          what to run ([application])
//       library/profiles/profiles.lst          exactly that one profile
//       library/profiles/.playden-publication  the metadata: every hash above, line by line
//       library/prefixes/game/                 the Windows prefix (bottle), copied from the kit template
//   /data/playden/title-rule/allow-list    root-owned list of titles the kit's helper may elevate
//
// The formats are prospero-win's (src/pw_title_launch.c, src/pw_title_publication.c,
// native/pw_title_publication_native.c); tools/wine-ps5/test_pw_publish.cpp checks this file's output
// with prospero-win's own verifier. host_root is "" on the console and a temporary folder in that test.
#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#ifndef __PROSPERO__
#include <sys/syscall.h>
#endif
#include <vector>
#include <algorithm>
#include <strings.h>

namespace pwpub
{

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)
struct Sha256
{
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::uint8_t buf[64];
    std::uint64_t bits = 0;
    std::size_t used = 0;
    static std::uint32_t rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const std::uint8_t *p)
    {
        static const std::uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (std::uint32_t)p[i * 4] << 24 | (std::uint32_t)p[i * 4 + 1] << 16 | (std::uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const std::uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void add(const void *data, std::size_t n)
    {
        const std::uint8_t *p = static_cast<const std::uint8_t *>(data);
        bits += static_cast<std::uint64_t>(n) * 8;
        while (n--)
        {
            buf[used++] = *p++;
            if (used == 64) { block(buf); used = 0; }
        }
    }
    std::string hex()
    {
        const std::uint64_t total = bits;
        const std::uint8_t one = 0x80, zero = 0;
        add(&one, 1);
        while (used != 56) add(&zero, 1);
        std::uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<std::uint8_t>(total >> (56 - 8 * i));
        add(len, 8);
        static const char *d = "0123456789abcdef";
        std::string out;
        for (std::uint32_t v : h)
            for (int s = 28; s >= 0; s -= 4) out += d[(v >> s) & 15];
        return out;
    }
};
inline std::string sha256(const std::string &s)
{
    Sha256 x;
    x.add(s.data(), s.size());
    return x.hex();
}
inline std::string hexs(const std::string &s)
{
    static const char *d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) { o += d[c >> 4]; o += d[c & 15]; }
    return o;
}

// ---------------------------------------------------------------- the plan
struct Plan
{
    std::string host_root;     // "" on the console
    std::string kit_root;      // console path, e.g. /data/playden/kits/hl2-fw1360-dev1
    std::string variant;       // kit-relative shell folder, e.g. titles/any-title-4a1aa7a
    std::string kit_id;        // manifest's kit id (folder name)
    std::string title_id;      // FAKE789NN
    std::string install_id;    // psplay-fake789nn
    std::string name;          // shown on the tile and in Wine
    std::string exe;           // console path of the .exe
    std::string root;          // the program's folder (a multi-file program); "" = the .exe's own folder
    std::string arguments;     // Windows command-line arguments, may be empty
    std::string graphics = "auto"; // auto | dxvk | opengl | gdi
    bool pe64 = true;
    bool game_unowned = false; // exFAT: no owner or modes recorded
    std::uint32_t app_id = 0;  // descriptor needs a nonzero id; derived from the title number
    int owner_uid = -1;        // the app user the title runs as; -1 = do not chown
    std::uint64_t revision = 1;
    std::string prefix = "game"; // v9.80: Windows mode uses one shared prefix, "pc"

    std::string data_root() const { return "/data/playden/games/" + install_id; }
    std::string title_dir() const { return "/data/homebrew/" + title_id; }
    std::string work_dir() const // where the .exe is: Windows' current folder when it starts
    {
        const auto s = exe.rfind('/');
        return s == std::string::npos ? std::string() : exe.substr(0, s);
    }
    std::string game_root() const { return root.empty() ? work_dir() : root; }
    std::string profile_id() const { return install_id; }
};

inline std::string host(const Plan &p, const std::string &console) { return p.host_root + console; }

// chown / fchown through the system call: on the PS5 the libc wrappers live in libkernel_sys, a module PS Play does
// not load (tools/check_imports.py refuses it); the call numbers are FreeBSD's (SYS_chown 16, SYS_fchown 123).
#if defined(__PROSPERO__) || defined(PSPLAY_PS5)
extern "C" long __crt_syscall(long nr, ...); // the SDK's raw call (pp_cheats.c uses it too)
inline long raw_call(long nr, long a, long b, long c) { return __crt_syscall(nr, a, b, c); }
#else
inline long raw_call(long nr, long a, long b, long c) { return ::syscall(nr, a, b, c); } // the host test
#endif
inline int own_path(const char *path, int uid) { return uid < 0 ? 0 : static_cast<int>(raw_call(16 /*SYS_chown*/, reinterpret_cast<long>(path), uid, -1)); }
inline int own_fd(int fd, int uid) { return uid < 0 ? 0 : static_cast<int>(raw_call(123 /*SYS_fchown*/, fd, uid, -1)); }

// ---------------------------------------------------------------- small filesystem helpers
inline bool write_file(const std::string &path, const std::string &bytes, mode_t mode, int uid, std::string *err)
{
    const std::string tmp = path + ".psplay-new";
    ::unlink(tmp.c_str());
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, mode);
    if (fd < 0) { if (err) *err = "cannot create " + path + ": " + std::strerror(errno); return false; }
    std::size_t off = 0;
    while (off < bytes.size())
    {
        const ssize_t w = ::write(fd, bytes.data() + off, bytes.size() - off);
        if (w <= 0) { ::close(fd); ::unlink(tmp.c_str()); if (err) *err = "cannot write " + path; return false; }
        off += static_cast<std::size_t>(w);
    }
    ::fchmod(fd, mode);
    (void)own_fd(fd, uid);
    ::fsync(fd);
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0)
    {
        ::unlink(tmp.c_str());
        if (err) *err = "cannot place " + path + ": " + std::strerror(errno);
        return false;
    }
    return true;
}
inline bool make_dir(const std::string &path, mode_t mode, int uid, std::string *err)
{
    if (::mkdir(path.c_str(), mode) != 0 && errno != EEXIST)
    {
        if (err) *err = "cannot create " + path + ": " + std::strerror(errno);
        return false;
    }
    ::chmod(path.c_str(), mode); // the umask must not decide: admission compares exact modes
    (void)own_path(path.c_str(), uid);
    return true;
}
inline bool make_dirs(const std::string &path, mode_t mode, int uid, std::string *err)
{
    std::string cur;
    std::size_t i = 0;
    while (i <= path.size())
    {
        const std::size_t j = path.find('/', i);
        cur = path.substr(0, j == std::string::npos ? path.size() : j);
        if (!cur.empty())
        {
            struct stat st{};
            if (::stat(cur.c_str(), &st) != 0 && !make_dir(cur, mode, uid, err)) return false;
        }
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return true;
}
inline bool read_file(const std::string &path, std::string *out, std::size_t limit = 64u << 20)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char b[65536];
    std::size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0 && out->size() < limit) out->append(b, n);
    std::fclose(f);
    return true;
}

// Copies a tree, keeping each file's mode. uid >= 0 makes the copy that user's (the bottle: Wine writes in it).
// progress(bytes_done) is called now and then; returning false from it cancels.
inline bool copy_tree(const std::string &from, const std::string &to, int uid, std::uint64_t *done,
                      const std::function<bool(std::uint64_t)> &progress, std::string *err)
{
    DIR *d = ::opendir(from.c_str());
    if (!d) { if (err) *err = "cannot open " + from; return false; }
    struct stat ds{};
    ::stat(from.c_str(), &ds);
    if (!make_dir(to, ds.st_mode & 07777, uid, err)) { ::closedir(d); return false; }
    bool ok = true;
    while (struct dirent *e = ::readdir(d))
    {
        if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, "..")) continue;
        const std::string s = from + "/" + e->d_name, t = to + "/" + e->d_name;
        struct stat st{};
        if (::lstat(s.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (!(ok = copy_tree(s, t, uid, done, progress, err))) break; continue; }
        if (!S_ISREG(st.st_mode)) continue; // links and devices are not part of a kit
        const int in = ::open(s.c_str(), O_RDONLY);
        ::unlink(t.c_str());
        const int out = ::open(t.c_str(), O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 07777);
        if (in < 0 || out < 0)
        {
            if (in >= 0) ::close(in);
            if (out >= 0) ::close(out);
            if (err) *err = "cannot copy " + s;
            ok = false;
            break;
        }
        static char buf[1 << 20];
        ssize_t n;
        while ((n = ::read(in, buf, sizeof buf)) > 0)
        {
            if (::write(out, buf, static_cast<std::size_t>(n)) != n) { ok = false; break; }
            *done += static_cast<std::uint64_t>(n);
        }
        ::fchmod(out, st.st_mode & 07777);
        (void)own_fd(out, uid);
        ::close(in);
        ::close(out);
        if (!ok) { if (err) *err = "copy interrupted at " + s; break; }
        if (progress && !progress(*done)) { if (err) *err = "cancelled"; ok = false; break; }
    }
    ::closedir(d);
    return ok;
}
inline std::uint64_t tree_bytes(const std::string &dir)
{
    std::uint64_t n = 0;
    DIR *d = ::opendir(dir.c_str());
    if (!d) return 0;
    while (struct dirent *e = ::readdir(d))
    {
        if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, "..")) continue;
        const std::string s = dir + "/" + e->d_name;
        struct stat st{};
        if (::lstat(s.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) n += tree_bytes(s);
        else if (S_ISREG(st.st_mode)) n += static_cast<std::uint64_t>(st.st_size);
    }
    ::closedir(d);
    return n;
}

// ---------------------------------------------------------------- what the files say
inline std::string json_escape(const std::string &s)
{
    std::string o;
    for (char c : s)
    {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += c;
    }
    return o;
}
inline std::string windows_path(const std::string &console) // /data/x/y -> Z:\data\x\y
{
    std::string o = "Z:";
    for (char c : console) o += c == '/' ? '\\' : c;
    return o;
}
inline std::string exe_name(const Plan &p)
{
    const auto s = p.exe.rfind('/');
    return s == std::string::npos ? p.exe : p.exe.substr(s + 1);
}
inline std::string descriptor(const Plan &p)
{
    return "{\"schema_version\":2,\"app_id\":" + std::to_string(p.app_id) +
           ",\"settings_revision\":" + std::to_string(p.revision) +
           ",\"title_id\":\"" + p.title_id + "\",\"install_id\":\"" + p.install_id +
           "\",\"data_root\":\"" + p.data_root() + "\",\"default_profile_id\":\"" + p.profile_id() +
           "\",\"runtime_bundle_id\":\"wine-wow64\",\"recipe_id\":\"psplay-generic\",\"recipe_version\":\"1\"" +
           ",\"exit_policy\":\"exit-title\",\"game_root\":\"" + json_escape(p.game_root()) + "\"}\n";
}
inline std::string clean_name(const std::string &n)
{
    std::string o;
    for (char c : n)
        if (static_cast<unsigned char>(c) >= 0x20 && c != '\n' && c != '\r') o += c;
    if (o.size() > 90) o.resize(90);
    return o.empty() ? std::string("Windows program") : o;
}
inline std::string profile(const Plan &p)
{
    std::string t = "; Written by PS Play.\n[application]\n";
    t += "id = " + p.profile_id() + "\n";
    t += "name = " + clean_name(p.name) + "\n";
    t += "executable = " + windows_path(p.exe) + "\n";
    t += "working_directory = " + windows_path(p.work_dir()) + "\n";
    if (!p.arguments.empty()) t += "arguments = " + p.arguments + "\n";
    t += "prefix = " + p.prefix + "\nruntime = wine-wow64\n";
    t += std::string("architecture = ") + (p.pe64 ? "pe64" : "pe32") + "\n";
    t += "graphics = " + p.graphics + "\n";
    return t;
}
inline std::string catalog(const Plan &p) { return p.profile_id() + ".profile\n"; }
inline std::string metadata(const Plan &p, const std::string &profile_text, const std::string &descriptor_text,
                            const std::string &catalog_text, bool dxvk_present, const std::string &dxvk_text)
{
    const std::string dxvk_file = p.work_dir() + "/dxvk.conf"; // admission looks next to the working folder
    std::string m;
    m += "schema=" + std::string(p.game_unowned ? "3" : "2") + "\n";
    m += "install_id=" + p.install_id + "\ntitle_id=" + p.title_id + "\ndata_root=" + p.data_root() + "\n";
    m += "profile_id=" + p.profile_id() + "\nruntime_bundle_id=wine-wow64\nrecipe_id=psplay-generic\nrecipe_version=1\n";
    m += "settings_revision=" + std::to_string(p.revision) + "\n";
    m += "profile_sha256=" + sha256(profile_text) + "\n";
    m += "descriptor_sha256=" + sha256(descriptor_text) + "\n";
    m += "catalog_sha256=" + sha256(catalog_text) + "\n";
    m += "kit_id=" + p.kit_id + "\ninput_count=0\n";
    m += "dxvk.path_hex=" + hexs(dxvk_file) + "\n";
    m += std::string("dxvk.present=") + (dxvk_present ? "1" : "0") + "\n";
    m += "dxvk.sha256=" + (dxvk_present ? sha256(dxvk_text) : std::string()) + "\n";
    if (p.game_unowned) m += "game_root_unowned=1\n";
    // the two registry values prospero-win owns; the kit's template sets neither
    m += "registry_count=2\n";
    m += "registry.0.key_hex=" + hexs("Software\\Wine\\AppDefaults\\" + exe_name(p)) + "\n";
    m += "registry.0.name_hex=" + hexs("Version") + "\nregistry.0.kind=absent\nregistry.0.string_hex=\nregistry.0.dword=\n";
    m += "registry.1.key_hex=" + hexs("Control Panel\\Desktop") + "\n";
    m += "registry.1.name_hex=" + hexs("LogPixels") + "\nregistry.1.kind=absent\nregistry.1.string_hex=\nregistry.1.dword=\n";
    return m;
}
inline std::string uuid_like(const std::string &seed)
{
    const std::string h = sha256(seed);
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-4" + h.substr(13, 3) + "-8" + h.substr(17, 3) + "-" + h.substr(20, 12);
}
inline std::string receipt(const Plan &p, const std::string &metadata_text)
{
    return "{\"schema_version\":1,\"phase\":\"committed\",\"transaction_id\":\"" + uuid_like(p.install_id + std::to_string(p.revision)) +
           "\",\"install_id\":\"" + p.install_id + "\",\"title_id\":\"" + p.title_id + "\",\"kit_id\":\"" + p.kit_id +
           "\",\"runtime_bundle_id\":\"wine-wow64\",\"recipe_id\":\"psplay-generic\",\"recipe_version\":\"1\"" +
           ",\"previous_revision\":" + std::to_string(p.revision - 1) + ",\"settings_revision\":" + std::to_string(p.revision) +
           ",\"plan_sha256\":\"" + sha256("psplay-plan:" + p.install_id) + "\",\"publication_sha256\":\"" + sha256(metadata_text) + "\"}\n";
}

// ---------------------------------------------------------------- the three steps

// 1. The title folder: the shell + the runtime, param.json for this title, the descriptor.
inline bool write_title(const Plan &p, const std::function<bool(std::uint64_t)> &progress, std::string *err)
{
    const std::string kit = host(p, p.kit_root), title = host(p, p.title_dir());
    std::uint64_t done = 0;
    if (!make_dirs(host(p, "/data/homebrew"), 0777, -1, err)) return false;
    if (!copy_tree(kit + "/" + p.variant, title, -1, &done, progress, err)) return false;
    if (!make_dirs(title + "/win/wine", 0755, -1, err)) return false;
    if (!copy_tree(kit + "/runtime/wine-wow64", title + "/win/wine", -1, &done, progress, err)) return false;
    std::string param;
    if (!read_file(title + "/sce_sys/param.json", &param)) { if (err) *err = "the shell has no param.json"; return false; }
    auto set = [&](const char *key, const std::string &value) {
        const std::string k = std::string("\"") + key + "\": \"";
        const auto a = param.find(k);
        if (a == std::string::npos) return;
        const auto b = param.find('"', a + k.size());
        if (b != std::string::npos) param.replace(a + k.size(), b - a - k.size(), value);
    };
    char content[48];
    std::snprintf(content, sizeof content, "UP9000-%s_00-PSPLAYWIN%07u", p.title_id.c_str(), p.app_id % 10000000u);
    set("titleId", p.title_id);
    set("contentId", content);
    set("titleName", json_escape(clean_name(p.name)));
    set("conceptId", p.title_id.substr(4));
    if (!write_file(title + "/sce_sys/param.json", param, 0644, -1, err)) return false;
    // the descriptor: the publication guard reads it as the app user, private
    return write_file(title + "/game-launch.json", descriptor(p), 0600, p.owner_uid, err);
}

// 2. The bottle: a copy of the kit's template, the app user's (Wine writes its registry there).
inline bool write_bottle(const Plan &p, const std::function<bool(std::uint64_t)> &progress, std::string *err)
{
    const std::string dr = host(p, p.data_root());
    std::uint64_t done = 0;
    for (const char *d : {"", "/library", "/library/prefixes"})
        if (!make_dirs(dr + d, 0700, p.owner_uid, err)) return false;
    if (!copy_tree(host(p, p.kit_root) + "/template/bottle", dr + "/library/prefixes/game", p.owner_uid, &done, progress, err))
        return false;
    return make_dir(dr + "/library/prefixes/game", 0700, p.owner_uid, err);
}

// 3. The publication: the private tree, the profile, the hashes, the receipt. Cheap: run it again after
//    any change (the name, the arguments, the renderer) with revision + 1.
inline bool write_publication(const Plan &p, std::string *err)
{
    const std::string dr = host(p, p.data_root());
    for (const char *d : {"", "/library", "/library/profiles", "/library/input", "/library/prefixes",
                          "/library/prefixes/game", "/.playden-control"})
        if (!make_dir(dr + d, 0700, p.owner_uid, err)) return false;
    // the program's folders: the app user's, 0755 (unless exFAT, where nothing is recorded). The working
    // folder is what admission checks; the folders from the root down to it are made the same.
    if (!p.game_unowned)
    {
        std::string cur = p.game_root();
        const std::string wd = p.work_dir();
        for (;;)
        {
            const std::string h = host(p, cur);
            ::chmod(h.c_str(), 0755);
            (void)own_path(h.c_str(), p.owner_uid);
            if (cur.size() >= wd.size()) break;
            const auto next = wd.find('/', cur.size() + 1);
            cur = next == std::string::npos ? wd : wd.substr(0, next);
        }
    }
    std::string dxvk_text;
    const bool dxvk_present = read_file(host(p, p.work_dir() + "/dxvk.conf"), &dxvk_text, 1u << 20);
    const std::string desc = descriptor(p), prof = profile(p), cat = catalog(p);
    const std::string meta = metadata(p, prof, desc, cat, dxvk_present, dxvk_text);
    const std::string rec = receipt(p, meta);
    const std::string ctl = dr + "/.playden-control";
    struct stat st{};
    if (::stat((ctl + "/publication.lock").c_str(), &st) != 0 && !write_file(ctl + "/publication.lock", "", 0600, p.owner_uid, err))
        return false;
    return write_file(dr + "/library/profiles/" + p.profile_id() + ".profile", prof, 0600, p.owner_uid, err) &&
           write_file(dr + "/library/profiles/profiles.lst", cat, 0600, p.owner_uid, err) &&
           write_file(dr + "/library/profiles/.playden-publication", meta, 0600, p.owner_uid, err) &&
           write_file(host(p, p.title_dir()) + "/game-launch.json", desc, 0600, p.owner_uid, err) &&
           write_file(ctl + "/publication-state.v1", rec, 0600, p.owner_uid, err);
}

// The helper elevates only titles on this list. Root-owned 0644 in a root-owned 0755 folder; other
// launchers' titles (Playden's) are kept, ours added or removed.
inline bool allow_list_update(const std::string &host_root, const std::string &title_id, bool add, std::string *err)
{
    const std::string dir = host_root + "/data/playden/title-rule", path = dir + "/allow-list";
    if (!make_dirs(host_root + "/data/playden", 0777, -1, err) || !make_dir(dir, 0755, 0, err)) return false;
    std::string old, out;
    read_file(path, &old, 1u << 16);
    std::size_t i = 0;
    bool present = false;
    while (i < old.size())
    {
        std::size_t j = old.find('\n', i);
        if (j == std::string::npos) j = old.size();
        const std::string line = old.substr(i, j - i);
        if (line == title_id) present = true;
        if (!line.empty() && (add || line != title_id)) out += line + "\n";
        i = j + 1;
    }
    if (add && !present) out += title_id + "\n";
    return write_file(path, out, 0644, 0, err);
}

// The .exe must be inside the program's folder, both under /data or /mnt and outside /data/playden.
inline bool plan_paths_ok(const Plan &p, std::string *why)
{
    auto under = [](const std::string &a, const std::string &b) { return a.size() > b.size() && a.compare(0, b.size(), b) == 0 && a[b.size()] == '/'; };
    const std::string r = p.game_root();
    if ((r.rfind("/data/", 0) != 0 && r.rfind("/mnt/", 0) != 0) || r == "/data/playden" || under(r, "/data/playden"))
    { if (why) *why = "the program must be under /data or /mnt, not inside /data/playden"; return false; }
    if (r.find('\\') != std::string::npos || p.exe.find('\\') != std::string::npos || r.find("/./") != std::string::npos || r.find("/../") != std::string::npos)
    { if (why) *why = "unsupported characters in the path"; return false; }
    if (!under(p.exe, r)) { if (why) *why = "the .exe is not inside the program's folder"; return false; }
    if (windows_path(p.exe).size() >= 259) { if (why) *why = "the path is too long for Windows"; return false; }
    return true;
}

// The .exe files of a folder, for "which one starts the program": up to 3 levels, installers and
// crash reporters last.
inline std::vector<std::string> find_exes(const std::string &root, int depth = 3)
{
    std::vector<std::string> found;
    std::function<void(const std::string &, int)> walk = [&](const std::string &dir, int left) {
        DIR *d = ::opendir(dir.c_str());
        if (!d) return;
        while (struct dirent *e = ::readdir(d))
        {
            if (e->d_name[0] == '.') continue;
            const std::string pth = dir + "/" + e->d_name;
            struct stat st{};
            if (::lstat(pth.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) { if (left > 0 && found.size() < 200) walk(pth, left - 1); continue; }
            const std::size_t n = std::strlen(e->d_name);
            if (S_ISREG(st.st_mode) && n > 4 && (!strcasecmp(e->d_name + n - 4, ".exe"))) found.push_back(pth);
        }
        ::closedir(d);
    };
    walk(root, depth);
    auto rank = [&](const std::string &pth) {
        std::string b = pth.substr(pth.rfind('/') + 1);
        for (char &c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static const char *const low[] = {"unins", "setup", "install", "vcredist", "vc_redist", "dxsetup", "dotnet", "crash", "report", "update", "launcherhelper"};
        for (const char *w : low) if (b.find(w) != std::string::npos) return 2;
        return std::count(pth.begin() + static_cast<long>(root.size()), pth.end(), '/') > 1 ? 1 : 0; // the top level first
    };
    std::stable_sort(found.begin(), found.end(), [&](const std::string &a, const std::string &b) { return rank(a) < rank(b); });
    return found;
}

// PE32 or PE32+ from the header
inline bool exe_is_pe64(const std::string &path, bool *ok)
{
    *ok = false;
    std::string h;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return true;
    h.resize(4096);
    h.resize(std::fread(&h[0], 1, h.size(), f));
    std::fclose(f);
    if (h.size() < 64 || h[0] != 'M' || h[1] != 'Z') return true;
    const std::uint32_t pe = static_cast<unsigned char>(h[60]) | static_cast<unsigned char>(h[61]) << 8 |
                             static_cast<unsigned char>(h[62]) << 16 | static_cast<std::uint32_t>(static_cast<unsigned char>(h[63])) << 24;
    if (pe + 26 > h.size() || h.compare(pe, 4, std::string("PE\0\0", 4)) != 0) return true;
    const unsigned magic = static_cast<unsigned char>(h[pe + 24]) | static_cast<unsigned char>(h[pe + 25]) << 8;
    *ok = magic == 0x10b || magic == 0x20b;
    return magic == 0x20b;
}

} // namespace pwpub
