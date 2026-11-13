// PS Play Native GL v7.40 - Shop homebrew per gli emulatori: catalogo di Homebrew Hub
// (hh.gbdev.io, archivio comunitario gbdev di giochi homebrew per Game Boy / GBC / NES, API
// pubblica https://hh3.gbdev.io/api). Solo giochi originali (typetag game/homebrew: niente
// "hackrom" di giochi commerciali), con ROM giocabile; licenza mostrata quando dichiarata.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/apireq.hpp"
#include "psplay/plog.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{
namespace hhub
{

struct Entry
{
    std::string slug, title, developer, license, platform, typetag, description, date, rom, shot, tags, website;
    std::vector<std::string> shots; // v8.81: every screenshot (shot = the first)
};

inline std::string lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// codifica un percorso dell'API lasciando i "/" (i file possono stare in sottocartelle)
inline std::string enc_path(const std::string &p)
{
    static const char *kHex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : p)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/')
            o += static_cast<char>(c);
        else
        {
            o += '%';
            o += kHex[c >> 4];
            o += kHex[c & 15];
        }
    }
    return o;
}
// v9.32: Homebrew Hub's file route (hh3.gbdev.io/api/entry/<slug>/<file>) answers 404 for every file (ROMs, covers,
// screenshots) while its search API works. Files come from the public source databases Homebrew Hub is built from
// (same entries/<slug>/<file> layout): GB/GBC gbdev/database, GBA gbadev-org/games, NES nesdev-org/homebrew-db.
inline std::string hh3_file_url(const Entry &e, const std::string &file)
{
    return "https://hh3.gbdev.io/api/entry/" + enc_path(e.slug) + "/" + enc_path(file);
}
inline bool rom_ext(const std::string &pl, const std::string &fn);
inline std::string file_url(const Entry &e, const std::string &file)
{
    if (file.rfind("gh:", 0) == 0) // v10.02: a ROM published as a GitHub release asset (built-in catalog)
    {
        std::string body;
        if (api_req("GET", "https://api.github.com/repos/" + file.substr(3) + "/releases/latest", "Accept: application/vnd.github+json\r\n", "", body, 2 << 20) != 200) return "";
        cJSON *r = cJSON_Parse(body.c_str());
        std::string url;
        const cJSON *as = cJSON_GetObjectItemCaseSensitive(r, "assets");
        for (int i = 0; cJSON_IsArray(as) && i < cJSON_GetArraySize(as) && url.empty(); ++i)
        {
            const cJSON *a = cJSON_GetArrayItem(as, i);
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(a, "name"), *u = cJSON_GetObjectItemCaseSensitive(a, "browser_download_url");
            if (cJSON_IsString(nm) && cJSON_IsString(u) && rom_ext(lower(e.platform), nm->valuestring)) url = u->valuestring;
        }
        cJSON_Delete(r);
        return url;
    }
    if (file.rfind("http://", 0) == 0 || file.rfind("https://", 0) == 0) return file; // v8.92: your catalogs: full URLs
    const std::string p = lower(e.platform);
    const char *repo = (p == "gb" || p == "gbc") ? "gbdev/database" : p == "gba" ? "gbadev-org/games" : p == "nes" ? "nesdev-org/homebrew-db" : nullptr;
    if (!repo) return hh3_file_url(e, file);
    return std::string("https://raw.githubusercontent.com/") + repo + "/master/entries/" + enc_path(e.slug) + "/" + enc_path(file);
}
inline std::string js(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
inline bool has_ext(const std::string &f, std::initializer_list<const char *> exts)
{
    const std::string l = lower(f);
    for (const char *e : exts)
    {
        const std::size_t n = std::strlen(e);
        if (l.size() > n && l.compare(l.size() - n, n, e) == 0)
            return true;
    }
    return false;
}

// voce valida per lo shop: gioco originale, piattaforma giusta, ROM giocabile
inline bool rom_ext(const std::string &pl, const std::string &fn)
{
    return pl == "nes" ? has_ext(fn, {".nes"}) : pl == "md" ? has_ext(fn, {".md", ".gen", ".bin", ".smd"})
         : pl == "sms" ? has_ext(fn, {".sms"}) : pl == "gg" ? has_ext(fn, {".gg"}) : pl == "gba" ? has_ext(fn, {".gba"})
         : pl == "a7800" ? has_ext(fn, {".a78", ".bin"}) // v10.02
         : pl == "ps1" ? has_ext(fn, {".chd", ".pbp", ".cue", ".iso", ".exe", ".zip"}) // v10.02
         : has_ext(fn, {".gb", ".gbc", ".cgb"});
}
// v10.02: a small built-in catalog of free homebrew published on GitHub, for the consoles Homebrew Hub does not cover
inline void builtin_entries(const std::string &plat, std::vector<Entry> &out)
{
    struct B { const char *pl, *slug, *title, *dev, *repo, *desc; };
    static const B k[] = {
        {"md", "cave-story-md", "Cave Story MD", "andwn", "andwn/cave-story-md",
         "Fan port of Cave Story for the Mega Drive (free, open source)"},
    };
    for (const B &b : k)
        if (lower(plat) == b.pl)
        {
            Entry e;
            e.slug = b.slug; e.title = b.title; e.developer = b.dev; e.platform = plat; e.typetag = "homebrew";
            e.description = b.desc; e.rom = std::string("gh:") + b.repo; e.website = std::string("https://github.com/") + b.repo;
            out.push_back(std::move(e));
        }
}
inline bool parse_entry(const cJSON *x, const std::string &platform, Entry &e)
{
    e = Entry{};
    e.slug = js(x, "slug");
    e.title = js(x, "title");
    e.platform = js(x, "platform");
    e.typetag = lower(js(x, "typetag"));
    if (e.slug.empty() || e.title.empty() || lower(e.platform) != lower(platform))
        return false;
    if (e.typetag != "game" && e.typetag != "homebrew")
        return false; // niente demo, musica, hackrom
    const std::string pl = lower(platform); // v8.92: + MD, SMS, GG (your catalogs)
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(x, "files");
    for (int i = 0; cJSON_IsArray(files) && i < cJSON_GetArraySize(files); ++i)
    {
        const cJSON *f = cJSON_GetArrayItem(files, i);
        const std::string fn = js(f, "filename");
        const bool rom = rom_ext(pl, fn); // v10.02: shared with the GitHub-release resolver
        if (rom && (e.rom.empty() || cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(f, "default"))))
            e.rom = fn;
    }
    if (e.rom.empty())
        return false;
    const cJSON *shots = cJSON_GetObjectItemCaseSensitive(x, "screenshots");
    for (int i = 0; cJSON_IsArray(shots) && i < cJSON_GetArraySize(shots); ++i)
    {
        const cJSON *s = cJSON_GetArrayItem(shots, i);
        if (cJSON_IsString(s) && has_ext(s->valuestring, {".png", ".jpg", ".jpeg"}))
        {
            if (e.shot.empty()) e.shot = s->valuestring;
            if (e.shots.size() < 8) e.shots.push_back(s->valuestring); // v8.81: all of them for the detail pane
        }
    }
    e.developer = js(x, "developer");
    e.license = js(x, "license");
    e.description = js(x, "description");
    e.date = js(x, "date");
    e.website = js(x, "website");
    if (e.website.empty())
        e.website = js(x, "repository");
    const cJSON *tags = cJSON_GetObjectItemCaseSensitive(x, "tags");
    for (int i = 0; cJSON_IsArray(tags) && i < cJSON_GetArraySize(tags); ++i)
    {
        const cJSON *t = cJSON_GetArrayItem(tags, i);
        if (cJSON_IsString(t) && std::strncmp(t->valuestring, "event:", 6) != 0)
            e.tags += (e.tags.empty() ? "" : ", ") + std::string(t->valuestring);
    }
    return true;
}

