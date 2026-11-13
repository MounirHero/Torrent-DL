// PS Play Native GL v7.10 - cache copertine asincrona.
//
// Perche': load_cover() della v5-v7.9 apriva il file a ogni frame per ogni copertina
// visibile, decodificava sul main thread a piena risoluzione, non liberava mai le
// texture e segnava per sempre "non decodificabile" una copertina letta mentre era
// ancora in scrittura. Qui:
//   - disco: stessa cartella e stessi nomi della cache precedente (<root>/covers/%08x.img,
//     FNV-1a dell'URL), quindi le copertine gia' scaricate vengono riusate; scrittura
//     atomica (.part + rename); al massimo kDiskMax file, i piu' vecchi vengono rimossi
//   - due thread scaricano e decodificano; le richieste visibili passano davanti
//     (LIFO), i prefetch in coda; coda limitata
//   - immagini ridotte a kMaxSide pixel prima del caricamento in GPU
//   - main thread: al massimo `uploads` texture per frame (niente scatti), LRU con
//     limite kMaxTextures; i fallimenti si ritentano dopo 2 minuti
// Solo texture()/prefetch()/pump()/set_root() vanno chiamati dal thread UI.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ppcore/pp_prio.h"
#include "psplay/image.hpp"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"
#include "zlib/zlib.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <unordered_set>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <cctype>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace psplay
{

class CoverCache
{
  public:
    static constexpr int kMaxSide = 360;      // la cella dello shop e' ~290 px
    static constexpr int kMaxSideHd = 1280;   // v7.71: artwork a schermo intero
    static constexpr std::size_t kMaxHd = 4;  // v7.71: al massimo 4 immagini grandi in GPU
    static constexpr std::size_t kMaxTextures = 480; // v1.005: +80 headroom for the now-protected UI icons (sysicons/iconpacks)
    static constexpr std::size_t kMaxQueue = 240;
    static constexpr int kDiskMax = 5000, kDiskKeep = 4000;
    static constexpr long long kDiskMaxBytes = 512LL << 20; // v8.80

    static CoverCache &get()
    {
        static CoverCache c;
        return c;
    }

    // cartella dati corrente (data_root()): chiamare dal thread UI quando cambia
    void set_root(const std::string &root)
    {
        if (root == root_)
            return;
        root_ = root;
        root_net_ = root; // v8.80: read by the net workers under mx_
        ::mkdir((root_ + "/covers").c_str(), 0755);
        ::mkdir((root_ + "/thumbs").c_str(), 0755); // v7.68: miniature delle foto locali
        lock();
        trim_dir_ = root_ + "/covers";
        unlock();
        start();
        ::pthread_cond_broadcast(&cv_);
    }

    // texture pronta (0 se non ancora); alla prima richiesta la mette in coda davanti
    // v7.53: come texture(), ma NON chiede il download: serve dove una richiesta di rete
    // bloccherebbe il thread dell'interfaccia (vedi watchdog: GET sul main thread)
    std::uint32_t texture_if_ready(const std::string &url)
    {
        if (url.empty())
            return 0;
        lock();
        const auto it = map_.find(url);
        const std::uint32_t t = (it != map_.end() && it->second.state == State::ready) ? it->second.tex : 0;
        unlock();
        return t;
    }

    // v7.71: versione grande (sfondi). Chiave "hd|<url>", stesso file su disco.
    std::uint32_t texture_hd(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        return url.empty() ? 0 : texture("hd|" + url, w, h);
    }
    // v7.82: la versione HD solo se gia' pronta (non mette in coda, non blocca).
    std::uint32_t texture_hd_if_ready(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        if (url.empty())
            return 0;
        lock();
        const auto it = map_.find("hd|" + url);
        std::uint32_t t = 0;
        if (it != map_.end() && it->second.state == State::ready)
        {
            t = it->second.tex;
            if (w) *w = it->second.w;
            if (h) *h = it->second.h;
            it->second.last_use = frame_; // non farla sfrattare mentre e' in uso
        }
        unlock();
        return t;
    }
    // v9.56: same as the HD calls, for "4k|" (decoded up to 3840 px: wallpapers in original quality)
    std::uint32_t texture_4k_if_ready(const std::string &url)
    {
        if (url.empty()) return 0;
        lock();
        const auto it = map_.find("4k|" + url);
        std::uint32_t t = 0;
        if (it != map_.end() && it->second.state == State::ready) { t = it->second.tex; it->second.last_use = frame_; }
        unlock();
        return t;
    }
    void request_4k(const std::string &url)
    {
        if (url.empty()) return;
        const std::string key = "4k|" + url;
        lock();
        Entry &e = map_[key];
        e.last_use = frame_;
        if (e.state == State::none || e.state == State::failed) request_locked(key, e, true);
        unlock();
    }
    // v7.82: assicura che l'HD sia in coda (una volta), senza restituire nulla.
    void request_hd(const std::string &url)
    {
        if (url.empty())
            return;
        if (!hd_seen_)
            hd_seen_ = true;
        const std::string key = "hd|" + url;
        lock();
        Entry &e = map_[key];
        e.last_use = frame_;
        if (e.state == State::none || e.state == State::failed)
            request_locked(key, e, true);
        unlock();
    }
    bool hd_seen_ = false; // v7.71: almeno una richiesta HD (serve il controllo del tetto)
    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        if (!hd_seen_ && (url.rfind("hd|", 0) == 0 || url.rfind("4k|", 0) == 0)) // v10.02
            hd_seen_ = true;
        if (url.empty())
            return 0;
        lock();
        Entry &e = map_[url];
        e.last_use = frame_;
        std::uint32_t tex = 0;
        if (e.state == State::ready)
        {
            tex = e.tex;
            if (w)
                *w = e.w;
            if (h)
                *h = e.h;
        }
        else
            request_locked(url, e, true);
        unlock();
        return tex;
    }

    // v7.32: riscaldamento su disco (bassa priorita', nessuna decodifica). Se reset, la coda
    // precedente si svuota (nuovo catalogo: le sue copertine passano davanti).
    void warm(const std::vector<std::string> &urls, bool reset)
    {
        lock();
        if (reset)
            warm_.clear();
        for (const std::string &u : urls)
        {
            if (u.empty() || u.rfind("http", 0) != 0 || warm_.size() >= 30000)
                continue;
            if (!warm_seen_.insert(u).second)
                continue;
            warm_.push_back(u);
        }
        if (warm_seen_.size() > 60000)
            warm_seen_.clear();
        ::pthread_cond_broadcast(&cv_);
        unlock();
    }
    std::size_t warm_pending()
    {
        lock();
        const std::size_t n = warm_.size();
        unlock();
        return n;
    }

    // v8.80: download a cover to the disk cache ahead of time (next page); the decoding happens later, from disk
    void prefetch_disk(const std::string &url)
    {
        if (url.rfind("http", 0) != 0) return;
        ::pthread_mutex_lock(&mx_);
        if (net_seen_.insert(url).second)
        {
            net_q_.push_back(url);
            while (net_q_.size() > 400) { net_seen_.erase(net_q_.front()); net_q_.pop_front(); }
            ::pthread_cond_broadcast(&cv_);
        }
        ::pthread_mutex_unlock(&mx_);
    }
    // v10.00: the background work (warming the disk cache, fetching ahead from the network) waits while a page that
    // needs the whole console is open (the browser); the covers actually on screen still load
    void set_background_paused(bool p)
    {
        if (bg_paused_.exchange(p) == p) return;
        if (!p) { ::pthread_mutex_lock(&mx_); ::pthread_cond_broadcast(&cv_); ::pthread_mutex_unlock(&mx_); }
    }
    std::atomic<bool> bg_paused_{false};
    void prefetch(const std::string &url)
    {
        if (url.empty())
            return;
        lock();
        auto it = map_.find(url);
        if (it == map_.end())
            request_locked(url, map_[url], false);
        else if (it->second.state == State::none || it->second.state == State::failed)
            request_locked(url, it->second, false);
        unlock();
    }

    // una volta per frame dal thread UI: carica in GPU le immagini pronte, libera le vecchie
    void pump(int uploads = 2)
    {
        ++frame_;
        std::vector<std::pair<std::string, Entry *>> todo;
        lock();
        std::size_t bytes = 0; // v9.32: also a byte budget - 3 full-screen (1280 px) images in one frame froze the UI
        for (auto &kv : map_)
            if (kv.second.state == State::decoded && static_cast<int>(todo.size()) < uploads &&
                (todo.empty() || bytes + kv.second.rgba.size() <= (2u << 20)))
            {
                bytes += kv.second.rgba.size();
                todo.push_back({kv.first, &kv.second});
            }
        for (auto &t : todo)
        {
            Entry &e = *t.second;
            GLuint name = 0;
            glGenTextures(1, &name);
            glBindTexture(GL_TEXTURE_2D, name);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, e.w, e.h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                         e.rgba.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            e.tex = name;
            e.state = State::ready;
            std::vector<std::uint8_t>().swap(e.rgba);
            ++textures_;
        }
        if (textures_ > kMaxTextures || hd_seen_)
            evict_locked();
        unlock();
    }

    int textures() const
    {
        return static_cast<int>(textures_);
    }
    int pending()
    {
        lock();
        const int n = static_cast<int>(queue_.size());
        unlock();
        return n;
    }

  private:
    enum class State : std::uint8_t
    {
        none,
        queued,
        working,
        decoded, // RGBA pronto, da caricare in GPU
        ready,
        failed,
    };
    struct Entry
    {
        State state = State::none;
        std::uint32_t tex = 0;
        int w = 0, h = 0;
        std::uint64_t last_use = 0;
        time_t failed_at = 0;
        std::string path; // file su disco, calcolato dal thread UI
        std::vector<std::uint8_t> rgba;
    };

    CoverCache()
    {
        ::pthread_mutex_init(&mx_, nullptr);
        ::pthread_cond_init(&cv_, nullptr);
    }

    void lock()
    {
        ::pthread_mutex_lock(&mx_);
    }
    void unlock()
    {
        ::pthread_mutex_unlock(&mx_);
    }

    static std::string disk_name(const std::string &url)
    {
        std::uint32_t h = 2166136261u; // stessa funzione di cover_path(): cache esistente valida
        const std::string &u0 = url;
        const std::string url_real = u0.rfind("hd|", 0) == 0 ? u0.substr(3) : u0; // v7.71
        for (char c : url_real)
            h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
        char name[32];
        std::snprintf(name, sizeof(name), "/covers/%08x.img", h);
        return name;
    }

    void request_locked(const std::string &url, Entry &e, bool urgent)
    {
        if (e.state == State::failed && ::time(nullptr) - e.failed_at < 120)
            return;
        if (e.state == State::queued && urgent)
        {
            // gia' in coda come prefetch: portala davanti
            auto it = std::find(queue_.begin(), queue_.end(), url);
            if (it != queue_.end() && it != queue_.begin())
            {
                queue_.erase(it);
                queue_.push_front(url);
            }
            return;
        }
        if (e.state != State::none && e.state != State::failed)
            return;
        if (root_.empty())
            return;
        e.path = root_ + disk_name(url);
        e.state = State::queued;
        if (urgent)
            queue_.push_front(url);
        else
            queue_.push_back(url);
        while (queue_.size() > kMaxQueue)
        {
            // si scartano le richieste piu' vecchie (in fondo): torneranno se servono
            auto d = map_.find(queue_.back());
            if (d != map_.end() && d->second.state == State::queued)
                d->second.state = State::none;
            queue_.pop_back();
        }
        ::pthread_cond_signal(&cv_);
    }

    void evict_locked()
    {
        // v1.005b: prefer to evict non-UI textures (covers), but DON'T make UI icons un-evictable - if they were the
        // only thing left, the cache could never get back under the cap and new icons would fail to load (themes showed
        // white squares). So: collect covers first; only if there are none do UI icons become eligible.
        auto is_ui = [](const std::string &k) {
            return k.find("/sysicons/") != std::string::npos || k.find("/iconpacks/") != std::string::npos ||
                   k.find("/icons/") != std::string::npos;
        };
        std::vector<std::pair<std::uint64_t, std::string>> ready, ui_ready;
        for (auto &kv : map_)
            if (kv.second.state == State::ready && kv.second.last_use + 2 < frame_)
            {
                if (is_ui(kv.first)) ui_ready.push_back({kv.second.last_use, kv.first});
                else ready.push_back({kv.second.last_use, kv.first});
            }
        if (ready.empty()) ready.swap(ui_ready); // nothing else to free: allow UI icons rather than overflow
        std::sort(ready.begin(), ready.end());
        std::size_t drop = textures_ > kMaxTextures ? textures_ - kMaxTextures + 20 : 0;
        for (std::size_t i = 0; i < ready.size() && drop > 0; ++i, --drop)
        {
            auto it = map_.find(ready[i].second);
            GLuint name = it->second.tex;
            if (name)
                glDeleteTextures(1, &name);
            map_.erase(it); // dal disco tornera' in pochi millisecondi
            --textures_;
        }
        // v7.71: le immagini grandi hanno un tetto loro (4 MB l'una a 1280 px)
        std::vector<std::pair<std::uint64_t, std::string>> hds;
        for (auto &kv : map_)
            if (kv.second.state == State::ready && (kv.first.rfind("hd|", 0) == 0 || kv.first.rfind("4k|", 0) == 0)) // v10.02: 4k too (reader pages)
                hds.push_back({kv.second.last_use, kv.first});
        if (hds.size() > kMaxHd)
        {
            std::sort(hds.begin(), hds.end());
            for (std::size_t i = 0; i + kMaxHd < hds.size(); ++i)
            {
                auto it = map_.find(hds[i].second);
                if (it == map_.end() || it->second.last_use + 2 >= frame_)
                    continue; // in uso in questo momento
                GLuint name = it->second.tex;
                if (name)
                    glDeleteTextures(1, &name);
                map_.erase(it);
                --textures_;
            }
        }
    }

    static void *cover_entry(void *self)
    {
        pp_thread_below_ui(); // v8.05: copertine appena sotto l'interfaccia
        return thread_main(self);
    }
    void spawn_cover_worker(const char *name)
    {
        pthread_attr_t a;
        ::pthread_attr_init(&a);
        ::pthread_attr_setstacksize(&a, 4u << 20); // v7.93: 4 MB
        pthread_t th;
        if (::pthread_create(&th, &a, &CoverCache::cover_entry, this) == 0)
            ::pthread_detach(th);
        else
            ::psplay::log::note_worker_failed(name);
        ::pthread_attr_destroy(&a);
    }
    void start()
    {
        if (started_)
            return;
        started_ = true;
        // v7.96: 2 worker (prima 4): meno decodifiche in volata all'avvio, niente picco di
        // instabilita'. Stack 4 MB (v7.93).
        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");
        for (const char *nm : {"cover_net_a", "cover_net_b"}) // v8.80: download-only workers (no decoding)
        {
            pthread_attr_t a;
            ::pthread_attr_init(&a);
            ::pthread_attr_setstacksize(&a, 256 * 1024);
            pthread_t th;
            if (::pthread_create(&th, &a, &CoverCache::net_entry, this) == 0) ::pthread_detach(th);
            else ::psplay::log::note_worker_failed(nm);
            ::pthread_attr_destroy(&a);
        }
    }

    static void *thread_main(void *self)
    {
        static_cast<CoverCache *>(self)->run();
        return nullptr;
    }

    void run()
    {
        for (;;)
        {
            std::string url, path, trim;
            lock();
            while (queue_.empty() && trim_dir_.empty() && (warm_.empty() || bg_paused_.load()))
                ::pthread_cond_wait(&cv_, &mx_);
            if (!trim_dir_.empty())
            {
                trim.swap(trim_dir_);
                unlock();
                trim_disk(trim);
                continue;
            }
            if (queue_.empty()) // v7.32: niente da mostrare -> riscaldamento su disco
            {
                url = warm_.front();
                warm_.pop_front();
                const std::string wpath = root_.empty() ? std::string() : root_ + disk_name(url);
                unlock();
                if (!wpath.empty())
                    fetch(url, wpath);
                continue;
            }
            url = queue_.front();
            queue_.pop_front();
            auto it = map_.find(url);
            if (it == map_.end() || it->second.state != State::queued)
            {
                unlock();
                continue;
            }
            it->second.state = State::working;
            path = it->second.path;
            const std::string root_copy = root_; // v7.68: copiata sotto il lucchetto
            unlock();

            std::vector<std::uint8_t> rgba;
            int w = 0, h = 0;
            // v7.17: i file locali si decodificano direttamente (prima: percorso cache inesistente)
            // v7.71: "hd|<url>" = stessa immagine, ridotta a kMaxSideHd invece che a kMaxSide
            const bool k4 = url.rfind("4k|", 0) == 0; // v9.56: wallpapers at (nearly) original size
            const bool hd = url.rfind("hd|", 0) == 0 || k4;
            const std::string src = hd ? url.substr(3) : url;
            const bool local = src.rfind("http", 0) != 0;
            // v7.68: i file locali passano dalla cache delle miniature (vedi decode_local)
            bool ok;
            if (hd)
            {
                // una decodifica grande alla volta (una 4K occupa ~33 MB prima della riduzione)
                static pthread_mutex_t hd_mx = PTHREAD_MUTEX_INITIALIZER;
                ok = local || fetch(src, path);
                if (ok)
                {
                    ::pthread_mutex_lock(&hd_mx);
                    ok = decode_small(local ? src : path, rgba, w, h, k4 ? 2560 : kMaxSideHd); // v9.63: screen size, 2.2x less memory than 3840
                    ::pthread_mutex_unlock(&hd_mx);
                }
            }
            else
                ok = local ? decode_local(src, root_copy, rgba, w, h)
                           : fetch(src, path) && decode_small(path, rgba, w, h);

            lock();
            it = map_.find(url);
            if (it != map_.end())
            {
                if (ok)
                {
                    it->second.rgba.swap(rgba);
                    it->second.w = w;
                    it->second.h = h;
                    it->second.state = State::decoded;
                }
                else
                {
                    it->second.state = State::failed;
                    it->second.failed_at = ::time(nullptr);
                }
            }
            unlock();
        }
    }

    static bool fetch(const std::string &url, const std::string &path)
    {
        struct stat st {};
        if (::stat(path.c_str(), &st) == 0 && st.st_size >= 100)
            return true; // cache su disco
        if (url.rfind("http", 0) != 0)
            return ::stat(url.c_str(), &st) == 0; // file locale: si decodifica direttamente
        std::string body;
        int code = 0;
        // v1.005 b39: hosts that accept only TLS 1.3 (log #76: uploads.mangadex.org, mbedtls -0x7780) cannot be reached
        // with PS Play's mbedtls 2.28 (no TLS 1.3): their images come through the wsrv.nl image proxy, remembered per host.
        static std::mutex proxy_mx;
        static std::set<std::string> proxy_hosts;
        const std::size_t hs = url.find("://"), he = hs == std::string::npos ? std::string::npos : url.find('/', hs + 3);
        const std::string host = hs == std::string::npos ? std::string() : url.substr(hs + 3, he == std::string::npos ? std::string::npos : he - hs - 3);
        bool via_proxy = false;
        { std::lock_guard<std::mutex> lk(proxy_mx); via_proxy = !host.empty() && proxy_hosts.count(host) > 0; }
        for (int attempt = 0; attempt < 3 && !via_proxy; ++attempt) // v8.80: retry temporary errors (no answer, 429, 5xx)
        {
            body.clear();
            code = http_get(url, body, 4 << 20);
            if (code == 200 && body.size() >= 100) break;
            if (!(code <= 0 || code == 429 || code >= 500)) break;
            ::usleep(attempt == 0 ? 400000 : 1200000);
        }
        if ((via_proxy || code <= 0) && url.rfind("https://", 0) == 0 && url.find("wsrv.nl") == std::string::npos)
        {
            std::string q;
            for (unsigned char ch : url)
            {
                if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') q += static_cast<char>(ch);
                else { char hx[4]; std::snprintf(hx, sizeof hx, "%%%02X", ch); q += hx; }
            }
            body.clear();
            code = http_get("https://wsrv.nl/?url=" + q, body, 4 << 20);
            if (code == 200 && body.size() >= 100 && !host.empty() && !via_proxy)
            {
                std::lock_guard<std::mutex> lk(proxy_mx);
                if (proxy_hosts.insert(host).second) PPL_I("covers", "%s: TLS refused, images now via the wsrv.nl proxy", host.c_str());
            }
        }
        if (code != 200 || body.size() < 100)
        {
            PPL_D("covers", "download fallito %d (%zu B): %s", code, body.size(),
                  redact_url(url).c_str());
            // v10.01: remember 404s for github.com avatars - they rarely appear after 404 (43 hits/session, log #51)
            if (code == 404 && url.find("github.com/") != std::string::npos && url.find(".png?size=") != std::string::npos)
            {
                const auto b = url.find("github.com/") + 11, e = url.find(".png", b);
                if (e != std::string::npos)
                {
                    const std::string owner = url.substr(b, e - b);
                    if (FILE *mf = std::fopen(psplay::dp("/data/ps_play/config/github_miss.txt"), "ab"))
                    { std::fprintf(mf, "%s\n", owner.c_str()); std::fclose(mf); }
                    PPL_I("covers", "github 404 recorded: %s", owner.c_str());
                }
            }
            return false;
        }
        const std::string tmp = path + ".part";
        FILE *f = std::fopen(tmp.c_str(), "wb");
        if (!f)
            return false;
        const bool wrote = std::fwrite(body.data(), 1, body.size(), f) == body.size();
        std::fclose(f);
        if (!wrote || std::rename(tmp.c_str(), path.c_str()) != 0)
        {
            std::remove(tmp.c_str());
            return false;
        }
        return true;
    }

    // ---- v7.68: miniature delle foto locali ----
    // Formato su disco: "PPT1", larghezza e altezza (u16), dimensione compressa (u32), poi
    // RGB565 compresso con zlib. Pochi KB per foto.
    static bool thumb_load(const std::string &tp, std::vector<std::uint8_t> &out, int &w, int &h)
    {
        FILE *f = std::fopen(tp.c_str(), "rb");
        if (!f)
            return false;
        unsigned char hdr[12];
        bool ok = std::fread(hdr, 1, 12, f) == 12 && std::memcmp(hdr, "PPT1", 4) == 0;
        std::uint16_t tw = 0, th = 0;
        std::uint32_t clen = 0;
        if (ok)
        {
            std::memcpy(&tw, hdr + 4, 2);
            std::memcpy(&th, hdr + 6, 2);
            std::memcpy(&clen, hdr + 8, 4);
            ok = tw > 0 && th > 0 && tw <= 1024 && th <= 1024 && clen > 0 && clen < (4u << 20);
        }
        std::vector<std::uint8_t> comp, raw;
        if (ok)
        {
            comp.resize(clen);
            ok = std::fread(comp.data(), 1, clen, f) == clen;
        }
        std::fclose(f);
        if (!ok)
            return false;
        uLongf rlen = static_cast<uLongf>(tw) * th * 2;
        raw.resize(rlen);
        if (::uncompress(raw.data(), &rlen, comp.data(), clen) != Z_OK || rlen != raw.size())
            return false;
        w = tw;
        h = th;
        out.resize(static_cast<std::size_t>(w) * h * 4);
        for (std::size_t i = 0, n = static_cast<std::size_t>(w) * h; i < n; ++i)
        {
            const unsigned v = raw[i * 2] | (raw[i * 2 + 1] << 8);
            const unsigned r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
            out[i * 4 + 0] = static_cast<std::uint8_t>((r << 3) | (r >> 2));
            out[i * 4 + 1] = static_cast<std::uint8_t>((g << 2) | (g >> 4));
            out[i * 4 + 2] = static_cast<std::uint8_t>((b << 3) | (b >> 2));
            out[i * 4 + 3] = 255;
        }
        return true;
    }
    static void thumb_save(const std::string &tp, const std::vector<std::uint8_t> &rgba, int w, int h)
    {
        if (w <= 0 || h <= 0 || w > 1024 || h > 1024)
            return;
        const std::size_t n = static_cast<std::size_t>(w) * h;
        for (std::size_t i = 0; i < n; ++i)   // b42: RGB565 cannot keep transparency - such images are not cached
            if (rgba[i * 4 + 3] < 250) return;
        std::vector<std::uint8_t> raw(n * 2);
        for (std::size_t i = 0; i < n; ++i)
        {
            const unsigned v = ((rgba[i * 4] >> 3) << 11) | ((rgba[i * 4 + 1] >> 2) << 5) | (rgba[i * 4 + 2] >> 3);
            raw[i * 2] = static_cast<std::uint8_t>(v & 0xFF);
            raw[i * 2 + 1] = static_cast<std::uint8_t>(v >> 8);
        }
        uLongf clen = ::compressBound(static_cast<uLong>(raw.size()));
        std::vector<std::uint8_t> comp(clen);
        if (::compress2(comp.data(), &clen, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK)
            return;
        const std::string part = tp + ".part";
        FILE *f = std::fopen(part.c_str(), "wb");
        if (!f)
            return;
        const std::uint16_t tw = static_cast<std::uint16_t>(w), th = static_cast<std::uint16_t>(h);
        const std::uint32_t cl = static_cast<std::uint32_t>(clen);
        bool ok = std::fwrite("PPT1", 1, 4, f) == 4 && std::fwrite(&tw, 2, 1, f) == 1 &&
                  std::fwrite(&th, 2, 1, f) == 1 && std::fwrite(&cl, 4, 1, f) == 1 &&
                  std::fwrite(comp.data(), 1, clen, f) == clen;
        ok = std::fclose(f) == 0 && ok;
        if (ok)
            ::rename(part.c_str(), tp.c_str());
        else
            ::unlink(part.c_str());
    }
    // miniatura JPEG incorporata nell'EXIF (APP1): di solito 160x120, baseline
    static bool exif_thumb(const std::string &path, std::vector<std::uint8_t> &out, int &w, int &h)
    {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f)
            return false;
        std::vector<std::uint8_t> head(128 * 1024);
        head.resize(std::fread(head.data(), 1, head.size(), f));
        std::fclose(f);
        if (head.size() < 32 || head[0] != 0xFF || head[1] != 0xD8)
            return false;
        std::size_t p = 2;
        while (p + 4 <= head.size() && head[p] == 0xFF)
        {
            const std::uint8_t marker = head[p + 1];
            const std::size_t len = (static_cast<std::size_t>(head[p + 2]) << 8) | head[p + 3];
            if (marker == 0xDA || len < 2)
                break; // inizio dei dati dell'immagine: niente EXIF
            if (marker == 0xE1 && p + 2 + len <= head.size() && len > 10 &&
                std::memcmp(&head[p + 4], "Exif", 4) == 0)
            {
                // dentro il segmento EXIF: la seconda immagine JPEG (SOI ... EOI)
                const std::size_t a0 = p + 10, end = p + 2 + len;
                for (std::size_t s = a0; s + 1 < end; ++s)
                    if (head[s] == 0xFF && head[s + 1] == 0xD8)
                    {
                        for (std::size_t e = end - 1; e > s + 2; --e)
                            if (head[e - 1] == 0xFF && head[e] == 0xD9)
                                return jpeg_decode_mem(&head[s], e + 1 - s, out, w, h) && w >= 96;
                        break;
                    }
                return false;
            }
            p += 2 + len;
        }
        return false;
    }
    // b98: "vthumb:<url>" = a frame of a network video (Recents: streams, Stremio, IPTV, DLNA), kept by its URL; a failure
    // is not tried again for 6 hours (the link may have expired) - each try opens the stream
    static bool vthumb_remote(const std::string &url, const std::string &root, std::vector<std::uint8_t> &out, int &w, int &h)
    {
        std::uint32_t hv = 2166136261u;
        for (char c : url) hv = (hv ^ static_cast<std::uint8_t>(c)) * 16777619u;
        char name[64];
        std::snprintf(name, sizeof name, "/thumbs/v_%08x.ppt", hv);
        const std::string tp = root.empty() ? std::string() : root + name, fail = tp + ".fail";
        if (!tp.empty() && thumb_load(tp, out, w, h)) return true;
        struct stat fs {};
        if (!tp.empty() && ::stat(fail.c_str(), &fs) == 0 && ::time(nullptr) - fs.st_mtime < 6 * 3600) return false;
        const bool ok = video_thumb_ffmpeg(url, out, w, h, kMaxSide);
        if (!tp.empty())
        {
            if (ok) thumb_save(tp, out, w, h);
            else if (FILE *f = std::fopen(fail.c_str(), "wb")) std::fclose(f);
        }
        return ok;
    }
    static bool decode_local(const std::string &path, const std::string &root, std::vector<std::uint8_t> &out,
                             int &w, int &h)
    {
        if (path.rfind("vthumb:", 0) == 0) return vthumb_remote(path.substr(7), root, out, w, h);   // b98
        struct stat st {};
        if (::stat(path.c_str(), &st) != 0)
            return false;
        std::string tp;
        // b42: the thumbnail cache is RGB565 (NO alpha): a transparent UI icon read back from it became a white square
        // (the top-bar gear, settings icons). App icons never use it - stale copies already on the console are ignored too.
        const bool ui_icon = path.find("/sysicons/") != std::string::npos || path.find("/iconpacks/") != std::string::npos ||
                             path.find("/appassets/") != std::string::npos;
        if (!root.empty() && !ui_icon)
        {
            std::uint32_t hv = 2166136261u;
            for (char c : path)
                hv = (hv ^ static_cast<std::uint8_t>(c)) * 16777619u;
            char name[80];
            std::snprintf(name, sizeof(name), "/thumbs/%08x_%llx_%llx.ppt", hv,
                          static_cast<unsigned long long>(st.st_size), static_cast<unsigned long long>(st.st_mtime));
            tp = root + name;
            if (thumb_load(tp, out, w, h))
                return true;
        }
        if (is_video_path(path) || is_audio_path(path)) // v8.36: a frame of the video; b98: an audio file's embedded cover
        {
            const bool vok = video_thumb_ffmpeg(path, out, w, h, kMaxSide);
            static int logged = 0; // v8.64: why are video thumbnails missing on the console?
            if (!vok && logged < 20) { ++logged; PPL_W("gallery", "video thumbnail failed: %s", path.c_str()); }
            if (vok && !tp.empty()) thumb_save(tp, out, w, h);
            return vok;
        }
        bool ok = exif_thumb(path, out, w, h);
        if (!ok)
        {
            // decodifica completa: i file grandi una alla volta (memoria)
            static pthread_mutex_t heavy_mx = PTHREAD_MUTEX_INITIALIZER;
            const bool heavy = st.st_size > (1 << 20);
            if (heavy)
                ::pthread_mutex_lock(&heavy_mx);
            ok = decode_small(path, out, w, h);
            if (heavy)
                ::pthread_mutex_unlock(&heavy_mx);
        }
        if (ok && !tp.empty())
            thumb_save(tp, out, w, h);
        return ok;
    }

    // decodifica e riduce a kMaxSide (media per aree: niente aliasing sui titoli)
    static bool decode_small(const std::string &path, std::vector<std::uint8_t> &out, int &w,
                             int &h, int max_side = kMaxSide)
    {
        std::vector<std::uint8_t> src;
        int sw = 0, sh = 0;
        if (!image_decode(path, src, sw, sh, max_side) || sw <= 0 || sh <= 0) // v8.33: decode at the needed size
            return false;
        const int big = std::max(sw, sh);
        if (big <= max_side)
        {
            out.swap(src);
            w = sw;
            h = sh;
            return true;
        }
        w = std::max(1, sw * max_side / big);
        h = std::max(1, sh * max_side / big);
        out.assign(static_cast<std::size_t>(w) * h * 4, 0);
        for (int y = 0; y < h; ++y)
        {
            const int y0 = y * sh / h, y1 = std::max(y0 + 1, (y + 1) * sh / h);
            for (int x = 0; x < w; ++x)
            {
                const int x0 = x * sw / w, x1 = std::max(x0 + 1, (x + 1) * sw / w);
                unsigned acc[4] = {0, 0, 0, 0};
                for (int yy = y0; yy < y1; ++yy)
                {
                    const std::uint8_t *p = &src[(static_cast<std::size_t>(yy) * sw + x0) * 4];
                    for (int xx = x0; xx < x1; ++xx, p += 4)
                        for (int c = 0; c < 4; ++c)
                            acc[c] += p[c];
                }
                const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
                std::uint8_t *d = &out[(static_cast<std::size_t>(y) * w + x) * 4];
                for (int c = 0; c < 4; ++c)
                    d[c] = static_cast<std::uint8_t>(acc[c] / n);
            }
        }
        return true;
    }

    // tiene la cartella sotto kDiskMax file eliminando i meno recenti
    static void *net_entry(void *arg) // v8.80
    {
        auto *self = static_cast<CoverCache *>(arg);
        ::psplay::log::thread_enter("cover_net");
        for (;;)
        {
            std::string url, root;
            ::pthread_mutex_lock(&self->mx_);
            while (self->net_q_.empty() || self->bg_paused_.load()) ::pthread_cond_wait(&self->cv_, &self->mx_);
            url = self->net_q_.front();
            self->net_q_.pop_front();
            root = self->root_net_;
            ::pthread_mutex_unlock(&self->mx_);
            if (root.empty()) continue;
            const std::string path = root + disk_name(url);
            struct stat st {};
            if (::stat(path.c_str(), &st) == 0 && st.st_size >= 100) continue;
            fetch(url, path);
        }
        return nullptr;
    }
    static void trim_disk(const std::string &dir)
    {
        std::vector<std::pair<time_t, std::string>> files;
        if (DIR *d = ::opendir(dir.c_str()))
        {
            while (dirent *de = ::readdir(d))
            {
                if (de->d_name[0] == '.')
                    continue;
                const std::string full = dir + "/" + de->d_name;
                struct stat st {};
                if (::stat(full.c_str(), &st) == 0)
                    files.push_back({st.st_mtime, full});
            }
            ::closedir(d);
        }
        { // v8.80: size cap too (512 MB, trimmed to 80%)
            std::vector<std::pair<time_t, std::pair<std::string, long long>>> bysz;
            long long total = 0;
            for (const auto &f : files) { struct stat st {}; const long long sz = ::stat(f.second.c_str(), &st) == 0 ? st.st_size : 0; total += sz; bysz.push_back({f.first, {f.second, sz}}); }
            if (total > kDiskMaxBytes)
            {
                std::sort(bysz.begin(), bysz.end());
                std::size_t k = 0;
                for (; k < bysz.size() && total > kDiskMaxBytes * 8 / 10; ++k) { std::remove(bysz[k].second.first.c_str()); total -= bysz[k].second.second; }
                PPL_I("covers", "cache disco: %zu copertine rimosse per spazio (%lld MB restano)", k, total >> 20);
                return;
            }
        }
        if (static_cast<int>(files.size()) <= kDiskMax)
            return;
        std::sort(files.begin(), files.end());
        const std::size_t drop = files.size() - kDiskKeep;
        for (std::size_t i = 0; i < drop; ++i)
            std::remove(files[i].second.c_str());
        PPL_I("covers", "cache disco: rimosse %zu copertine vecchie (%zu presenti)", drop,
              files.size());
    }

    pthread_mutex_t mx_;
    pthread_cond_t cv_;
    std::unordered_map<std::string, Entry> map_;
    std::deque<std::string> queue_;
    std::deque<std::string> warm_;          // v7.32
    std::unordered_set<std::string> warm_seen_;
    std::string root_;      // solo thread UI
    std::string trim_dir_;  // sotto mx_
    std::string root_net_;  // v8.80: sotto mx_
    std::deque<std::string> net_q_;              // v8.80: download-only queue
    std::unordered_set<std::string> net_seen_;
    std::uint64_t frame_ = 0;
    std::size_t textures_ = 0;
    bool started_ = false;
};

} // namespace psplay
