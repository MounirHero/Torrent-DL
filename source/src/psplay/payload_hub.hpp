// PS Play Native GL v7.12 - Payload Hub: logica portata dall'ELF PS Play 3.0
// (psplay_ui_shared.inc "PAYLOAD MANAGER" / "PAYLOAD STORE v2", main.c pp_payload_send /
// pp_payload_scan_lan, loop_main.inc autoloader), separata dall'interfaccia.
//
//  - libreria: scansione ricorsiva di <root>/payloads (profondita' 5) con gli stessi filtri
//    dell'ELF (eboot, core dei player Blu-ray, SAVEFILE, dump...), ordinata per nome
//  - catalogo: statico incorporato (psplay_pmstore_static.h dell'ELF, 103 voci con versione
//    e SHA-256) + catalogo online "AIO Store" nexgen999 in cache; unione per nome file
//    (l'online vince su versione e URL), ordinato per categoria e nome
//  - DB versioni installate: <root>/payloads/store_db.json, stesso formato dell'ELF
//  - download nella cartella payloads col nome dichiarato dal catalogo, verifica SHA-256
//    prima di installare (mismatch = file scartato), badge aggiornamento, "aggiorna tutti"
//  - coda di invio con ritardo, salvata in <root>/payloads/config.txt (formato ELF:
//    delay=N / payload=percorso), invio in sequenza; test del loader; ricerca in LAN
// Tutte le operazioni di rete/disco girano su un thread; poll() dal thread UI.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "mbedtls/sha256.h"
#include "ppcore/cJSON.h"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <arpa/inet.h>
#include <netinet/in.h>

