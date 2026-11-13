// PS Play 3.0 - downloader con coda in background (HTTP, verso /data/ps_play).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>

#include "psplay/net.hpp"
#include "psplay/tls.hpp"

#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
extern "C"
{
#include "ppcore/pp_dl_engine.h" // v7.13: motore di download dell'ELF
}
#include <cstdio>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <dirent.h>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <ctime>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>
#include <fcntl.h>

extern "C" {
extern const unsigned char g_ppdl_elf[];
extern const unsigned long g_ppdl_elf_len;
extern const unsigned char g_bckscan_elf[];   // v1.004: the elevated browser-scan payload (src/ppcore/bckscan_blob.c)
extern const unsigned long g_bckscan_elf_len;
}
#include <map>
extern "C" int sceKernelSendNotificationRequest(int, void *, std::size_t, int); // v9.60
namespace psplay
{

// ---- v101.118: riconoscimento formato scaricato + pulizia file vuoti ----
inline std::string dl_ext_for_ctype(const std::string &ct)
{
    static const char *kMap[][2] = {
        {"video/mp4", ".mp4"}, {"video/x-matroska", ".mkv"}, {"video/webm", ".webm"},
        {"video/x-msvideo", ".avi"}, {"video/quicktime", ".mov"}, {"video/x-m4v", ".m4v"},
        {"audio/mpeg", ".mp3"}, {"audio/flac", ".flac"}, {"audio/ogg", ".ogg"},
        {"audio/wav", ".wav"}, {"audio/x-wav", ".wav"}, {"audio/aac", ".aac"},
        {"audio/mp4", ".m4a"}, {"audio/x-mpegurl", ".m3u"}, {"audio/mpegurl", ".m3u"},
        {"application/x-mpegurl", ".m3u8"}, {"application/x-mpegURL", ".m3u8"},
        {"image/jpeg", ".jpg"}, {"image/png", ".png"}, {"image/gif", ".gif"},
        {"image/webp", ".webp"}, {"image/bmp", ".bmp"},
        {"application/zip", ".zip"}, {"application/x-rar-compressed", ".rar"},
        {"application/x-7z-compressed", ".7z"}, {"application/gzip", ".gz"},
        {"application/x-tar", ".tar"}, {"application/pdf", ".pdf"},
        {"application/json", ".json"}, {"text/plain", ".txt"}, {"text/html", ".html"},
        {"application/x-bittorrent", ".torrent"}, {"application/x-executable", ".elf"},
        {"application/x-elf", ".elf"}, {"application/x-ps4-pkg", ".pkg"},
        {"application/x-ps5-pkg", ".pkg"}, {"application/x-iso9660-image", ".iso"},
        {"application/x-chd", ".chd"}, {"application/x-nes-rom", ".nes"},
        {"application/x-snes-rom", ".sfc"},
    };
    for (const auto &m : kMap)
        if (ct.find(m[0]) == 0)
            return m[1];
    return "";
}

inline std::string dl_file_ext(const std::string &name)
{
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size())
        return "";
    std::string e = name.substr(dot);
    for (char &c : e)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + 32);
    return e;
}

inline bool dl_placeholder_name(const std::string &file)
{
    const std::string e = dl_file_ext(file);
    if (e.empty() || e == ".bin" || e == ".exfat" || e == ".download" || e == ".tmp")
        return true;
    std::string lower;
    for (char c : file)
        lower += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
    return lower.rfind("download", 0) == 0;
}

// dl.php?f=video.mp4 e simili: estensione dalla query dell'URL
inline std::string dl_url_query_file_ext(const std::string &path)
{
    const std::size_t q = path.find('?');
    if (q == std::string::npos)
        return "";
    const std::string qs = path.substr(q + 1);
    for (const char *key : {"f=", "file=", "name=", "filename="})
    {
        const std::size_t a = qs.find(key);
        if (a == std::string::npos)
            continue;
        const std::size_t b = qs.find('&', a);
        const std::string v =
            qs.substr(a + std::strlen(key),
                      b == std::string::npos ? b : b - a - std::strlen(key));
        const std::string e = dl_file_ext(v);
        if (!e.empty() && e.size() <= 6)
            return e;
    }
    return "";
}

inline std::string dl_ext_for_magic(const std::string &head)
{
    if (head.size() >= 4 && head.compare(0, 4, "PK\x03\x04") == 0) return ".zip";
    if (head.size() >= 8 && head.compare(4, 4, "ftyp") == 0) return ".mp4";
    if (head.size() >= 4 && head.compare(0, 4, "\x1a\x45\xdf\xa3") == 0) return ".mkv";
    if (head.size() >= 8 && head.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0) return ".png";
    if (head.size() >= 3 && head.compare(0, 3, "\xff\xd8\xff") == 0) return ".jpg";
    if (head.size() >= 3 && head.compare(0, 3, "ID3") == 0) return ".mp3";
    if (head.size() >= 4 && head.compare(0, 4, "fLaC") == 0) return ".flac";
    if (head.size() >= 4 && head.compare(0, 4, "Rar!") == 0) return ".rar";
    if (head.size() >= 6 && head.compare(0, 6, "7z\xbc\xaf\x27\x1c") == 0) return ".7z";
    if (head.size() >= 4 && head.compare(0, 4, "%PDF") == 0) return ".pdf";
    if (head.size() >= 4 && head.compare(0, 4, "\x7f" "ELF") == 0) return ".elf";
    if (head.size() >= 4 && head.compare(0, 4, "OggS") == 0) return ".ogg";
    if (head.size() >= 2 && head.compare(0, 2, "\x1f\x8b") == 0) return ".gz";
    if (head.size() >= 12 && head.compare(0, 4, "RIFF") == 0 &&
        head.compare(8, 4, "WAVE") == 0) return ".wav";
    if (head.size() >= 8 && head.compare(0, 8, "d8:announce") == 0) return ".torrent";
    return "";
}