// catalogo di una piattaforma, caricato pagina per pagina in background
class Catalog
{
  public:
    void start(const std::string &platform)
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (platform_ == platform && (running_ || done_))
            return;
        platform_ = platform;
        entries_.clear();
        done_ = false;
        error_.clear();
        gen_++;
        if (!running_)
        {
            running_ = true;
            spawn_worker("hhub", &Catalog::thunk, this);
        }
    }
    std::vector<Entry> snapshot(bool &loading, std::string &err) const
    {
        std::lock_guard<std::mutex> lk(mx_);
        loading = running_ || !done_;
        err = error_;
        return entries_;
    }

  private:
    // v8.92: /data/ps_play/config/homebrew_catalogs.txt - one URL or file per line, Homebrew Hub JSON format
    int user_catalogs(const std::string &plat, int gen)
    {
        FILE *lf = std::fopen("/data/ps_play/config/homebrew_catalogs.txt", "rb");
        if (!lf) return 0;
        std::vector<std::string> srcs;
        char ln[2048];
        while (std::fgets(ln, sizeof(ln), lf))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
            if (!s.empty() && s[0] != '#') srcs.push_back(s);
        }
        std::fclose(lf);
        int added = 0;
        for (const std::string &src : srcs)
        {
            std::string body;
            if (src.rfind("http://", 0) == 0 || src.rfind("https://", 0) == 0)
            {
                const int st = http_get(src, body, 8 << 20);
                if (st != 200) { PPL_W("hhub", "your catalog %s: HTTP %d", src.c_str(), st); continue; }
            }
            else if (FILE *f = std::fopen(src.c_str(), "rb"))
            {
                char b[16384];
                std::size_t n;
                while ((n = std::fread(b, 1, sizeof(b), f)) > 0 && body.size() < (8u << 20)) body.append(b, n);
                std::fclose(f);
            }
            else { PPL_W("hhub", "your catalog %s: cannot open", src.c_str()); continue; }
            cJSON *root = cJSON_Parse(body.c_str());
            const cJSON *arr = cJSON_IsArray(root) ? root : cJSON_GetObjectItemCaseSensitive(root, "entries");
            int here = 0, total = 0;
            std::vector<Entry> got;
            for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
            {
                Entry e;
                ++total;
                if (parse_entry(cJSON_GetArrayItem(arr, i), plat, e)) got.push_back(std::move(e));
            }
            cJSON_Delete(root);
            {
                std::lock_guard<std::mutex> lk(mx_);
                if (gen != gen_) return added;
                for (Entry &e : got)
                    if (std::none_of(entries_.begin(), entries_.end(), [&](const Entry &o) { return o.slug == e.slug; }))
                    {
                        entries_.push_back(std::move(e));
                        ++here;
                    }
            }
            PPL_I("hhub", "your catalog %s: %d entries, %d for %s", src.c_str(), total, here, plat.c_str());
            added += here;
        }
        return added;
    }
    static void *thunk(void *self)
    {
        static_cast<Catalog *>(self)->run();
        return nullptr;
    }
    void run()
    {
        for (;;)
        {
            std::string plat;
            int gen;
            {
                std::lock_guard<std::mutex> lk(mx_);
                plat = platform_;
                gen = gen_;
            }
            int page = 1, total = 1, seen = 0, kept = 0;
            std::string err;
            const bool hub = lower(plat) == "gb" || lower(plat) == "gbc" || lower(plat) == "nes" ; // v8.92 (v9.06: GBA removed - PS Play has no GBA core)
            if (!hub) total = 0;
            while (page <= total && page <= 80)
            {
                std::string body;
                const std::string url = "https://hh3.gbdev.io/api/search?platform=" + plat +
                                        "&order_by=title&sort=asc&page_elements=10&page=" + std::to_string(page);
                const int st = http_get(url, body, 4 << 20);
                if (st != 200)
                {
                    err = st <= 0 ? "Homebrew Hub not reachable" : "HTTP " + std::to_string(st);
                    break;
                }
                cJSON *root = cJSON_Parse(body.c_str());
                const cJSON *pt = cJSON_GetObjectItemCaseSensitive(root, "page_total");
                if (cJSON_IsNumber(pt))
                    total = pt->valueint;
                std::vector<Entry> got;
                const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "entries");
                for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
                {
                    Entry e;
                    ++seen;
                    if (parse_entry(cJSON_GetArrayItem(arr, i), plat, e))
                        got.push_back(std::move(e));
                }
                cJSON_Delete(root);
                kept += static_cast<int>(got.size());
                {
                    std::lock_guard<std::mutex> lk(mx_);
                    if (gen != gen_)
                        break; // cambiata piattaforma
                    for (Entry &e : got)
                        if (std::none_of(entries_.begin(), entries_.end(), [&](const Entry &o) { return o.slug == e.slug; }))
                            entries_.push_back(std::move(e));
                }
                ++page;
            }
            {
                std::vector<Entry> bi;
                builtin_entries(plat, bi); // v10.02
                std::lock_guard<std::mutex> lk(mx_);
                if (gen == gen_)
                    for (Entry &e : bi)
                        if (std::none_of(entries_.begin(), entries_.end(), [&](const Entry &o) { return o.slug == e.slug; })) entries_.push_back(std::move(e));
            }
            const int mine = user_catalogs(plat, gen); // v8.92: your catalogs, also when Homebrew Hub is not reachable
            if (mine > 0 && !err.empty()) err.clear();
            if (!hub && mine == 0 && entries_.empty()) err = "no game for this console yet: add your catalogs in /data/ps_play/config/homebrew_catalogs.txt";
            PPL_I("hhub", "catalogo %s: %d voci lette, %d giochi validi, %d dai tuoi cataloghi%s%s", plat.c_str(), seen, kept, mine,
                  err.empty() ? "" : ", error: ", err.c_str());
            std::lock_guard<std::mutex> lk(mx_);
            if (gen != gen_)
                continue; // nel frattempo e' stata chiesta un'altra piattaforma
            std::sort(entries_.begin(), entries_.end(),
                      [](const Entry &a, const Entry &b) { return lower(a.title) < lower(b.title); });
            error_ = err;
            if (entries_.empty() && err.empty())
                error_ = "no game available for this platform";
            done_ = true;
            running_ = false;
            return;
        }
    }

    mutable std::mutex mx_;
    std::string platform_, error_;
    std::vector<Entry> entries_;
    bool running_ = false, done_ = false;
    int gen_ = 0;
};