namespace psplay
{
namespace pmstatic
{
typedef struct
{
    const char *name;
    const char *desc;
    const char *url;
    const char *file;
    const char *cat;
    const char *ver;
    const char *chk;
} PmStoreEntry;
#include "ppcore/psplay_pmstore_static.h" // importato invariato dall'ELF
} // namespace pmstatic

struct PmItem
{
    std::string name, desc, url, file, cat, ver, chk;
    std::string dev; // v9.01: who made it (catalog field, else the GitHub owner in the URL)
    std::string avatar; // v9.13: GitHub picture of the source owner, or empty
    std::string repo;   // v9.21: who hosts the file when that is not the author (credited as "repo")
};
// v9.01: the GitHub owner in a download URL ("" when it is not a GitHub address)
// v9.21: accounts that host other people's files (mirrors / repacks): credited as repository, never as author
inline bool pm_is_repo_host(const std::string &owner)
{
    std::string o = owner;
    for (char &c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o == "nexgen999";
}
// v9.21: URLs inside nexgen999's HOSTING repositories (mirror site, evoX-CoreOS, the PKG repo): other people's files
inline bool pm_is_host_url(const std::string &url)
{
    std::string u = url;
    for (char &c : u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *h : {"nexgen999.github.io", "github.com/nexgen999/evox-coreos", "githubusercontent.com/nexgen999/evox-coreos",
                          "github.com/nexgen999/evox_ps5pkg_private"})
        if (u.find(h) != std::string::npos)
            return true;
    return false;
}
inline std::string pm_dev_from_url(const std::string &u)
{
    auto seg = [&](std::size_t from) {
        const std::size_t e = u.find_first_of("/?#", from);
        return u.substr(from, e == std::string::npos ? std::string::npos : e - from);
    };
    for (const char *host : {"://github.com/", "://www.github.com/", "://raw.githubusercontent.com/", "://objects.githubusercontent.com/github-production-release-asset/"})
    {
        const std::size_t p = u.find(host);
        if (p != std::string::npos && std::string(host).find("objects.") == std::string::npos) return seg(p + std::strlen(host));
    }
    const std::size_t s = u.find("://");
    if (s != std::string::npos)
    {
        const std::string host = seg(s + 3);
        const std::size_t g = host.find(".github.io");
        if (g != std::string::npos && g > 0) return host.substr(0, g);
        // v9.10: other forges - git.<domain> (e.g. git.etawen.dev/earthonion), GitLab, Codeberg: the first path segment
        if (host.rfind("git.", 0) == 0 || host == "gitlab.com" || host == "www.gitlab.com" || host == "codeberg.org")
        {
            const std::size_t o = s + 3 + host.size() + 1;
            if (o < u.size()) return seg(o);
        }
    }
    return "";
}
struct PmLocal
{
    std::string name, path;
    long long size = 0;
};

class PayloadHub
{
  public:
    static constexpr const char *kCatalogUrl =
        "https://nexgen999.github.io/PS5-Super-PLDMGR-Auto-Updater/json/payloads.json";
    static constexpr int kQueueMax = 16; // PP_AUTOLOADER_MAX dell'ELF

    // ---- risultati per la UI ----
    struct Msg
    {
        std::string text;
        bool error = false;
    };

    PayloadHub()
    {
        ::pthread_mutex_init(&mx_, nullptr);
        ::pthread_cond_init(&cv_, nullptr);
    }

    void set_root(const std::string &root)
    {
        if (root == root_)
            return;
        root_ = root;
        dir_ = root + "/payloads";
        db_loaded_ = false;
        ::mkdir(dir_.c_str(), 0755);
        ::mkdir((root + "/cache").c_str(), 0755);
        load_catalog();
        scan_library();
        load_config();
    }
    const std::string &dir() const
    {
        return dir_;
    }

    // ================= libreria =================
    void scan_library()
    {
        lib_.clear();
        scan_rec(dir_, 0);
        std::sort(lib_.begin(), lib_.end(), [](const PmLocal &a, const PmLocal &b) {
            return ::strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
    }
    const std::vector<PmLocal> &library() const
    {
        return lib_;
    }
    // v1.004: delete a payload file from the library (and from the queue if it was there)
    bool remove_from_library(const std::string &path)
    {
        if (path.empty()) return false;
        queue.erase(std::remove(queue.begin(), queue.end(), path), queue.end());
        const bool ok = ::unlink(path.c_str()) == 0;
        scan_library();
        return ok;
    }

    // ================= catalogo =================
    const std::vector<PmItem> &items() const
    {
        return items_;
    }
    int catalog_state() const // 0 statico, 1 aggiornamento in corso, 2 online, -1 errore
    {
        return cat_state_;
    }
    std::string catalog_cache() const
    {
        return root_ + "/cache/payloads.json";
    }

    // statico + cache online (sincrono: file <= 1 MB)
    void load_catalog()
    {
        std::vector<PmItem> dyn;
        std::string body;
        if (read_file(catalog_cache(), body, 1 << 20))
            parse_catalog(body, dyn);
        items_ = dyn;
        // unione: le voci statiche che l'online non copre restano (per nome file)
        for (const auto &s : pmstatic::g_pm_store)
        {
            bool have = false;
            for (const PmItem &d : dyn)
                if (::strcasecmp(d.file.c_str(), s.file) == 0)
                    have = true;
            if (!have)
                items_.push_back(PmItem{latin1_fix(s.name), latin1_fix(s.desc), s.url, s.file,
                                        latin1_fix(s.cat), s.ver, s.chk});
        }
        std::sort(items_.begin(), items_.end(), [](const PmItem &a, const PmItem &b) {
            const int c = ::strcasecmp(a.cat.c_str(), b.cat.c_str());
            return c != 0 ? c < 0 : ::strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        if (cat_state_ != 1)
            cat_state_ = dyn.empty() ? 0 : 2;
        PPL_I("payload", "catalogo: %zu voci (%zu online, %d incorporate)", items_.size(),
              dyn.size(), static_cast<int>(sizeof(pmstatic::g_pm_store) / sizeof(pmstatic::g_pm_store[0])));
    }

    // scarica il catalogo online (automatico se la cache manca o ha piu' di 24 h)
    void refresh_catalog(bool force)
    {
        struct stat st {};
        const bool fresh = ::stat(catalog_cache().c_str(), &st) == 0 &&
                           ::time(nullptr) - st.st_mtime < 24 * 3600;
        if ((!force && fresh) || cat_state_ == 1)
            return;
        cat_state_ = 1;
        push(Job{Job::catalog, kCatalogUrl, catalog_cache(), "", "", "", "", 0});
    }

    // ================= DB versioni (formato ELF) =================
    std::string installed_ver(const std::string &file)
    {
        load_db();
        for (const DbEntry &e : db_)
            if (::strcasecmp(e.file.c_str(), file.c_str()) == 0)
                return e.ver;
        return "";
    }
    bool installed(int i) const
    {
        if (i < 0 || i >= static_cast<int>(items_.size()))
            return false;
        struct stat st {};
        return ::stat((dir_ + "/" + store_file(items_[static_cast<std::size_t>(i)])).c_str(), &st) == 0 &&
               st.st_size > 0;
    }
    // v1.004: the installed file's path for store item i ("" if not installed)
    std::string installed_path(int i) const
    {
        if (!installed(i)) return "";
        return dir_ + "/" + store_file(items_[static_cast<std::size_t>(i)]);
    }
    // installato dallo store e il catalogo dichiara una versione diversa
    bool update_avail(int i)
    {
        if (!installed(i))
            return false;
        const PmItem &it = items_[static_cast<std::size_t>(i)];
        if (it.ver.empty())
            return false;
        const std::string inst = installed_ver(store_file(it));
        return !inst.empty() && !ver_eq(inst, it.ver);
    }
    int updates_count()
    {
        int n = 0;
        for (int i = 0; i < static_cast<int>(items_.size()); ++i)
            n += update_avail(i) ? 1 : 0;
        return n;
    }
    bool downloading(int i) const
    {
        if (i < 0 || i >= static_cast<int>(items_.size()))
            return false;
        const std::string f = store_file(items_[static_cast<std::size_t>(i)]);
        return std::find(in_flight_.begin(), in_flight_.end(), f) != in_flight_.end();
    }

    bool download(int i)
    {
        if (i < 0 || i >= static_cast<int>(items_.size()) || downloading(i))
            return false;
        const PmItem &it = items_[static_cast<std::size_t>(i)];
        const std::string f = store_file(it);
        in_flight_.push_back(f);
        push(Job{Job::download, it.url, dir_ + "/" + f, it.name, it.ver, it.chk, f, 0});
        return true;
    }
    int update_all()
    {
        int q = 0;
        for (int i = 0; i < static_cast<int>(items_.size()); ++i)
            if (update_avail(i) && download(i))
                ++q;
        return q;
    }

    // ================= coda di invio / autoloader =================
    std::vector<std::string> queue; // percorsi
    int delay_s = 5;

    bool in_queue(const std::string &path) const
    {
        return std::find(queue.begin(), queue.end(), path) != queue.end();
    }
    bool toggle_queue(const std::string &path)
    {
        auto it = std::find(queue.begin(), queue.end(), path);
        if (it != queue.end())
            queue.erase(it);
        else if (static_cast<int>(queue.size()) < kQueueMax)
            queue.push_back(path);
        else
            return false;
        save_config();
        return true;
    }
    void move_up(int i)
    {
        if (i > 0 && i < static_cast<int>(queue.size()))
        {
            std::swap(queue[static_cast<std::size_t>(i)], queue[static_cast<std::size_t>(i - 1)]);
            save_config();
        }
    }
    void remove_at(int i)
    {
        if (i >= 0 && i < static_cast<int>(queue.size()))
        {
            queue.erase(queue.begin() + i);
            save_config();
        }
    }
    void clear_queue()
    {
        queue.clear();
        save_config();
    }
    void save_config()
    {
        const std::string p = dir_ + "/config.txt";
        if (FILE *f = std::fopen((p + ".tmp").c_str(), "wb"))
        {
            std::fprintf(f, "delay=%d\n", delay_s);
            for (const std::string &q : queue)
                std::fprintf(f, "payload=%s\n", q.c_str());
            std::fclose(f);
            std::rename((p + ".tmp").c_str(), p.c_str());
        }
    }
    void load_config()
    {
        queue.clear();
        if (FILE *f = std::fopen((dir_ + "/config.txt").c_str(), "rb"))
        {
            char line[1200];
            while (std::fgets(line, sizeof(line), f))
            {
                std::string l = line;
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
                    l.pop_back();
                if (l.rfind("delay=", 0) == 0)
                    delay_s = std::clamp(std::atoi(l.c_str() + 6), 0, 120);
                else if (l.rfind("payload=", 0) == 0 && static_cast<int>(queue.size()) < kQueueMax)
                {
                    struct stat st {};
                    if (::stat(l.c_str() + 8, &st) == 0)
                        queue.push_back(l.substr(8)); // i file spariti si scartano
                }
            }
            std::fclose(f);
        }
    }

    // invio in sequenza con ritardo (il ritmo lo da' poll())
    void run_queue(const std::string &host, int port)
    {
        if (queue.empty() || running_)
            return;
        running_ = true;
        run_step_ = 0;
        run_host_ = host;
        run_port_ = port;
        next_send_ = 0;
    }
    void stop_queue()
    {
        running_ = false;
    }
    bool queue_running() const
    {
        return running_;
    }
    int queue_step() const
    {
        return run_step_;
    }

    void send(const std::string &path, const std::string &host, int port)
    {
        push(Job{Job::send, host, path, "", "", "", "", port});
    }
    void test_loader(const std::string &host, int port)
    {
        loader_state_ = 2;
        push(Job{Job::test, host, "", "", "", "", "", port});
    }
    int loader_state() const // 0 mai provato, 1 raggiungibile, -1 assente, 2 in prova
    {
        return loader_state_;
    }
    void lan_scan()
    {
        if (scanning_)
            return;
        scanning_ = true;
        push(Job{Job::lan, "", "", "", "", "", "", 9021});
    }
    bool scanning() const
    {
        return scanning_;
    }
    const std::string &lan_found() const
    {
        return lan_found_;
    }

    // dal thread UI ogni frame: applica i risultati, fa avanzare la coda
    std::vector<Msg> poll(double now_s)
    {
        std::vector<Result> rs;
        ::pthread_mutex_lock(&mx_);
        rs.swap(results_);
        ::pthread_mutex_unlock(&mx_);
        std::vector<Msg> out;
        bool rescan = false;
        for (Result &r : rs)
        {
            switch (r.kind)
            {
            case Job::catalog:
                cat_state_ = r.ok ? 2 : -1;
                if (r.ok)
                    load_catalog();
                out.push_back({r.ok ? "Catalog updated: " + std::to_string(items_.size()) + " payload"
                                    : "Online catalog not reachable: keeping the built-in one",
                               !r.ok});
                break;
            case Job::download:
            {
                in_flight_.erase(std::remove(in_flight_.begin(), in_flight_.end(), r.file), in_flight_.end());
                if (r.ok)
                {
                    const bool update = !installed_ver(r.file).empty();
                    db_upsert(r.file, r.name, r.ver);
                    rescan = true;
                    out.push_back({r.name + (update ? " aggiornato" : " installed") +
                                       (r.ver.empty() ? "" : " (v" + r.ver + ")"),
                                   false});
                }
                else
                    out.push_back({r.name + ": " + r.text, true});
                break;
            }
            case Job::send:
                out.push_back({r.text, !r.ok});
                break;
            case Job::test:
                loader_state_ = r.ok ? 1 : -1;
                out.push_back({r.text, !r.ok});
                break;
            case Job::lan:
                scanning_ = false;
                if (r.ok)
                    lan_found_ = r.text;
                out.push_back({r.ok ? "PS5 trovata in LAN: " + r.text : "No PS5 with a :9021 loader on the LAN",
                               !r.ok});
                break;
            }
        }
        if (rescan)
            scan_library();
        if (running_ && now_s >= next_send_)
        {
            if (run_step_ < static_cast<int>(queue.size()))
            {
                const std::string &p = queue[static_cast<std::size_t>(run_step_)];
                send(p, run_host_, run_port_);
                out.push_back({"Queue " + std::to_string(run_step_ + 1) + "/" + std::to_string(queue.size()) +
                                   ": invio " + p.substr(p.rfind('/') + 1),
                               false});
                ++run_step_;
                next_send_ = now_s + delay_s;
            }
            else
            {
                running_ = false;
                out.push_back({"Queue done: every payload sent", false});
            }
        }
        return out;
    }

    // nome file salvato: quello del catalogo, con .elf se manca l'estensione (come l'ELF)
    static std::string store_file(const PmItem &it)
    {
        std::string f = it.file;
        if (f.empty())
        {
            const std::size_t sl = it.url.rfind('/');
            f = sl == std::string::npos ? "payload.elf" : it.url.substr(sl + 1);
        }
        if (!has_payload_ext(f))
            f += ".elf";
        return f;
    }

    // confronto versioni dell'ELF (pm_ver_eq): 'v' iniziale e separatori .-_ ignorati,
    // segmenti numerici per valore (1.10 > 1.9), testo senza maiuscole
    static bool ver_eq(const std::string &as, const std::string &bs)
    {
        const char *a = as.c_str(), *b = bs.c_str();
        while (*a == 'v' || *a == 'V')
            ++a;
        while (*b == 'v' || *b == 'V')
            ++b;
        for (;;)
        {
            while (*a == '.' || *a == '-' || *a == '_' || *a == ' ')
                ++a;
            while (*b == '.' || *b == '-' || *b == '_' || *b == ' ')
                ++b;
            if (!*a && !*b)
                return true;
            if (!*a || !*b)
                return false;
            long na = 0, nb = 0;
            bool da = false, db = false;
            while (std::isdigit(static_cast<unsigned char>(*a)))
            {
                na = na * 10 + (*a++ - '0');
                da = true;
            }
            while (std::isdigit(static_cast<unsigned char>(*b)))
            {
                nb = nb * 10 + (*b++ - '0');
                db = true;
            }
            if (da && db)
            {
                if (na != nb)
                    return false;
                continue;
            }
            if (da != db)
                return false;
            if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
                return false;
            ++a;
            ++b;
        }
    }

    static std::string sha256_hex(const std::string &data)
    {
        unsigned char dg[32];
        mbedtls_sha256_context c;
        mbedtls_sha256_init(&c);
        mbedtls_sha256_starts_ret(&c, 0);
        mbedtls_sha256_update_ret(&c, reinterpret_cast<const unsigned char *>(data.data()), data.size());
        mbedtls_sha256_finish_ret(&c, dg);
        mbedtls_sha256_free(&c);
        char hex[65];
        for (int i = 0; i < 32; ++i)
            std::snprintf(hex + i * 2, 3, "%02x", dg[i]);
        return std::string(hex, 64);
    }

    // il catalogo statico dell'ELF ha descrizioni Latin-1: in UTF-8 per i font
    static std::string latin1_fix(const char *s)
    {
        std::string in = s ? s : "";
        // gia' UTF-8 valido? allora resta com'e'
        bool valid = true;
        for (std::size_t i = 0; i < in.size() && valid;)
        {
            const unsigned char c = static_cast<unsigned char>(in[i]);
            const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
            if (!n || i + n > in.size())
                valid = false;
            for (int k = 1; valid && k < n; ++k)
                valid = (static_cast<unsigned char>(in[i + k]) & 0xC0) == 0x80;
            i += n ? n : 1;
        }
        if (valid)
            return in;
        std::string out;
        for (unsigned char c : in)
        {
            if (c < 0x80)
                out += static_cast<char>(c);
            else
            {
                out += static_cast<char>(0xC0 | (c >> 6));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        return out;
    }

    static bool parse_catalog(const std::string &body, std::vector<PmItem> &out)
    {
        cJSON *root = cJSON_Parse(body.c_str());
        cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "payloads") : nullptr;
        auto js = [](cJSON *o, const char *k) -> std::string {
            cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
            return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
        };
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && out.size() < 400; ++i)
        {
            cJSON *it = cJSON_GetArrayItem(arr, i);
            PmItem p;
            p.name = js(it, "name");
            p.url = js(it, "url");
            if (p.name.empty() || p.url.empty())
                continue;
            p.file = js(it, "filename");
            if (p.file.empty())
            {
                const std::size_t sl = p.url.rfind('/');
                p.file = sl == std::string::npos ? "payload.elf" : p.url.substr(sl + 1);
            }
            p.desc = js(it, "description");
            p.cat = js(it, "category");
            { // v9.10: no game stores (category "freeshop", or a file under payloads/ps5_freeshop/)
                std::string lc = p.cat + " " + js(it, "local_path");
                for (char &ch : lc) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lc.find("freeshop") != std::string::npos) continue;
            }
            p.ver = js(it, "version");
            p.chk = js(it, "checksum");
            for (const char *k : {"author", "developer", "dev"}) // v9.01
                if (p.dev.empty()) p.dev = js(it, k);
            { // v9.10 the author's release page, then the download URL; v9.21 never a hosting repository
                const std::string src = js(it, "source");
                if (p.dev.empty() && !pm_is_host_url(src)) p.dev = pm_dev_from_url(src);
                if (p.dev.empty() && !pm_is_host_url(p.url)) p.dev = pm_dev_from_url(p.url);
                if (pm_is_host_url(src) || pm_is_host_url(p.url)) p.repo = "nexgen999";
                if (p.repo == p.dev) p.repo.clear();
            }
            { // v9.13: the owner's GitHub picture, only when the source (or the file) is on GitHub
                const std::string src = js(it, "source");
                const std::string &u = !src.empty() && !pm_dev_from_url(src).empty() ? src : p.url;
                const std::string own = pm_dev_from_url(u);
                if (!own.empty() && !pm_is_host_url(u) && // v9.21: no host picture
                    (u.find("github.com/") != std::string::npos || u.find(".github.io") != std::string::npos ||
                                     u.find("githubusercontent.com/") != std::string::npos))
                    p.avatar = "https://github.com/" + own + ".png?size=64"; // v10.01: 302 is fine; 404 tracked by CoverCache
                // v9.68: file on a mirror (or no source): the author's own GitHub account, when the author field is a
                // plausible GitHub user name (first word of "name & other", without "@")
                if (p.avatar.empty() && !p.dev.empty())
                {
                    std::string d = p.dev;
                    const std::size_t cut = d.find_first_of(" ,&/(");
                    if (cut != std::string::npos) d.resize(cut);
                    if (!d.empty() && d[0] == '@') d.erase(0, 1);
                    bool ok = d.size() >= 2 && d.size() <= 39 && d != "nexgen999";
                    for (char ch : d) if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_')) ok = false;
                    if (ok) p.avatar = "https://github.com/" + d + ".png?size=64"; // v10.01
                }
            }
            out.push_back(std::move(p));
        }
        cJSON_Delete(root);
        return !out.empty();
    }

    static bool has_payload_ext(const std::string &n)
    {
        return n.size() >= 4 && (::strcasecmp(n.c_str() + n.size() - 4, ".elf") == 0 ||
                                 ::strcasecmp(n.c_str() + n.size() - 4, ".bin") == 0);
    }

  private:
    struct Job
    {
        enum Kind
        {
            catalog,
            download,
            send,
            test,
            lan
        } kind;
        std::string a, b, name, ver, chk, file; // url/host, percorso/cache, ...
        int port;
    };
    struct Result
    {
        Job::Kind kind;
        bool ok;
        std::string text, file, name, ver;
    };
    struct DbEntry
    {
        std::string file, name, ver;
        long long ts = 0;
    };

    void scan_rec(const std::string &dir, int depth)
    {
        if (depth > 5 || lib_.size() >= 256)
            return;
        DIR *d = ::opendir(dir.c_str());
        if (!d)
            return;
        static const char *kSkip[] = {"util.elf", "playtime.bin", "_tmp_dec.bin", "eboot.bin",
                                      "eboot.elf", "BdmvPlayerCore.elf", "BdvdPlayerCore.elf",
                                      "UHDBdPlayerCore.elf", "citroncore.elf"};
        while (dirent *e = ::readdir(d))
        {
            const char *n = e->d_name;
            if (n[0] == '.' || !::strcasecmp(n, "dump") || !::strncasecmp(n, "SAVEFILE", 8))
                continue;
            bool skip = false;
            for (const char *s : kSkip)
                skip |= ::strcasecmp(n, s) == 0;
            if (skip)
                continue;
            const std::string p = dir + "/" + n;
            struct stat st {};
            if (::stat(p.c_str(), &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode))
                scan_rec(p, depth + 1);
            else if (has_payload_ext(n))
                lib_.push_back(PmLocal{n, p, static_cast<long long>(st.st_size)});
        }
        ::closedir(d);
    }

    static bool read_file(const std::string &p, std::string &out, long cap)
    {
        FILE *f = std::fopen(p.c_str(), "rb");
        if (!f)
            return false;
        char buf[16384];
        std::size_t n;
        out.clear();
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && static_cast<long>(out.size()) < cap)
            out.append(buf, n);
        std::fclose(f);
        return !out.empty();
    }
    static bool write_atomic(const std::string &p, const std::string &data)
    {
        const std::string tmp = p + ".part";
        FILE *f = std::fopen(tmp.c_str(), "wb");
        if (!f)
            return false;
        const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
        std::fclose(f);
        if (!ok || std::rename(tmp.c_str(), p.c_str()) != 0)
        {
            std::remove(tmp.c_str());
            return false;
        }
        return true;
    }

    void load_db()
    {
        if (db_loaded_)
            return;
        db_loaded_ = true;
        db_.clear();
        std::string body;
        if (!read_file(dir_ + "/store_db.json", body, 256 * 1024))
            return;
        cJSON *root = cJSON_Parse(body.c_str());
        cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : nullptr;
        for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
        {
            cJSON *it = cJSON_GetArrayItem(arr, i);
            cJSON *f = cJSON_GetObjectItemCaseSensitive(it, "file");
            if (!cJSON_IsString(f) || !f->valuestring[0])
                continue;
            DbEntry e;
            e.file = f->valuestring;
            cJSON *n = cJSON_GetObjectItemCaseSensitive(it, "name");
            cJSON *v = cJSON_GetObjectItemCaseSensitive(it, "ver");
            cJSON *t = cJSON_GetObjectItemCaseSensitive(it, "ts");
            if (cJSON_IsString(n))
                e.name = n->valuestring;
            if (cJSON_IsString(v))
                e.ver = v->valuestring;
            if (cJSON_IsNumber(t))
                e.ts = static_cast<long long>(t->valuedouble);
            db_.push_back(std::move(e));
        }
        cJSON_Delete(root);
    }
    void db_upsert(const std::string &file, const std::string &name, const std::string &ver)
    {
        load_db();
        DbEntry *e = nullptr;
        for (DbEntry &x : db_)
            if (::strcasecmp(x.file.c_str(), file.c_str()) == 0)
                e = &x;
        if (!e)
        {
            db_.push_back(DbEntry{file, "", "", 0});
            e = &db_.back();
        }
        e->name = name;
        e->ver = ver;
        e->ts = static_cast<long long>(::time(nullptr));
        // JSON scritto con cJSON (l'ELF usava fprintf senza escape: nomi con " lo rompevano)
        cJSON *root = cJSON_CreateObject();
        cJSON *arr = cJSON_AddArrayToObject(root, "items");
        for (const DbEntry &x : db_)
        {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "file", x.file.c_str());
            cJSON_AddStringToObject(o, "name", x.name.c_str());
            cJSON_AddStringToObject(o, "ver", x.ver.c_str());
            cJSON_AddNumberToObject(o, "ts", static_cast<double>(x.ts));
            cJSON_AddItemToArray(arr, o);
        }
        char *txt = cJSON_PrintUnformatted(root);
        if (txt)
        {
            write_atomic(dir_ + "/store_db.json", txt);
            cJSON_free(txt);
        }
        cJSON_Delete(root);
    }

    // ---- thread di lavoro ----
    void push(Job j)
    {
        if (!started_)
        {
            started_ = true;
            spawn_worker("payload_hub", &PayloadHub::thread_main, this);
        }
        ::pthread_mutex_lock(&mx_);
        jobs_.push_back(std::move(j));
        ::pthread_cond_signal(&cv_);
        ::pthread_mutex_unlock(&mx_);
    }
    static void *thread_main(void *self)
    {
        static_cast<PayloadHub *>(self)->run();
        return nullptr;
    }
    void run()
    {
        for (;;)
        {
            ::pthread_mutex_lock(&mx_);
            while (jobs_.empty())
                ::pthread_cond_wait(&cv_, &mx_);
            Job j = jobs_.front();
            jobs_.pop_front();
            ::pthread_mutex_unlock(&mx_);
            Result r{j.kind, false, {}, j.file, j.name, j.ver};
            switch (j.kind)
            {
            case Job::catalog:
            {
                std::string body;
                std::vector<PmItem> test;
                r.ok = http_get(j.a, body, 2 << 20) == 200 && parse_catalog(body, test) &&
                       write_atomic(j.b, body);
                break;
            }
            case Job::download:
            {
                std::string body;
                ::pthread_mutex_lock(&mx_);
                prog_file_ = j.name.empty() ? j.file : j.name; // v7.29: avanzamento
                ::pthread_mutex_unlock(&mx_);
                prog_.done = 0;
                prog_.total = 0;
                prog_on_ = true;
                g_http_prog = &prog_;
                const int st = http_get(j.a, body, 64 << 20);
                g_http_prog = nullptr;
                prog_on_ = false;
                if (st != 200 || body.empty())
                    r.text = st <= 0 ? "download failed (network)" : "download failed (HTTP " + std::to_string(st) + ")";
                else if (!j.chk.empty() && ::strcasecmp(sha256_hex(body).c_str(), j.chk.c_str()) != 0)
                {
                    r.text = "wrong SHA-256 checksum: file discarded";
                    PPL_W("payload", "checksum errato per %s", j.file.c_str());
                }
                else if (!write_atomic(j.b, body))
                    r.text = "write failed";
                else
                    r.ok = true;
                PPL_I("payload", "download %s: %s (%zu B)", j.file.c_str(), r.ok ? "ok" : r.text.c_str(),
                      body.size());
                break;
            }
            case Job::send:
            {
                const std::string name = j.b.substr(j.b.rfind('/') + 1);
                r.ok = tcp_send_file(j.a, j.port, j.b.c_str());
                r.text = r.ok ? "Sent " + name + " to " + j.a + ":" + std::to_string(j.port)
                              : "Sending " + name + " failed: no loader on " + j.a + ":" +
                                    std::to_string(j.port);
                PPL_I("payload", "invio %s -> %s:%d %s", name.c_str(), j.a.c_str(), j.port, r.ok ? "ok" : "FALLITO");
                break;
            }
            case Job::test:
            {
                const int fd = tcp_connect(j.a, j.port, 2);
                r.ok = fd >= 0;
                if (fd >= 0)
                    ::close(fd);
                r.text = r.ok ? "Loader reachable on " + j.a + ":" + std::to_string(j.port)
                              : "No loader listening on " + j.a + ":" + std::to_string(j.port);
                break;
            }
            case Job::lan:
                r.ok = scan_lan(r.text);
                break;
            }
            ::pthread_mutex_lock(&mx_);
            results_.push_back(std::move(r));
            ::pthread_mutex_unlock(&mx_);
        }
    }

    // come pp_payload_scan_lan dell'ELF, ma prima la sottorete della console stessa e
    // senza fermarsi su se stessa
    bool scan_lan(std::string &found)
    {
        std::vector<std::string> bases;
        const std::string me = own_ip_;
        if (!me.empty() && me.rfind('.') != std::string::npos)
            bases.push_back(me.substr(0, me.rfind('.') + 1));
        for (const char *b : {"192.168.1.", "192.168.0.", "10.0.0."})
            if (std::find(bases.begin(), bases.end(), b) == bases.end())
                bases.push_back(b);
        for (const std::string &base : bases)
            for (int i = 2; i < 255; ++i)
            {
                const std::string ip = base + std::to_string(i);
                if (ip == me)
                    continue;
                const int s = ::socket(AF_INET, SOCK_STREAM, 0);
                if (s < 0)
                    continue;
                sockaddr_in a {};
                a.sin_family = AF_INET;
                a.sin_port = htons(9021);
                ::inet_pton(AF_INET, ip.c_str(), &a.sin_addr);
                ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL, 0) | O_NONBLOCK);
                bool ok = false;
                if (::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0)
                    ok = true;
                else if (errno == EINPROGRESS)
                {
                    fd_set w;
                    FD_ZERO(&w);
                    FD_SET(s, &w);
                    timeval tv{0, 50000};
                    if (::select(s + 1, nullptr, &w, nullptr, &tv) > 0)
                    {
                        int err = 0;
                        socklen_t len = sizeof(err);
                        ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                        ok = err == 0;
                    }
                }
                ::close(s);
                if (ok)
                {
                    found = ip;
                    return true;
                }
            }
        return false;
    }

  public:
    std::string own_ip_; // impostato dalla UI (WebPanel::local_ip)

  private:
    std::string root_, dir_;
    std::vector<PmLocal> lib_;
    std::vector<PmItem> items_;
    std::vector<DbEntry> db_;
    bool db_loaded_ = false;
    int cat_state_ = 0, loader_state_ = 0;
    std::vector<std::string> in_flight_;
    bool running_ = false, scanning_ = false, started_ = false;
    int run_step_ = 0, run_port_ = 9021;
    std::string run_host_ = "127.0.0.1", lan_found_;
    double next_send_ = 0;
    pthread_mutex_t mx_;
    // v7.29: avanzamento del download in corso
    HttpProgress prog_;
    std::atomic<bool> prog_on_{false};
    std::string prog_file_;

  public:
    bool download_progress(std::string &file, long long &done, long long &total)
    {
        if (!prog_on_.load())
            return false;
        ::pthread_mutex_lock(&mx_);
        file = prog_file_;
        ::pthread_mutex_unlock(&mx_);
        done = prog_.done.load();
        total = prog_.total.load();
        return true;
    }

  private:
    pthread_cond_t cv_;
    std::deque<Job> jobs_;
    std::vector<Result> results_;
};

} // namespace psplay