// Rinomina la destinazione quando il nome e' un placeholder (.bin, .download,
// download*, senza estensione): Content-Disposition vince, poi query URL,
// poi Content-Type, poi magic bytes. Risposte HTML -> .html ispezionabile.
inline void dl_fix_dest(std::string &dest, const std::string &ctype,
                        const std::string &headers, const std::string &url_path,
                        const std::string &head)
{
    const std::size_t slash = dest.rfind('/');
    const std::string dir = slash == std::string::npos ? "" : dest.substr(0, slash + 1);
    const std::string file = slash == std::string::npos ? dest : dest.substr(slash + 1);
    const std::size_t cd = headers.find("Content-Disposition:");
    if (cd != std::string::npos)
    {
        const std::size_t fn = headers.find("filename", cd);
        if (fn != std::string::npos && fn < cd + 400)
        {
            const std::size_t q1 = headers.find('"', fn);
            const std::size_t q2 =
                q1 == std::string::npos ? q1 : headers.find('"', q1 + 1);
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1)
            {
                const std::string real = headers.substr(q1 + 1, q2 - q1 - 1);
                bool bad = real.size() >= 200;
                for (char c : real)
                    if (c == '/' || c == '\\' || c == '\r' || c == '\n')
                        bad = true;
                if (!bad)
                {
                    dest = dir + real;
                    return;
                }
            }
        }
    }
    if (!dl_placeholder_name(file))
        return;
    std::string ext = dl_url_query_file_ext(url_path);
    if (ext.empty())
        ext = dl_ext_for_ctype(ctype);
    if (ext.empty())
        ext = dl_ext_for_magic(head);
    if (ext.empty())
    {
        const std::size_t ws = head.find_first_not_of(" \t\r\n");
        if (ws != std::string::npos && head[ws] == '<')
            ext = ".html";
    }
    if (!ext.empty() && file.size() + ext.size() < 250)
    {
        std::string stem = file;
        const std::string old = dl_file_ext(stem);
        if (!old.empty())
            stem = stem.substr(0, stem.size() - old.size());
        dest = dir + stem + ext;
    }
}


struct DownloadItem
{
    std::string name;
    std::string url;
    std::string dest;    // percorso file di destinazione
    std::uint64_t done_bytes = 0;
    std::uint64_t total_bytes = 0;
    int state = 0;       // 0 in coda, 3 analisi, 1 attivo, 2 completato, -1 errore
    std::string error;
    std::string info;    // formato e dimensione rilevati dall'analisi
};

// v8.70: the download folder chosen in Settings (config/download_dir.txt), default /data/ps_play/downloads
inline std::string &dl_dir_cache() { static std::string s; return s; }
inline const char *dl_dir()
{
    std::string &s = dl_dir_cache();
    if (s.empty())
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/download_dir.txt"), "rb"))
        {
            char ln[512] = "";
            if (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; s = ln; }
            std::fclose(f);
        }
        if (s.rfind("/mnt/usb", 0) == 0) // the drive must be there
        {
            const std::string drive = s.substr(0, 9); // /mnt/usbN
            DIR *dd = ::opendir(drive.c_str()); // v8.75: opendir (stat can fail in the sandbox)
            if (!dd) s.clear();
            else { ::closedir(dd); ::mkdir((drive + "/ps_play").c_str(), 0755); ::mkdir(s.c_str(), 0755); }
        }
        if (s.empty()) s = psplay::dp("/data/ps_play/downloads");
    }
    return s.c_str();
}
// v7.13: motore v5-v7.12, sostituito dall'adattatore Downloader qui sotto
class DownloaderLegacy
{
  public:
    static const char *kDir() { return psplay::dl_dir(); } // v8.70

    DownloaderLegacy()
    {
        ::pthread_mutex_init(&mutex_, nullptr);
        ::mkdir(psplay::dp("/data/ps_play"), 0755);
        ::mkdir(kDir(), 0755);
        {
            // v5.7: stack 1MB (TLS nel thread download)
            pthread_attr_t a;
            ::pthread_attr_init(&a);
            ::pthread_attr_setstacksize(&a, 1 << 20);
            ::pthread_create(&thread_, &a, &thread_main, this);
            ::pthread_attr_destroy(&a);
        }
    }
    ~DownloaderLegacy()
    {
        quit_ = true;
        ::pthread_join(thread_, nullptr);
        ::pthread_mutex_destroy(&mutex_);
    }