// scarica la ROM (e lo screenshot come copertina) nelle cartelle che l'app scansiona
inline bool install(const Entry &e, const std::string &data_root, std::string &msg, std::string &path_out)
{
    const std::string pl = lower(e.platform); // v8.92
    const std::string sys = pl == "nes" ? "nes" : pl == "md" ? "md" : pl == "sms" ? "sms" : pl == "gg" ? "gg" : pl == "gba" ? "gba"
                          : pl == "a7800" ? "a7800" : pl == "ps1" ? "psx" : "gb"; // v10.02: + Atari 7800, PlayStation
    const std::string src = file_url(e, e.rom); // v10.02: a GitHub ROM resolves here (in the install worker)
    if (src.empty()) { msg = "no ROM in the project's latest release"; return false; }
    std::string base = (e.rom.rfind("gh:", 0) == 0 ? src : e.rom);
    base = base.substr(base.rfind('/') + 1);
    if (const std::size_t q = base.find('?'); q != std::string::npos) base.erase(q);
    for (char &c : base)
        if (c == ':' || c == '\\' || c == '?' || c == '*' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '_';
    const std::string dir = data_root + "/roms/" + sys;
    ::mkdir((data_root + "/roms").c_str(), 0777);
    ::mkdir(dir.c_str(), 0777);
    path_out = dir + "/" + base;
    std::string body;
    int st = http_get(src, body, pl == "ps1" ? (128 << 20) : (16 << 20));
    if (st != 200 || body.size() < 256) // v9.32: second try on Homebrew Hub's own file route
    {
        body.clear();
        st = http_get(hh3_file_url(e, e.rom), body, 16 << 20);
    }
    if (st != 200 || body.size() < 256)
    {
        msg = st <= 0 ? "network unreachable" : "HTTP " + std::to_string(st);
        return false;
    }
    FILE *f = std::fopen(path_out.c_str(), "wb");
    if (!f || std::fwrite(body.data(), 1, body.size(), f) != body.size())
    {
        if (f)
            std::fclose(f);
        msg = "write failed";
        return false;
    }
    std::fclose(f);
    if (!e.shot.empty() && has_ext(e.shot, {".png"}))
    {
        std::string img;
        if (http_get(file_url(e, e.shot), img, 4 << 20) == 200 && img.size() > 64)
        {
            const std::string cdir = data_root + "/covers/" + sys;
            ::mkdir((data_root + "/covers").c_str(), 0777);
            ::mkdir(cdir.c_str(), 0777);
            const std::string stem = base.substr(0, base.rfind('.'));
            if (FILE *c = std::fopen((cdir + "/" + stem + ".png").c_str(), "wb"))
            {
                std::fwrite(img.data(), 1, img.size(), c);
                std::fclose(c);
            }
        }
    }
    PPL_I("hhub", "installato %s (%zu B) -> %s", e.slug.c_str(), body.size(), path_out.c_str());
    msg = std::to_string(body.size() / 1024) + " KB";
    return true;
}

} // namespace hhub
} // namespace psplay
