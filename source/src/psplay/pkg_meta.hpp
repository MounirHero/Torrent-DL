// PS Play Native GL v7.14 - metadati dei PKG: logica dell'ELF PS Play 3.0
// (psplay_pkg_install.inc: pkg_br_sfo_val, pkg_br_sfo_tid, pkg_br_parse_meta,
// pkg_br_find_titleid) tradotta in C++ e separata dall'interfaccia.
//
// Dai primi 12 MB del PKG: TITLE, APP_VER, SYSTEM_VER, CATEGORY (valori di param.sfo),
// Title ID (CUSAxxxxx / PPSAxxxxx) e icon0.png (dal magic PNG fino a IEND).
// Differenze dall'ELF:
//  - l'ELF saltava i PKG oltre 200 MB (cioe' quasi tutti i giochi) pur leggendone solo
//    12 MB: qui il limite non c'e'
//  - lettura su un thread (l'ELF leggeva 12 MB sul main thread a ogni cambio selezione)
//  - l'icona e' salvata in <root>/cache/pkgicon_<hash>.png e caricata come texture
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/plog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <pthread.h>
#include <string>
#include <vector>

namespace psplay
{

struct PkgMeta
{
    bool done = false; // lettura conclusa (anche se senza risultati)
    std::string title, title_id, app_ver, sys_ver, category, icon_path;
};

namespace pkgmeta
{
// valore stampabile dopo la chiave (pkg_br_sfo_val dell'ELF)
inline std::string sfo_val(const char *b, std::size_t n, const char *key, bool want_dot, std::size_t maxlen)
{
    const std::size_t kl = std::strlen(key);
    for (std::size_t i = 0; i + kl + 1 < n; ++i)
    {
        if (std::memcmp(b + i, key, kl) != 0 || b[i + kl] != 0)
            continue;
        std::size_t j = i + kl + 1;
        int guard = 0;
        while (j < n && guard++ < 256)
        {
            while (j < n && b[j] == 0)
                ++j;
            std::size_t L = 0;
            while (j + L < n && L < maxlen && static_cast<unsigned char>(b[j + L]) >= 0x20 &&
                   static_cast<unsigned char>(b[j + L]) <= 0x7e)
                ++L;
            if (L >= 2 && (!want_dot || std::memchr(b + j, '.', L)))
                return std::string(b + j, L);
            j += L + 1;
        }
        return "";
    }
    return "";
}

// CUSAxxxxx / PPSAxxxxx (pkg_br_sfo_tid / pkg_br_find_titleid dell'ELF)
inline std::string find_tid(const char *b, std::size_t n)
{
    for (std::size_t i = 0; i + 9 < n; ++i)
    {
        const char c0 = static_cast<char>(std::toupper(static_cast<unsigned char>(b[i])));
        if ((c0 == 'C' || c0 == 'P') && std::toupper(static_cast<unsigned char>(b[i + 1])) == 'U' &&
            std::toupper(static_cast<unsigned char>(b[i + 2])) == 'S' &&
            std::toupper(static_cast<unsigned char>(b[i + 3])) == 'A')
        {
            bool ok = true;
            for (int k = 4; k < 9; ++k)
                ok &= std::isalnum(static_cast<unsigned char>(b[i + k])) != 0;
            if (ok)
                return std::string(b + i, 9);
        }
    }
    return "";
}

// v7.14: lettura strutturata di param.sfo (magic "\0PSF"). L'euristica dell'ELF (sfo_val)
// prende la prima stringa dopo la chiave, ma nel formato reale le chiavi sono tutte in fila
// nella tabella delle chiavi: dopo "TITLE" viene la chiave "TITLE_ID", e CATEGORY restituiva
// "SYSTEM_V". Qui si seguono gli indici; l'euristica resta solo come ripiego.
inline bool sfo_parse(const char *b, std::size_t n, std::map<std::string, std::string> &out)
{
    auto u16 = [&](std::size_t o) { return static_cast<unsigned>(static_cast<unsigned char>(b[o]) |
                                                                 static_cast<unsigned char>(b[o + 1]) << 8); };
    auto u32 = [&](std::size_t o) { return u16(o) | u16(o + 2) << 16; };
    for (std::size_t i = 0; i + 20 < n; ++i)
    {
        if (std::memcmp(b + i, "\0PSF", 4) != 0)
            continue;
        const std::size_t keys = i + u32(i + 8), data = i + u32(i + 12), cnt = u32(i + 16);
        if (cnt == 0 || cnt > 64 || keys >= n || data >= n || i + 20 + cnt * 16 > n)
            continue;
        for (std::size_t e = 0; e < cnt; ++e)
        {
            const std::size_t ix = i + 20 + e * 16;
            const std::size_t ko = keys + u16(ix), fmt = u16(ix + 2), len = u32(ix + 4), dofs = data + u32(ix + 12);
            if (ko >= n || dofs + len > n)
                continue;
            const std::string key(b + ko, strnlen(b + ko, n - ko));
            if (fmt == 0x0404 && len >= 4)
                out[key] = std::to_string(u32(dofs));
            else
                out[key] = std::string(b + dofs, strnlen(b + dofs, len));
        }
        if (!out.empty())
            return true;
    }
    return false;
}

inline unsigned fnv(const std::string &s)
{
    unsigned h = 2166136261u;
    for (unsigned char c : s)
        h = (h ^ c) * 16777619u;
    return h;
}

// pkg_br_parse_meta dell'ELF
inline PkgMeta parse(const std::string &path, const std::string &cache_dir)
{
    PkgMeta m;
    m.done = true;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return m;
    std::vector<char> b(12u << 20); // i metadati stanno nei primi 12 MB
    const std::size_t rd = std::fread(b.data(), 1, b.size(), f);
    std::fclose(f);
    if (rd < 1024)
        return m;
    std::map<std::string, std::string> sfo;
    if (sfo_parse(b.data(), rd, sfo))
    {
        m.title = sfo["TITLE"];
        m.title_id = sfo["TITLE_ID"];
        m.app_ver = sfo["APP_VER"];
        // SYSTEM_VER e' un intero BCD: 0x09000000 = firmware 09.00
        if (!sfo["SYSTEM_VER"].empty())
        {
            const unsigned long v = std::strtoul(sfo["SYSTEM_VER"].c_str(), nullptr, 10);
            char fw[16];
            std::snprintf(fw, sizeof(fw), "%02lx.%02lx", (v >> 24) & 0xff, (v >> 16) & 0xff);
            m.sys_ver = fw;
        }
        m.category = sfo["CATEGORY"];
        if (m.title_id.empty())
            m.title_id = find_tid(b.data(), rd);
    }
    else // ripiego: euristica dell'ELF
    {
    m.title = sfo_val(b.data(), rd, "TITLE", false, 200);
    // "TITLE" combacia anche con il prefisso di "TITLE_ID": se sembra un ID, non e' il titolo
    if (!m.title.empty() && m.title.size() < 12 &&
        (m.title.find("CUSA") != std::string::npos || m.title.find("PPSA") != std::string::npos))
        m.title.clear();
    m.app_ver = sfo_val(b.data(), rd, "APP_VER", true, 24);
    m.sys_ver = sfo_val(b.data(), rd, "SYSTEM_VER", true, 24);
    m.category = sfo_val(b.data(), rd, "CATEGORY", false, 8);
    m.title_id = find_tid(b.data(), rd);
    }
    static const unsigned char kPng[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    for (std::size_t i = 0; i + 8 < rd; ++i)
    {
        if (std::memcmp(b.data() + i, kPng, 8) != 0)
            continue;
        for (std::size_t k = i + 8; k + 8 < rd && k - i < (8u << 20); ++k)
            if (std::memcmp(b.data() + k, "IEND", 4) == 0)
            {
                char out[600];
                std::snprintf(out, sizeof(out), "%s/pkgicon_%08x.png", cache_dir.c_str(), fnv(path));
                if (FILE *o = std::fopen(out, "wb"))
                {
                    const std::size_t len = k + 8 - i;
                    const bool ok = std::fwrite(b.data() + i, 1, len, o) == len;
                    std::fclose(o);
                    if (ok)
                        m.icon_path = out;
                }
                break;
            }
        break;
    }
    PPL_I("pkg", "meta %s: '%s' %s v%s", path.c_str(), m.title.c_str(), m.title_id.c_str(), m.app_ver.c_str());
    return m;
}
} // namespace pkgmeta

// letture in background, risultati in cache per percorso
class PkgMetaCache
{
  public:
    PkgMetaCache()
    {
        ::pthread_mutex_init(&mx_, nullptr);
        ::pthread_cond_init(&cv_, nullptr);
    }
    // nullptr se non ancora letto (e accoda la lettura)
    const PkgMeta *get(const std::string &path, const std::string &cache_dir)
    {
        ::pthread_mutex_lock(&mx_);
        auto it = done_.find(path);
        const PkgMeta *r = it != done_.end() ? &it->second : nullptr;
        if (!r && std::find(queue_.begin(), queue_.end(), path) == queue_.end())
        {
            queue_.push_back(path);
            cache_dir_ = cache_dir;
            if (!started_)
            {
                started_ = true;
                pthread_t t;
                pthread_attr_t a;
                ::pthread_attr_init(&a);
                ::pthread_attr_setstacksize(&a, 256 * 1024);
                ::pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
                ::pthread_create(&t, &a, &PkgMetaCache::thread_main, this);
                ::pthread_attr_destroy(&a);
            }
            ::pthread_cond_signal(&cv_);
        }
        ::pthread_mutex_unlock(&mx_);
        return r;
    }
    void forget(const std::string &path)
    {
        ::pthread_mutex_lock(&mx_);
        done_.erase(path);
        ::pthread_mutex_unlock(&mx_);
    }

  private:
    static void *thread_main(void *self)
    {
        auto *c = static_cast<PkgMetaCache *>(self);
        for (;;)
        {
            ::pthread_mutex_lock(&c->mx_);
            while (c->queue_.empty())
                ::pthread_cond_wait(&c->cv_, &c->mx_);
            // l'ultima richiesta e' quella selezionata ora: prima lei
            const std::string p = c->queue_.back();
            c->queue_.pop_back();
            const std::string dir = c->cache_dir_;
            ::pthread_mutex_unlock(&c->mx_);
            PkgMeta m = pkgmeta::parse(p, dir);
            ::pthread_mutex_lock(&c->mx_);
            c->done_[p] = std::move(m);
            ::pthread_mutex_unlock(&c->mx_);
        }
        return nullptr;
    }
    pthread_mutex_t mx_;
    pthread_cond_t cv_;
    std::deque<std::string> queue_;
    std::map<std::string, PkgMeta> done_;
    std::string cache_dir_;
    bool started_ = false;
};

} // namespace psplay