    int add(const std::string &name, const std::string &url)
    {
        DownloadItem item;
        item.name = name;
        item.url = url;
        // nome file dal path dell'URL
        std::string file = name;
        const Url u = split_url(url);
        const std::size_t slash = u.path.rfind('/');
        if (slash != std::string::npos && slash + 1 < u.path.size())
            file = u.path.substr(slash + 1);
        const std::size_t q = file.find('?');
        if (q != std::string::npos)
            file = file.substr(0, q);
        item.dest = std::string(kDir()) + "/" + file;
        ::pthread_mutex_lock(&mutex_);
        items_.push_back(std::move(item));
        const int id = static_cast<int>(items_.size()) - 1;
        ::pthread_mutex_unlock(&mutex_);
        return id;
    }

    // Copia thread-safe della coda per il disegno.
    std::vector<DownloadItem> snapshot() const
    {
        ::pthread_mutex_lock(&mutex_);
        std::vector<DownloadItem> copy = items_;
        ::pthread_mutex_unlock(&mutex_);
        return copy;
    }

    void clear_finished()
    {
        ::pthread_mutex_lock(&mutex_);
        for (std::size_t i = items_.size(); i-- > 0;)
            if (items_[i].state == 2 || items_[i].state == -1)
                items_.erase(items_.begin() + static_cast<long>(i));
        ::pthread_mutex_unlock(&mutex_);
    }

  private:
    static void *thread_main(void *arg)
    {
        static_cast<DownloaderLegacy *>(arg)->run();
        return nullptr;
    }

    void run()
    {
        while (!quit_)
        {
            int active = -1;
            ::pthread_mutex_lock(&mutex_);
            for (int i = 0; i < static_cast<int>(items_.size()); ++i)
                if (items_[static_cast<std::size_t>(i)].state == 0)
                {
                    active = i;
                    items_[static_cast<std::size_t>(i)].state = 1;
                    break;
                }
            ::pthread_mutex_unlock(&mutex_);
            if (active < 0)
            {
                ::usleep(200000);
                continue;
            }
            download_one(active);
            write_state();
        }
    }

