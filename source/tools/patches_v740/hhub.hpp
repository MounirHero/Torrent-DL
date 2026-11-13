// PS Play Native GL v7.40 - Shop homebrew per gli emulatori: catalogo di Homebrew Hub
// (hh.gbdev.io, archivio comunitario gbdev di giochi homebrew per Game Boy / GBC / NES, API
// pubblica https://hh3.gbdev.io/api). Solo giochi originali (typetag game/homebrew: niente
// "hackrom" di giochi commerciali), con ROM giocabile; licenza mostrata quando dichiarata.
#pragma once

#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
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
inline std::string file_url(const Entry &e, const std::string &file)
{
    return "https://hh3.gbdev.io/api/entry/" + enc_path(e.slug) + "/" + enc_path(file);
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
    const bool nes = lower(platform) == "nes";
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(x, "files");
    for (int i = 0; cJSON_IsArray(files) && i < cJSON_GetArraySize(files); ++i)
    {
        const cJSON *f = cJSON_GetArrayItem(files, i);
        const std::string fn = js(f, "filename");
        const bool rom = nes ? has_ext(fn, {".nes"}) : has_ext(fn, {".gb", ".gbc", ".cgb"});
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
            e.shot = s->valuestring;
            break;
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
            while (page <= total && page <= 80)
            {
                std::string body;
                const std::string url = "https://hh3.gbdev.io/api/search?platform=" + plat +
                                        "&order_by=title&sort=asc&page_elements=10&page=" + std::to_string(page);
                const int st = http_get(url, body, 4 << 20);
                if (st != 200)
                {
                    err = st <= 0 ? "Homebrew Hub non raggiungibile" : "HTTP " + std::to_string(st);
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
            PPL_I("hhub", "catalogo %s: %d voci lette, %d giochi validi%s%s", plat.c_str(), seen, kept,
                  err.empty() ? "" : ", errore: ", err.c_str());
            std::lock_guard<std::mutex> lk(mx_);
            if (gen != gen_)
                continue; // nel frattempo e' stata chiesta un'altra piattaforma
            std::sort(entries_.begin(), entries_.end(),
                      [](const Entry &a, const Entry &b) { return lower(a.title) < lower(b.title); });
            error_ = err;
            if (entries_.empty() && err.empty())
                error_ = "nessun gioco disponibile per questa piattaforma";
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
    const bool nes = lower(e.platform) == "nes";
    const std::string sys = nes ? "nes" : "gb";
    std::string base = e.rom.substr(e.rom.rfind('/') + 1);
    for (char &c : base)
        if (c == ':' || c == '\\' || c == '?' || c == '*' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '_';
    const std::string dir = data_root + "/roms/" + sys;
    ::mkdir((data_root + "/roms").c_str(), 0777);
    ::mkdir(dir.c_str(), 0777);
    path_out = dir + "/" + base;
    std::string body;
    const int st = http_get(file_url(e, e.rom), body, 16 << 20);
    if (st != 200 || body.size() < 256)
    {
        msg = st <= 0 ? "rete non raggiungibile" : "HTTP " + std::to_string(st);
        return false;
    }
    FILE *f = std::fopen(path_out.c_str(), "wb");
    if (!f || std::fwrite(body.data(), 1, body.size(), f) != body.size())
    {
        if (f)
            std::fclose(f);
        msg = "scrittura non riuscita";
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
