// PS Play 3.0 - coda lavori in background: copia file/cartelle, eliminazione
// ricorsiva, estrazione ZIP. Un thread li esegue uno alla volta.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ppcore/pp_arch.h" // v9.84
#include "ppcore/pp_mkexfat.h" // v1.005: native exFAT image builder

#include "psplay/zip.hpp"

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{

struct Job
{
    enum Kind : std::uint8_t { copy, remove, extract_zip, move, mk_exfat, mk_ffpfsc } kind = copy;
    std::string src;
    std::string dst; // per copy/extract
    std::string label;
    bool replace = false; // v8.97: remove an existing destination first (the user chose Replace)
    int done = 0, total = 0;
    int state = 0; // 0 coda, 1 attivo, 2 ok, -1 errore
};

class Jobs
{
  public:
    Jobs()
    {
        ::pthread_mutex_init(&mutex_, nullptr);
        ::pthread_create(&thread_, nullptr, &thread_main, this);
    }
    ~Jobs()
    {
        quit_ = true;
        ::pthread_join(thread_, nullptr);
        ::pthread_mutex_destroy(&mutex_);
    }

    int add(Job::Kind kind, const std::string &src, const std::string &dst,
            const std::string &label, bool replace = false)
    {
        Job j;
        j.kind = kind;
        j.src = src;
        j.dst = dst;
        j.label = label;
        j.replace = replace;
        ::pthread_mutex_lock(&mutex_);
        jobs_.push_back(std::move(j));
        const int id = static_cast<int>(jobs_.size()) - 1;
        ::pthread_mutex_unlock(&mutex_);
        return id;
    }

    std::vector<Job> snapshot() const
    {
        ::pthread_mutex_lock(&mutex_);
        std::vector<Job> copy = jobs_;
        ::pthread_mutex_unlock(&mutex_);
        return copy;
    }

    void clear_finished()
    {
        ::pthread_mutex_lock(&mutex_);
        for (std::size_t i = jobs_.size(); i-- > 0;)
            if (jobs_[i].state == 2 || jobs_[i].state == -1)
                jobs_.erase(jobs_.begin() + static_cast<long>(i));
        ::pthread_mutex_unlock(&mutex_);
    }

    int active_count() const
    {
        ::pthread_mutex_lock(&mutex_);
        int n = 0;
        for (const Job &j : jobs_)
            if (j.state <= 1)
                ++n;
        ::pthread_mutex_unlock(&mutex_);
        return n;
    }

  private:
    static void *thread_main(void *arg)
    {
        static_cast<Jobs *>(arg)->run();
        return nullptr;
    }

    void run()
    {
        while (!quit_)
        {
            int active = -1;
            ::pthread_mutex_lock(&mutex_);
            for (int i = 0; i < static_cast<int>(jobs_.size()); ++i)
                if (jobs_[i].state == 0)
                {
                    active = i;
                    jobs_[i].state = 1;
                    break;
                }
            ::pthread_mutex_unlock(&mutex_);
            if (active < 0)
            {
                ::usleep(200000);
                continue;
            }
            Job j;
            {
                ::pthread_mutex_lock(&mutex_);
                j = jobs_[static_cast<std::size_t>(active)];
                ::pthread_mutex_unlock(&mutex_);
            }
            bool ok = false;
            if (j.kind == Job::extract_zip)
            {
                ::mkdir(j.dst.c_str(), 0755);
                // v9.84: every archive format through libarchive (it was ZIP only: 7z, RAR... failed); it counts the bytes for the bar
                ok = pp_arch_extract_here(j.src.c_str(), j.dst.c_str()) == 0;
                if (!ok) ok = zip_extract_all(j.src.c_str(), j.dst.c_str()) > 0; // the old way, for a ZIP libarchive refuses (v10.02: > 0 - an empty result is a failure)
            }
            else if (j.kind == Job::copy)
            {
                if (j.replace && j.dst != j.src) remove_recursive(j.dst); // v8.97: the user chose Replace
                ok = copy_recursive(j.src, j.dst);
            }
            else if (j.kind == Job::move)
            {
                if (j.replace && j.dst != j.src) remove_recursive(j.dst); // v8.97: the user chose Replace
                // v7.9: stesso filesystem -> rename istantaneo; altrimenti copia e poi
                // elimina l'originale SOLO se la copia e' riuscita per intero
                ok = ::rename(j.src.c_str(), j.dst.c_str()) == 0 ||
                     (copy_recursive(j.src, j.dst) && remove_recursive(j.src));
            }
            else if (j.kind == Job::mk_exfat)
            {
                // v1.005: build a raw exFAT image (.exfat / .ffpkg) from a game folder
                if (j.replace && j.dst != j.src) ::remove(j.dst.c_str());
                // volume label = the source folder's name (e.g. PPSA01475)
                std::string label = j.src;
                if (const auto p = label.rfind('/'); p != std::string::npos) label.erase(0, p + 1);
                if (label.size() > 11) label.resize(11);
                ok = pp_mkexfat_build(j.src.c_str(), j.dst.c_str(), label.c_str(), 0,
                                      &Jobs::mkexfat_progress, this) == 0;
                if (!ok) ::remove(j.dst.c_str()); // don't leave a half-written image
            }
            else if (j.kind == Job::mk_ffpfsc)
            {
                // v1.005: compressed PFS — tries the native mkpfs hook, falls back to exFAT
                if (j.replace && j.dst != j.src) ::remove(j.dst.c_str());
                std::string label = j.src;
                if (const auto p = label.rfind('/'); p != std::string::npos) label.erase(0, p + 1);
                if (label.size() > 11) label.resize(11);
                int r = pp_mkpfs_hook(j.src.c_str(), j.dst.c_str(), label.c_str(), 9,
                                      &Jobs::mkexfat_progress, this);
                if (r != 0) // native mkpfs not available: fall back to an exFAT image
                    r = pp_mkexfat_build(j.src.c_str(), j.dst.c_str(), label.c_str(), 0,
                                         &Jobs::mkexfat_progress, this);
                ok = r == 0;
                if (!ok) ::remove(j.dst.c_str());
            }
            else
            {
                ok = remove_recursive(j.src);
            }
            ::pthread_mutex_lock(&mutex_);
            jobs_[static_cast<std::size_t>(active)].state = ok ? 2 : -1;
            ::pthread_mutex_unlock(&mutex_);
        }
    }

    // v1.005: progress callback for the image builder -> updates the active job's done/total
    static void mkexfat_progress(const char *phase, std::uint64_t done,
                                 std::uint64_t total, void *user)
    {
        (void)phase;
        Jobs *self = static_cast<Jobs *>(user);
        if (!self || total == 0) return;
        ::pthread_mutex_lock(&self->mutex_);
        for (auto &j : self->jobs_)
            if (j.state == 1) // the active job
            {
                j.total = static_cast<int>(total / 1024); // KB, fits int for <2 TB
                j.done = static_cast<int>(done / 1024);
                break;
            }
        ::pthread_mutex_unlock(&self->mutex_);
    }

    static bool copy_file_raw(const std::string &from, const std::string &to)
    {
        FILE *in = std::fopen(from.c_str(), "rb");
        if (!in)
            return false;
        FILE *out = std::fopen(to.c_str(), "wb");
        if (!out)
        {
            std::fclose(in);
            return false;
        }
        char buf[65536];
        std::size_t n;
        bool ok = true;
        while ((n = std::fread(buf, 1, sizeof(buf), in)) > 0)
            if (std::fwrite(buf, 1, n, out) != n)
            {
                ok = false;
                break;
            }
        std::fclose(in);
        std::fclose(out);
        return ok;
    }

    static bool copy_recursive(const std::string &from, const std::string &to)
    {
        struct stat st {};
        if (::stat(from.c_str(), &st) != 0)
            return false;
        if (!S_ISDIR(st.st_mode))
            return copy_file_raw(from, to);
        ::mkdir(to.c_str(), 0755);
        DIR *dir = ::opendir(from.c_str());
        if (!dir)
            return false;
        bool ok = true;
        while (dirent *de = ::readdir(dir))
        {
            if (!std::strcmp(de->d_name, ".") || !std::strcmp(de->d_name, "..")) // v8.97: hidden files are copied too
                continue;
            if (!copy_recursive(from + "/" + de->d_name, to + "/" + de->d_name))
                ok = false;
        }
        ::closedir(dir);
        return ok;
    }

    static bool remove_recursive(const std::string &path)
    {
        struct stat st {};
        if (::lstat(path.c_str(), &st) != 0)
            return false;
        if (!S_ISDIR(st.st_mode))
            return ::remove(path.c_str()) == 0;
        DIR *dir = ::opendir(path.c_str());
        if (!dir)
            return false;
        while (dirent *de = ::readdir(dir))
        {
            if (!std::strcmp(de->d_name, ".") || !std::strcmp(de->d_name, ".."))
                continue;
            remove_recursive(path + "/" + de->d_name);
        }
        ::closedir(dir);
        return ::rmdir(path.c_str()) == 0;
    }

    std::vector<Job> jobs_;
    mutable pthread_mutex_t mutex_;
    pthread_t thread_;
    bool quit_ = false;
};

} // namespace psplay