    void download_one(int id)
    {
        {
            ::pthread_mutex_lock(&mutex_);
            items_[static_cast<std::size_t>(id)].state = 3;
            ::pthread_mutex_unlock(&mutex_);
        }
        std::string url, dest;
        {
            ::pthread_mutex_lock(&mutex_);
            url = items_[static_cast<std::size_t>(id)].url;
            dest = items_[static_cast<std::size_t>(id)].dest;
            ::pthread_mutex_unlock(&mutex_);
        }
        const Url u = split_url(url);
        // ---- fase analisi: Range GET per scoprire formato e dimensione ----
        if (!u.https)
        {
            const int afd = tcp_connect(u.host, u.port);
            if (afd >= 0)
            {
                const std::string areq = "GET " + u.path +
                                         " HTTP/1.1\r\nHost: " + u.host +
                                         "\r\nUser-Agent: PSPlay/3.0\r\n"
                                         "Range: bytes=0-0\r\nConnection: close\r\n\r\n";
                if (send_all(afd, areq.data(), areq.size()))
                {
                    std::string ah;
                    char c;
                    while (ah.size() < 8192)
                    {
                        if (::recv(afd, &c, 1, 0) <= 0)
                            break;
                        ah += c;
                        if (ah.size() >= 4 && ah.compare(ah.size() - 4, 4, "\r\n\r\n") == 0)
                            break;
                    }
                    std::string info;
                    const std::size_t ct = ah.find("Content-Type:");
                    if (ct != std::string::npos)
                    {
                        std::size_t b = ah.find_first_not_of(" \t", ct + 13);
                        info = ah.substr(b, ah.find("\r\n", b) - b);
                    }
                    std::uint64_t total = 0;
                    const std::size_t cr = ah.find("Content-Range:");
                    if (cr != std::string::npos)
                    {
                        const std::size_t slash = ah.find('/', cr);
                        if (slash != std::string::npos)
                            total = std::strtoull(ah.c_str() + slash + 1, nullptr, 10);
                    }
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "%s \xC2\xB7 %.1f MB",
                                  info.empty() ? "file" : info.c_str(),
                                  static_cast<double>(total) / (1u << 20));
                    ::pthread_mutex_lock(&mutex_);
                    items_[static_cast<std::size_t>(id)].info = msg;
                    if (total)
                        items_[static_cast<std::size_t>(id)].total_bytes = total;
                    ::pthread_mutex_unlock(&mutex_);
                }
                ::close(afd);
            }
        }
        auto fail = [&](const char *why) {
            if (!dest.empty())
                ::unlink(dest.c_str()); // v101.118: niente file a 0 byte su FAIL
            ::pthread_mutex_lock(&mutex_);
            DownloadItem &it = items_[static_cast<std::size_t>(id)];
            it.state = -1;
            it.error = why;
            ::pthread_mutex_unlock(&mutex_);
        };
        if (!u.ok)
            return fail("Invalid URL");
        if (u.https)
        {
            std::string body;
            const int status = https_get_url(u, body, 64 << 20);
            if (status != 200)
            {
                char why[48];
                std::snprintf(why, sizeof(why), status < 0 ? "TLS/HTTPS failed" : "HTTP %d",
                              status);
                return fail(why);
            }
            if (body.empty())
                return fail("Empty response"); // v101.118
            dl_fix_dest(dest, "", "", u.path, body.substr(0, 128));
            FILE *out = std::fopen(dest.c_str(), "wb");
            if (!out)
                return fail("Write failed");
            std::fwrite(body.data(), 1, body.size(), out);
            std::fclose(out);
            ::pthread_mutex_lock(&mutex_);
            DownloadItem &it = items_[static_cast<std::size_t>(id)];
            it.total_bytes = it.done_bytes = body.size();
            it.state = 2;
            ::pthread_mutex_unlock(&mutex_);
            return;
        }
        const int fd = tcp_connect(u.host, u.port);
        if (fd < 0)
            return fail("Connection failed");
        const std::string req = "GET " + u.path +
                                " HTTP/1.1\r\nHost: " + u.host +
                                "\r\nUser-Agent: PSPlay/3.0\r\nConnection: close\r\n\r\n";
        if (!send_all(fd, req.data(), req.size()))
        {
            ::close(fd);
            return fail("Sending the request failed");
        }
        // header
        std::string headers;
        char ch;
        while (headers.size() < 8192)
        {
            if (::recv(fd, &ch, 1, 0) <= 0)
                break;
            headers += ch;
            if (headers.size() >= 4 &&
                headers.compare(headers.size() - 4, 4, "\r\n\r\n") == 0)
                break;
        }
        int status = -1;
        std::sscanf(headers.c_str(), "HTTP/%*d.%*d %d", &status);
        if (status != 200)
        {
            ::close(fd);
            char why[48];
            std::snprintf(why, sizeof(why), "HTTP %d", status);
            return fail(why);
        }
        std::uint64_t total = 0;
        const std::size_t cl = headers.find("Content-Length:");
        if (cl != std::string::npos)
            total = std::strtoull(headers.c_str() + cl + 15, nullptr, 10);
        {
            ::pthread_mutex_lock(&mutex_);
            items_[static_cast<std::size_t>(id)].total_bytes = total;
            ::pthread_mutex_unlock(&mutex_);
        }
        // v101.118: Content-Type dagli header per la scelta dell'estensione
        std::string ctype;
        {
            const std::size_t ct = headers.find("Content-Type:");
            if (ct != std::string::npos)
            {
                const std::size_t b = headers.find_first_not_of(" \t", ct + 13);
                const std::size_t e = headers.find("\r\n", b);
                if (b != std::string::npos && e != std::string::npos)
                    ctype = headers.substr(b, e - b);
            }
        }
        // primo chunk in memoria: magic bytes per rinominare i placeholder
        char buf[16384];
        ssize_t first = ::recv(fd, buf, sizeof(buf), 0);
        if (first < 0)
            first = 0;
        dl_fix_dest(dest, ctype, headers, u.path,
                    std::string(buf, static_cast<std::size_t>(first)));
        {
            ::pthread_mutex_lock(&mutex_);
            items_[static_cast<std::size_t>(id)].dest = dest;
            ::pthread_mutex_unlock(&mutex_);
        }
        if (first == 0 && total == 0)
        {
            ::close(fd);
            return fail("Empty response");
        }
        FILE *out = std::fopen(dest.c_str(), "wb");
        if (!out)
        {
            ::close(fd);
            return fail("Write failed");
        }
        std::uint64_t got = 0;
        if (first > 0)
        {
            std::fwrite(buf, 1, static_cast<std::size_t>(first), out);
            got = static_cast<std::uint64_t>(first);
        }
        while (!quit_)
        {
            const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            std::fwrite(buf, 1, static_cast<std::size_t>(n), out);
            got += static_cast<std::uint64_t>(n);
            if (total && got >= total)
                break;
            ::pthread_mutex_lock(&mutex_);
            items_[static_cast<std::size_t>(id)].done_bytes = got;
            ::pthread_mutex_unlock(&mutex_);
            if ((got >> 14) % 32 == 0)
                write_state();
        }
        ::pthread_mutex_lock(&mutex_);
        items_[static_cast<std::size_t>(id)].done_bytes = got;
        ::pthread_mutex_unlock(&mutex_);
        std::fclose(out);
        ::close(fd);
        if (got == 0)
            return fail("Empty response"); // v101.118: corpo vuoto = errore
        ::pthread_mutex_lock(&mutex_);
        items_[static_cast<std::size_t>(id)].state = 2;
        ::pthread_mutex_unlock(&mutex_);
        write_state();
    }

    // Stato coda in JSON per le API HTTP (compatibili con l'ELF originale).
    void write_state()
    {
        std::string j = "{\"ok\":true,\"items\":[";
        {
            ::pthread_mutex_lock(&mutex_);
            for (std::size_t i = 0; i < items_.size(); ++i)
            {
                const DownloadItem &it = items_[i];
                if (i)
                    j += ',';
                char num[128];
                std::snprintf(num, sizeof(num),
                              "\"done\":%llu,\"total\":%llu,\"state\":%d",
                              static_cast<unsigned long long>(it.done_bytes),
                              static_cast<unsigned long long>(it.total_bytes), it.state);
                j += "{\"name\":\"";
                for (char c : it.name)
                    if (c != '"' && c != '\\')
                        j += c;
                j += "\",\"url\":\"";
                for (char c : it.url)
                    if (c != '"' && c != '\\')
                        j += c;
                j += "\",";
                j += num;
                j += '}';
            }
            ::pthread_mutex_unlock(&mutex_);
        }
        j += "]}";
        ::mkdir(psplay::dp("/data/ps_play"), 0755);
        FILE *f = std::fopen(psplay::dp("/data/ps_play/downloads_state.json"), "wb");
        if (f)
        {
            std::fwrite(j.data(), 1, j.size(), f);
            std::fclose(f);
        }
    }

    std::vector<DownloadItem> items_;
    mutable pthread_mutex_t mutex_;
    pthread_t thread_;
    bool quit_ = false;
};

// ---------------------------------------------------------------------------------------
// v7.78: telecomando del servizio di download in background (payload ppdl, 127.0.0.1:2126)
class BgDl
{
  public:
    static BgDl &get()
    {
        static BgDl b;
        return b;
    }
    // v9.68: pause / resume a download of the background helper (ids >= PP_DL_REMOTE_BASE)
    static void command(const char *verb, int id)
    {
        std::string out;
        ask(std::string(verb) + " " + std::to_string(id - PP_DL_REMOTE_BASE), out);
    }
    static constexpr int kPort = 2126;

    bool enabled()
    {
        load_setting();
        return enabled_;
    }
    void set_enabled(bool on)
    {
        load_setting();
        enabled_ = on;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/bgdl.txt"), "wb"))
        {
            std::fprintf(f, "%d\n", on ? 1 : 0);
            std::fclose(f);
        }
    }
    // link diretto: il percorso (senza ?query) finisce con un'estensione di file nota
    static bool is_direct(const std::string &url)
    {
        if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
            return false;
        std::string path = url.substr(0, url.find_first_of("?#"));
        const std::size_t slash = path.rfind('/'), dot = path.rfind('.');
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
            return false;
        std::string ext = path.substr(dot + 1);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static const char *const k[] = {"pkg", "ffpkg", "exfat", "ffpfs", "ffpfsc", "zip", "rar", "7z", "iso",
                                        "bin", "img", "chd", "cue", "lz4", "tar", "gz", "xz", "mp4", "mkv",
                                        "avi", "mov", "mp3", "flac", "elf", "apk", "cso", "pbp", "nsp", "xci"};
        for (const char *e : k)
            if (ext == e)
                return true;
        return false;
    }
    // accoda verso il servizio (non blocca): ritorna l'id provvisorio
    int add(const std::string &name, const std::string &url, const std::string &dir, int resolve = 0)
    {
        start();
        ::pthread_mutex_lock(&mx_);
        Pending p;
        p.name = name;
        p.url = url;
        p.dir = dir;
        p.resolve = resolve; // v8.02: la pagina dell'host la risolve il servizio
        p.since = ::time(nullptr);
        p.tmp_id = PP_DL_REMOTE_BASE + 50000 + (++seq_);
        pending_.push_back(p);
        const int id = p.tmp_id;
        ::pthread_mutex_unlock(&mx_);
        return id;
    }
    // v8.07: usate dal lato torrent (BtRemote)
    bool ask_public(const std::string &cmd, std::string &out) { return ask(cmd, out); }
    bool service_v3() const { return v3_; }
    // v8.45: one command to the service (browser scan)
    static bool query(const std::string &cmd, std::string &out) { return ask(cmd, out); }
    // v1.004: the elevated browser-scan payload listens on 9022 (BSCAN/BSTAT/BSTOP). It can read the system browser's
    // memory; ppdl could not. launch it once, then talk to it here.
    static bool scan_query(const std::string &cmd, std::string &out)
    {
        out.clear();
        int s = dial(9022);
        if (s < 0) { if (!scan_launch()) return false; for (int i = 0; i < 20 && s < 0; ++i) { usleep(150000); s = dial(9022); } }
        if (s < 0) return false;
        const std::string line = cmd + "\n";
        if (::send(s, line.data(), line.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(line.size())) { ::close(s); return false; }
        char buf[2048];
        for (;;) { const ssize_t r = ::recv(s, buf, sizeof buf, 0); if (r <= 0) break; out.append(buf, (std::size_t)r); if (out.find('\n') != std::string::npos) break; }
        ::close(s);
        return !out.empty();
    }
    // v1.005 b36: a multi-line reply (until the service closes the connection) - no launch and no wait: if bckscan is
    // not listening this returns false at once (the main thread calls it every 2 s from Payload Hub > Running)
    static bool scan_query_all(const std::string &cmd, std::string &out)
    {
        out.clear();
        const int s = dial(9022);
        if (s < 0) return false;
        timeval tv{2, 0};
        ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        const std::string line = cmd + "\n";
        if (::send(s, line.data(), line.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(line.size())) { ::close(s); return false; }
        char buf[4096];
        for (;;) { const ssize_t r = ::recv(s, buf, sizeof buf, 0); if (r <= 0) break; out.append(buf, (std::size_t)r); if (out.size() > (1u << 20)) break; }
        ::close(s);
        return !out.empty();
    }
    static bool scan_launch()
    {
        const int s = dial(9021);
        if (s < 0) { PPL_W("bgdl", "elfldr (:9021) not reachable: the scan payload was not started"); return false; }
        std::size_t off = 0;
        while (off < g_bckscan_elf_len)
        {
            const ssize_t w = ::send(s, g_bckscan_elf + off, g_bckscan_elf_len - off, MSG_NOSIGNAL);
            if (w <= 0) break;
            off += (std::size_t)w;
        }
        ::close(s);
        PPL_I("bgdl", "browser-scan payload sent to elfldr (%zu/%lu bytes)", off, g_bckscan_elf_len);
        return off == g_bckscan_elf_len;
    }
    // avvia il thread (anche solo per scoprire un servizio gia' attivo)
    void start()
    {
        if (started_)
            return;
        started_ = true;
        pp_dl_set_remote(&BgDl::c_list, &BgDl::c_cmd, &BgDl::c_active);
        pthread_attr_t a;
        ::pthread_attr_init(&a);
        ::pthread_attr_setstacksize(&a, 256 << 10);
        pthread_t t;
        if (::pthread_create(&t, &a, &BgDl::thread_main, this) == 0)
            ::pthread_detach(t);
        ::pthread_attr_destroy(&a);
    }

  private:
    struct Pending
    {
        std::string name, url, dir;
        time_t since = 0;
        int tmp_id = 0;
        int resolve = 0; // v8.02
    };
    pthread_mutex_t mx_ = PTHREAD_MUTEX_INITIALIZER;
    std::vector<pp_dl_info> cache_;
    std::vector<Pending> pending_;
    std::vector<std::pair<std::string, int>> cmds_;
    bool started_ = false, loaded_ = false, enabled_ = true, alive_ = false;
    int replace_tries_ = 0;                  // v8.04
    bool v3_ = false;                        // v8.07: il servizio ospita i torrent
    bool old_warned_ = false, old_stuck_ = false;
    time_t launched_ = 0;
    int seq_ = 0;

    void load_setting()
    {
        if (loaded_)
            return;
        loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/bgdl.txt"), "rb"))
        {
            int v = 1;
            if (std::fscanf(f, "%d", &v) == 1)
                enabled_ = v != 0;
            std::fclose(f);
        }
    }

    // ---- agganci del motore (thread dell'interfaccia: solo cache)
    static int c_list(pp_dl_info *out, int max)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        int n = 0;
        for (const pp_dl_info &i : b.cache_)
            if (n < max)
                out[n++] = i;
        for (const Pending &p : b.pending_)
            if (n < max)
            {
                pp_dl_info &o = out[n++];
                std::memset(&o, 0, sizeof(o));
                o.id = p.tmp_id;
                o.state = PP_DL_QUEUED;
                std::snprintf(o.url, sizeof(o.url), "%s", p.url.c_str());
                std::snprintf(o.label, sizeof(o.label), "%s", p.name.c_str());
                std::snprintf(o.err, sizeof(o.err), "waiting for the background service");
                std::snprintf(o.source, sizeof(o.source), "BG");
                o.total = -1;
            }
        ::pthread_mutex_unlock(&b.mx_);
        return n;
    }
    static void c_cmd(const char *verb, int id)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        b.cmds_.push_back({verb, id});
        ::pthread_mutex_unlock(&b.mx_);
    }
    static int c_active(void)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        int n = static_cast<int>(b.pending_.size());
        for (const pp_dl_info &i : b.cache_)
            if (i.state == PP_DL_QUEUED || i.state == PP_DL_ACTIVE)
                ++n;
        ::pthread_mutex_unlock(&b.mx_);
        return n;
    }

    // ---- rete (solo nel thread del telecomando)
    static int dial(int port)
    {
        const int s = ::socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
            return -1;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<std::uint16_t>(port));
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const int fl = ::fcntl(s, F_GETFL, 0);
        ::fcntl(s, F_SETFL, fl | O_NONBLOCK);
        int rc = ::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a));
        if (rc != 0 && errno == EINPROGRESS)
        {
            pollfd p{s, POLLOUT, 0};
            int err = 0;
            socklen_t el = sizeof(err);
            rc = (::poll(&p, 1, 700) == 1 && ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) ? 0 : -1;
        }
        if (rc != 0)
        {
            ::close(s);
            return -1;
        }
        ::fcntl(s, F_SETFL, fl);
        timeval tv{3, 0};
        ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        return s;
    }
    static bool ask(const std::string &cmd, std::string &out)
    {
        out.clear();
        const int s = dial(kPort);
        if (s < 0)
            return false;
        const std::string line = cmd + "\n";
        if (::send(s, line.data(), line.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(line.size()))
        {
            ::close(s);
            return false;
        }
        char buf[4096];
        for (;;)
        {
            const ssize_t r = ::recv(s, buf, sizeof(buf), 0);
            if (r <= 0)
                break;
            out.append(buf, static_cast<std::size_t>(r));
            if (cmd == "LIST" ? (out.size() >= 2 && out.compare(out.size() - 2, 2, ".\n") == 0)
                              : out.find('\n') != std::string::npos)
                break;
        }
        ::close(s);
        return !out.empty();
    }
    // avvia il servizio: il payload va a elfldr come gli altri
    void launch()
    {
        launched_ = ::time(nullptr);
        // v8.04: il servizio e' incorporato nell'app (stessa versione, niente file vecchi nel pacchetto)
        std::vector<char> elf(reinterpret_cast<const char *>(g_ppdl_elf),
                              reinterpret_cast<const char *>(g_ppdl_elf) + g_ppdl_elf_len);
        const int s = dial(9021);
        if (s < 0)
        {
            PPL_W("bgdl", "elfldr (:9021) non raggiungibile: servizio non avviato");
            return;
        }
        std::size_t off = 0;
        while (off < elf.size())
        {
            const ssize_t w = ::send(s, elf.data() + off, elf.size() - off, MSG_NOSIGNAL);
            if (w <= 0)
                break;
            off += static_cast<std::size_t>(w);
        }
        ::close(s);
        PPL_I("bgdl", "servizio in background inviato a elfldr (%zu/%zu byte)", off, elf.size());
    }
    void parse_list(const std::string &txt)
    {
        std::vector<pp_dl_info> v;
        std::size_t p = 0;
        while (p < txt.size())
        {
            const std::size_t e = txt.find('\n', p);
            const std::string line = txt.substr(p, e == std::string::npos ? std::string::npos : e - p);
            p = e == std::string::npos ? txt.size() : e + 1;
            if (line.empty() || line == ".")
                continue;
            std::vector<std::string> f;
            std::size_t q = 0;
            for (;;)
            {
                const std::size_t t = line.find('\t', q);
                f.push_back(line.substr(q, t == std::string::npos ? std::string::npos : t - q));
                if (t == std::string::npos)
                    break;
                q = t + 1;
            }
            if (f.size() < 7)
                continue;
            pp_dl_info o;
            std::memset(&o, 0, sizeof(o));
            o.id = PP_DL_REMOTE_BASE + std::atoi(f[0].c_str());
            o.state = std::atoi(f[1].c_str());
            o.have = std::atol(f[2].c_str());
            o.total = std::atol(f[3].c_str());
            o.kbps = static_cast<float>(std::atof(f[4].c_str()));
            std::snprintf(o.dest, sizeof(o.dest), "%s", f[5].c_str());
            std::snprintf(o.label, sizeof(o.label), "%s", f[6].c_str());
            if (f.size() > 7)
                std::snprintf(o.err, sizeof(o.err), "%s", f[7].c_str());
            if (f.size() > 8) // v8.08: URL (serve all'app per aprire il browser sul captcha)
                std::snprintf(o.url, sizeof(o.url), "%s", f[8].c_str());
            std::snprintf(o.source, sizeof(o.source), "BG");
            bg_notify(o); // v9.60: console notification every 10%
            v.push_back(o);
        }
        ::pthread_mutex_lock(&mx_);
        cache_.swap(v);
        ::pthread_mutex_unlock(&mx_);
    }
    // v9.60: "Background download 30%: name" every 10%, "Download Complete 100%" at the end (console notifications)
    struct NotifyReq { char pad[45]; char message[3075]; };
    static void bg_notify(const pp_dl_info &o)
    {
        static std::map<int, int> last;
        if (o.total <= 0) return;
        const int pct = static_cast<int>(static_cast<double>(o.have) * 100.0 / static_cast<double>(o.total));
        const int dec = std::min(10, pct / 10);
        auto it = last.find(o.id);
        if (it == last.end()) { last[o.id] = dec; return; } // already running when PS Play started: no burst
        if (dec <= it->second) return;
        it->second = dec;
        NotifyReq r;
        std::memset(&r, 0, sizeof(r));
        if (dec >= 10) std::snprintf(r.message, sizeof(r.message), "Download Complete 100%%\n%s", o.label);
        else std::snprintf(r.message, sizeof(r.message), "Background download %d%%\n%s", dec * 10, o.label);
        sceKernelSendNotificationRequest(0, &r, sizeof(r), 0);
    }
    static void *thread_main(void *self)
    {
        static_cast<BgDl *>(self)->run();
        return nullptr;
    }
    void run()
    {
        int idle = 0;
        for (;;)
        {
            ::usleep(1000 * 1000);
            ::pthread_mutex_lock(&mx_);
            std::vector<Pending> pend = pending_;
            std::vector<std::pair<std::string, int>> cmds;
            cmds.swap(cmds_);
            ::pthread_mutex_unlock(&mx_);
            // il servizio e' vivo? (ogni secondo se c'e' lavoro, altrimenti ogni 5 s)
            std::string out;
            if (!pend.empty() || !cmds.empty() || alive_ || ++idle >= 5)
            {
                idle = 0;
                alive_ = ask("PING", out) && out.rfind("PONG ppdl", 0) == 0;
                v3_ = alive_ && out.rfind("PONG ppdl 3", 0) == 0; // v8.07: servizio col torrent
                // v8.02/v8.04: un servizio v1 non sa risolvere gli host: sostituiscilo, ma al
                // massimo 2 volte per sessione (prima andava in loop ogni secondo)
                if (alive_ && (!v3_ || out.rfind("PONG ppdl 3.1", 0) != 0)) // v8.45: older than 3.1 (no browser scan) is replaced
                {
                    if (replace_tries_ < 2)
                    {
                        ++replace_tries_;
                        std::string q;
                        ask("QUIT", q);
                        PPL_I("bgdl", "servizio vecchio (%s): chiuso, avvio la versione incorporata (%d/2)",
                              out.c_str(), replace_tries_);
                        alive_ = false;
                        launched_ = 0;
                    }
                    else
                    {
                        if (!old_warned_)
                            PPL_W("bgdl", "servizio vecchio ancora attivo: i download restano all'app");
                        old_warned_ = true;
                        alive_ = false;
                        old_stuck_ = true;
                    }
                }
            }
            if (!alive_ && !old_stuck_ && !pend.empty() && ::time(nullptr) - launched_ > 15)
                launch();
            for (const auto &c : cmds)
                if (alive_)
                    ask(c.first + (c.first == "CLEAR" ? std::string() : " " + std::to_string(c.second)), out);
            for (const Pending &p : pend)
            {
                bool done = false;
                if (alive_)
                {
                    // b63: the service restores host links PAUSED at its restart and folds a new ADD of the same URL into
                    // that paused entry (nothing runs: "Resolving the host link" for ever, no system browser). Resume it first.
                    {
                        int paused_id = -1;
                        ::pthread_mutex_lock(&mx_);
                        for (const pp_dl_info &c : cache_)
                            if (c.state == PP_DL_PAUSED && p.url == c.url) { paused_id = c.id - PP_DL_REMOTE_BASE; break; }
                        ::pthread_mutex_unlock(&mx_);
                        if (paused_id >= 0)
                        {
                            std::string ro;
                            ask("RESUME " + std::to_string(paused_id), ro);
                            PPL_I("bgdl", "%s: same link paused in the service (id %d) - resumed (%s)", p.name.c_str(), paused_id, ro.c_str());
                        }
                    }
                    // v8.02: url, cartella, nome file (vuoto), etichetta, resolve
                    const std::string cmd = "ADD\t" + p.url + "\t" + p.dir + "\t\t" + p.name + "\t" +
                                            (p.resolve ? "1" : "0");
                    done = ask(cmd, out) && out.rfind("OK", 0) == 0;
                    PPL_I("bgdl", "%s -> servizio: %s", p.name.c_str(), done ? "accodato" : out.c_str());
                }
                else if (::time(nullptr) - p.since > 20)
                {
                    // rete di sicurezza: il servizio non risponde, il download resta all'app
                    pp_dl_add_ex(p.url.c_str(), p.dir.c_str(), nullptr, p.name.c_str(), "APP", p.resolve ? 1 : 0);
                    PPL_W("bgdl", "servizio assente da 20 s: %s scaricato dall'app", p.name.c_str());
                    done = true;
                }
                if (done)
                {
                    ::pthread_mutex_lock(&mx_);
                    for (std::size_t i = 0; i < pending_.size(); ++i)
                        if (pending_[i].tmp_id == p.tmp_id)
                        {
                            pending_.erase(pending_.begin() + static_cast<long>(i));
                            break;
                        }
                    ::pthread_mutex_unlock(&mx_);
                }
            }
            if (alive_ && ask("LIST", out))
                parse_list(out);
            else if (!alive_)
            {
                ::pthread_mutex_lock(&mx_);
                cache_.clear();
                ::pthread_mutex_unlock(&mx_);
            }
        }
    }
};

// v7.13: stessa interfaccia di prima, motore = pp_dl_engine dell'ELF PS Play 3.0
class Downloader
{
  public:
    static const char *kDir() { return psplay::dl_dir(); } // v8.70

    // avvia il motore: carica la coda salvata e riprende i download interrotti
    void ensure()
    {
        if (!on_)
        {
            pp_dl_engine_init();
            on_ = true;
            BgDl::get().start(); // v7.78: mostra anche i download del servizio gia' attivo
        }
    }

    int add(const std::string &name, const std::string &url) { return add_to(name, url, kDir()); }
    // v9.99: into a chosen folder - the Shop's /data/homebrew or a USB drive root. add() used kDir() for everything, so
    // every Shop download landed in ps_play/downloads whatever was chosen (the user's 5th report, engine.log in log #50)
    int add_to(const std::string &name, const std::string &url, const std::string &dir_in)
    {
        ensure();
        const std::string dir = dir_in.empty() ? std::string(kDir()) : dir_in;
        ::mkdir(dir.c_str(), 0777);
        if (BgDl::get().enabled()) // v7.78/v8.02: continua ad app chiusa, anche per gli host
            return BgDl::get().add(name, url, dir, BgDl::is_direct(url) ? 0 : 1);
        const auto t0 = std::chrono::steady_clock::now(); // v7.62: durata dell'accodamento
        const int id = pp_dl_add_ex(url.c_str(), dir.c_str(), nullptr, name.c_str(), "APP", 1);
        const long ms = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::steady_clock::now() - t0).count());
        if (ms > 50)
            PPL_W("dl", "accodamento lento: %ld ms per %s (lucchetto del motore occupato)", ms, name.c_str());
        if (id < 0)
            PPL_W("dl", "non accodato (coda piena o URL non valido): %s", redact_url(url).c_str());
        return id;
    }

    std::vector<DownloadItem> snapshot() const
    {
        std::vector<DownloadItem> v;
        if (!on_)
            return v;
        pp_dl_info info[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            DownloadItem it;
            it.name = info[i].label;
            it.url = info[i].url;
            it.dest = info[i].dest;
            it.done_bytes = info[i].have > 0 ? static_cast<std::uint64_t>(info[i].have) : 0;
            it.total_bytes = info[i].total > 0 ? static_cast<std::uint64_t>(info[i].total) : 0;
            switch (info[i].state)
            {
            case PP_DL_ACTIVE:
                it.state = 1;
                break;
            case PP_DL_DONE:
                it.state = 2;
                break;
            case PP_DL_ERROR:
            case PP_DL_CANCELED:
                it.state = -1;
                break;
            default: // in coda o in pausa
                it.state = 0;
                break;
            }
            it.error = info[i].err;
            it.info = info[i].source;
            v.push_back(std::move(it));
        }
        return v;
    }

    void clear_finished()
    {
        if (on_)
            pp_dl_clear_finished();
    }

  private:
    bool on_ = false;
};

} // namespace psplay
