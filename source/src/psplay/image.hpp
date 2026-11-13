// PS Play 3.0 - Decoder PNG (8-bit RGB/RGBA, non interlacciato) e texture GL.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "zlib/zlib.h"
#include "psplay/paths.hpp"
#include "psplay/net.hpp"

#include <GL/glcorearb.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <pthread.h>
#include <sys/stat.h>
#include <string>
#include <vector>

namespace psplay
{

namespace img_detail
{

inline std::uint32_t be32(const std::uint8_t *p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

inline int paeth(int a, int b, int c)
{
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

} // namespace img_detail

// Decodifica PNG in RGBA8. Supporta color type 6 (RGBA) e 2 (RGB), 8 bit,
// niente interlacciamento: copre icon0.png e gli screenshot PNG della console.
inline bool png_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                       int &h)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 32 || sz > 64L * 1024 * 1024)
    {
        std::fclose(f);
        return false;
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(sz));
    if (std::fread(file.data(), 1, file.size(), f) != file.size())
    {
        std::fclose(f);
        return false;
    }
    std::fclose(f);
    static const std::uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    if (std::memcmp(file.data(), kSig, 8) != 0)
        return false;

    int width = 0, height = 0, bit_depth = 0, color_type = 0, interlace = 1;
    std::vector<std::uint8_t> idat;
    std::size_t at = 8;
    while (at + 12 <= file.size())
    {
        const std::uint32_t len = img_detail::be32(&file[at]);
        const std::uint8_t *type = &file[at + 4];
        if (at + 12 + len > file.size())
            break;
        if (std::memcmp(type, "IHDR", 4) == 0)
        {
            width = static_cast<int>(img_detail::be32(&file[at + 8]));
            height = static_cast<int>(img_detail::be32(&file[at + 12]));
            bit_depth = file[at + 16];
            color_type = file[at + 17];
            interlace = file[at + 20];
        }
        else if (std::memcmp(type, "IDAT", 4) == 0)
            idat.insert(idat.end(), file.begin() + at + 8,
                        file.begin() + at + 8 + len);
        else if (std::memcmp(type, "IEND", 4) == 0)
            break;
        at += 12 + len;
    }
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || bit_depth != 8 ||
        interlace != 0 || (color_type != 6 && color_type != 2) || idat.empty() ||
        idat.size() > (64u << 20)) // v7.96: IDAT oltre 64 MB: rifiutato
        return false;

    const int bpp = color_type == 6 ? 4 : 3;
    const std::size_t stride = static_cast<std::size_t>(width) * bpp;
    std::vector<std::uint8_t> raw((stride + 1) * static_cast<std::size_t>(height));
    psplay::crumb(std::string("png-inflate:") + path);
    uLongf raw_len = static_cast<uLongf>(raw.size());
    if (::uncompress(raw.data(), &raw_len, idat.data(),
                     static_cast<uLong>(idat.size())) != Z_OK ||
        raw_len != raw.size())
        return false;

    // defilter
    std::vector<std::uint8_t> recon(stride * static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y)
    {
        const std::uint8_t filter = raw[y * (stride + 1)];
        const std::uint8_t *src = &raw[y * (stride + 1) + 1];
        std::uint8_t *dst = &recon[static_cast<std::size_t>(y) * stride];
        const std::uint8_t *up = y ? &recon[static_cast<std::size_t>(y - 1) * stride] : nullptr;
        for (std::size_t x = 0; x < stride; ++x)
        {
            const int a = x >= static_cast<std::size_t>(bpp) ? dst[x - bpp] : 0;
            const int b = up ? up[x] : 0;
            const int c = (up && x >= static_cast<std::size_t>(bpp)) ? up[x - bpp] : 0;
            int v = src[x];
            switch (filter)
            {
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) >> 1; break;
            case 4: v += img_detail::paeth(a, b, c); break;
            default: break;
            }
            dst[x] = static_cast<std::uint8_t>(v);
        }
    }

    rgba.resize(static_cast<std::size_t>(width) * height * 4);
    for (std::size_t i = 0, n = static_cast<std::size_t>(width) * height; i < n; ++i)
    {
        rgba[i * 4 + 0] = recon[i * bpp + 0];
        rgba[i * 4 + 1] = recon[i * bpp + 1];
        rgba[i * 4 + 2] = recon[i * bpp + 2];
        rgba[i * 4 + 3] = bpp == 4 ? recon[i * bpp + 3] : 255;
    }
    w = width;
    h = height;
    return true;
}

extern "C"
{
void njInit(void);
int njDecode(const void *jpeg, const int size);
int njGetWidth(void);
int njGetHeight(void);
int njIsColor(void);
unsigned char *njGetImage(void);
void njDone(void);
}

// nanojpeg ha uno stato globale: un solo lucchetto per tutte le decodifiche
inline pthread_mutex_t &nj_mutex()
{
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    return m;
}

// v7.68: JPEG baseline gia' in memoria (miniature EXIF). false se progressivo o non valido.
inline bool jpeg_decode_mem(const std::uint8_t *data, std::size_t size, std::vector<std::uint8_t> &rgba,
                            int &w, int &h)
{
    if (!data || size < 64 || size > (4u << 20) || data[0] != 0xFF || data[1] != 0xD8)
        return false;
    for (std::size_t i = 0; i + 1 < size; ++i) // solo baseline: nanojpeg non regge il resto
        if (data[i] == 0xFF && data[i + 1] >= 0xC1 && data[i + 1] <= 0xCF && data[i + 1] != 0xC4 &&
            data[i + 1] != 0xC8 && data[i + 1] != 0xCC)
            return false;
    ::pthread_mutex_lock(&nj_mutex());
    njInit();
    const bool ok = njDecode(data, static_cast<int>(size)) == 0;
    if (ok)
    {
        w = njGetWidth();
        h = njGetHeight();
        const unsigned char *img = njGetImage();
        const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        rgba.resize(n * 4);
        for (std::size_t i = 0; i < n; ++i)
        {
            if (njIsColor())
            {
                rgba[i * 4 + 0] = img[i * 3 + 0];
                rgba[i * 4 + 1] = img[i * 3 + 1];
                rgba[i * 4 + 2] = img[i * 3 + 2];
            }
            else
                rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = img[i];
            rgba[i * 4 + 3] = 255;
        }
    }
    njDone();
    ::pthread_mutex_unlock(&nj_mutex());
    return ok && w > 0 && h > 0;
}

// Decodifica JPEG baseline (nanojpeg) in RGBA8.
inline bool jpeg_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                        int &h)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 64 || sz > 32L * 1024 * 1024)
    {
        std::fclose(f);
        return false;
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(sz));
    if (std::fread(file.data(), 1, file.size(), f) != file.size())
    {
        std::fclose(f);
        return false;
    }
    std::fclose(f);
    psplay::crumb(std::string("njDecode:") + path);
    // v7.10: nanojpeg ha uno stato globale e ora decodificano anche i thread delle copertine
    pthread_mutex_t &nj_lock = nj_mutex(); // v7.68: condiviso con jpeg_decode_mem
    ::pthread_mutex_lock(&nj_lock);
    struct Unlock
    {
        pthread_mutex_t *m;
        ~Unlock()
        {
            ::pthread_mutex_unlock(m);
        }
    } nj_unlock{&nj_lock};
    njInit();
    const bool ok = njDecode(file.data(), static_cast<int>(file.size())) == 0;
    if (!ok)
    {
        njDone();
        return false;
    }
    w = njGetWidth();
    h = njGetHeight();
    const unsigned char *img = njGetImage();
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    rgba.resize(n * 4);
    if (njIsColor())
        for (std::size_t i = 0; i < n; ++i)
        {
            rgba[i * 4 + 0] = img[i * 3 + 0];
            rgba[i * 4 + 1] = img[i * 3 + 1];
            rgba[i * 4 + 2] = img[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }
    else
        for (std::size_t i = 0; i < n; ++i)
        {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = img[i];
            rgba[i * 4 + 3] = 255;
        }
    njDone();
    return true;
}

// v7.28: JPEG progressivi/estesi e WebP (src/psplay/image_ff.cpp)
bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h);
// v8.36: one frame of a video as a thumbnail
bool video_thumb_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);
inline bool is_video_path(const std::string &p)
{
    const std::size_t d = p.rfind('.');
    if (d == std::string::npos) return false;
    std::string e = p.substr(d + 1);
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == "mp4" || e == "mkv" || e == "mov" || e == "m4v" || e == "webm" || e == "avi";
}
// b98: audio files - their embedded cover is read as the frame of a video (Recents, Music)
inline bool is_audio_path(const std::string &p)
{
    const std::size_t d = p.rfind('.');
    if (d == std::string::npos) return false;
    std::string e = p.substr(d + 1);
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == "mp3" || e == "m4a" || e == "flac" || e == "ogg" || e == "opus" || e == "aac" || e == "wma" || e == "aiff" || e == "ape" || e == "wv";
}
// v8.33: max_side > 0 = the caller needs at most this size (JPEGs are decoded already reduced)
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);

// v7.93: una sola decodifica immagine alla volta. I decoder (nanojpeg, PNG+zlib, FFmpeg)
// hanno stato condiviso non rientrante; quattro cover_worker in parallelo corrompevano la
// memoria (crash SIGILL/SIGSEGV con rip invalido). La guardia si rilascia a ogni return.
inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h, int max_side = 0)
{
    static pthread_mutex_t g_decode_mx = PTHREAD_MUTEX_INITIALIZER;
    struct DecLock {
        DecLock() { ::pthread_mutex_lock(&g_decode_mx); }
        ~DecLock() { ::pthread_mutex_unlock(&g_decode_mx); }
    } dec_lock;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    unsigned char magic[32] = {0};
    std::fread(magic, 1, sizeof(magic), f);
    std::fclose(f);
    if (magic[0] == 0x89 && magic[1] == 'P')
    {
        // v8.75: size first - a huge PNG decoded at full size ran out of memory (SIGILL in operator new, v8.74 log)
        const unsigned long long pw = (static_cast<unsigned>(magic[16]) << 24) | (magic[17] << 16) | (magic[18] << 8) | magic[19];
        const unsigned long long ph = (static_cast<unsigned>(magic[20]) << 24) | (magic[21] << 16) | (magic[22] << 8) | magic[23];
        if (pw * ph > 150000000ULL) return false; // absurd sizes: refused, the caller shows the icon
        if (max_side > 0 && (pw * ph > 16000000ULL || pw > static_cast<unsigned long long>(max_side) * 2 || ph > static_cast<unsigned long long>(max_side) * 2))
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side);
        if (pw * ph > 4000000ULL) // v8.95: 4K game art (pic0/pic1) - reduced decode even when no size was asked
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side > 0 ? max_side : 2048);
        return png_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    if (!std::memcmp(magic, "RIFF", 4) && !std::memcmp(magic + 8, "WEBP", 4))
        return max_side > 0 ? image_decode_ffmpeg_max(path, rgba, w, h, max_side) : image_decode_ffmpeg(path, rgba, w, h); // v7.28 / v8.75
    if (magic[0] == 0xff && magic[1] == 0xd8 && max_side > 0) // v8.33: reduced decode, any size
        return image_decode_ffmpeg_max(path, rgba, w, h, max_side);
    if (magic[0] == 0xff && magic[1] == 0xd8)
    {
        struct stat jst {};
        if (::stat(path.c_str(), &jst) == 0 && jst.st_size > (6 << 20))
            return image_decode_ffmpeg(path, rgba, w, h); // v7.28: FFmpeg
        // v7.3: nanojpeg supporta SOLO baseline. I JPEG progressivi/estesi (foto da
        // telefono) lo mandano in crash -> marcatore SOF non-baseline = icona, non crash.
        if (FILE *jf = std::fopen(path.c_str(), "rb"))
        {
            // v7.19: 64 KB sull'heap (prima sullo stack, ora si decodifica anche nei thread)
            std::vector<unsigned char> head_buf(65536);
            unsigned char *head = head_buf.data();
            const std::size_t rn = std::fread(head, 1, head_buf.size(), jf);
            std::fclose(jf);
            for (std::size_t i = 0; i + 1 < rn; ++i)
                if (head[i] == 0xFF &&
                    ((head[i + 1] == 0xC1 || head[i + 1] == 0xC2) || head[i + 1] == 0xC3 ||
                     head[i + 1] == 0xC5 || head[i + 1] == 0xC6 || head[i + 1] == 0xC7 ||
                     head[i + 1] == 0xC9 || head[i + 1] == 0xCA || head[i + 1] == 0xCB ||
                     head[i + 1] == 0xCC || head[i + 1] == 0xCD))
                    return image_decode_ffmpeg(path, rgba, w, h); // v7.28: progressivo -> FFmpeg
        }
        return jpeg_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    // v8.75: any other format (TIFF, TGA, BMP, GIF, HEIC, AVIF, ICO, ...): whatever FFmpeg can read
    return max_side > 0 ? image_decode_ffmpeg_max(path, rgba, w, h, max_side) : image_decode_ffmpeg(path, rgba, w, h);
}

// Percorso cache locale di una copertina remota.
inline std::string cover_path(const std::string &url)
{
    std::uint32_t h = 2166136261u;
    for (char c : url)
        h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
    char name[64];
    std::snprintf(name, sizeof(name), "/covers/%08x.img", h);
    return std::string(dp("/data/ps_play")) + name;
}

// Scarica la copertina su disco se manca (chiamare fuori dal frame critico).
inline void prefetch_cover(const std::string &url)
{
    if (url.empty() || url.rfind("http", 0) != 0)
        return;
    const std::string path = cover_path(url);
    FILE *t = std::fopen(path.c_str(), "rb");
    if (t)
    {
        std::fclose(t);
        return;
    }
    std::string body;
    psplay::crumb(std::string("prefetch:") + url);
    if (http_get(url, body, 3 << 20) != 200 || body.size() < 100)
        return;
    psplay::crumb("prefetch:ok");
    ::mkdir((std::string(dp("/data/ps_play")) + "/covers").c_str(), 0755);
    FILE *f = std::fopen(path.c_str(), "wb");
    if (f)
    {
        std::fwrite(body.data(), 1, body.size(), f);
        std::fclose(f);
    }
}

inline std::uint32_t load_texture(const std::string &path);

// Texture di una copertina remota (0 finche' non scaricata/decodificata).
inline std::uint32_t load_cover(const std::string &url)
{
    if (url.empty())
        return 0;
    const std::string path = cover_path(url);
    FILE *t = std::fopen(path.c_str(), "rb");
    if (!t)
        return 0;
    std::fclose(t);
    return load_texture(path);
}

// Texture GL da file PNG, con cache (0 = non caricabile). Solo dal thread UI.
inline std::uint32_t load_texture(const std::string &path)
{
    static std::map<std::string, std::uint32_t> cache;
    const auto it = cache.find(path);
    if (it != cache.end())
        return it->second;
    std::vector<std::uint8_t> rgba;
    int w = 0, h = 0;
    std::uint32_t tex = 0;
    if (image_decode(path, rgba, w, h))
    {
        GLuint name = 0;
        glGenTextures(1, &name);
        glBindTexture(GL_TEXTURE_2D, name);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     rgba.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        tex = name;
    }
    cache[path] = tex;
    return tex;
}

// v1.005 b38: the same textures, decoded in a worker and uploaded here (UI thread) - 0 until ready. For images drawn every
// frame from a path that may not be decoded yet (emulator covers, the Shop title page): decoding them in the draw froze the
// UI (log #75: draw_emulators 250-290 ms frames on opening, shop title page stalls up to 19 s). At most 4 uploads per
// 16 ms window, so a page full of new covers fills in over a few frames instead of stopping on one.
inline std::uint32_t load_texture_async(const std::string &path)
{
    struct Ready { std::vector<std::uint8_t> rgba; int w = 0, h = 0; bool ok = false; };
    static std::map<std::string, std::uint32_t> done;       // UI thread only
    static std::set<std::string> queued;                    // UI thread only
    static std::mutex mx;
    static std::condition_variable cv;
    static std::deque<std::string> todo;                    // under mx
    static std::map<std::string, Ready> ready;              // under mx
    static bool started = false;
    static auto win = std::chrono::steady_clock::now();
    static int uploads = 0;
    const auto it = done.find(path);
    if (it != done.end()) return it->second;
    if (!started)
    {
        started = true;
        std::thread([] {
            for (;;)
            {
                std::string p;
                {
                    std::unique_lock<std::mutex> lk(mx);
                    cv.wait(lk, [] { return !todo.empty(); });
                    p = std::move(todo.front());
                    todo.pop_front();
                }
                Ready r;
                r.ok = image_decode(p, r.rgba, r.w, r.h);
                std::lock_guard<std::mutex> lk(mx);
                ready[p] = std::move(r);
            }
        }).detach();
    }
    if (queued.insert(path).second)
    {
        { std::lock_guard<std::mutex> lk(mx); todo.push_back(path); }
        cv.notify_one();
        return 0;
    }
    // upload: the requested image first, then whatever else is decoded (so nothing waits in memory for a row that scrolled
    // away), at most 4 per 16 ms window
    auto upload = [](Ready &r) -> std::uint32_t {
        if (!r.ok) return 0;
        GLuint name = 0;
        glGenTextures(1, &name);
        glBindTexture(GL_TEXTURE_2D, name);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, r.rgba.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return name;
    };
    const auto now = std::chrono::steady_clock::now();
    if (now - win > std::chrono::milliseconds(16)) { win = now; uploads = 0; }
    std::uint32_t mine = 0;
    bool have_mine = false;
    while (uploads < 4)
    {
        std::string p;
        Ready r;
        {
            std::lock_guard<std::mutex> lk(mx);
            if (ready.empty()) break;
            auto rit = !have_mine ? ready.find(path) : ready.end();
            if (rit == ready.end()) { if (!have_mine) have_mine = true; rit = ready.begin(); if (rit == ready.end()) break; }
            p = rit->first;
            r = std::move(rit->second);
            ready.erase(rit);
        }
        ++uploads;
        const std::uint32_t tex = upload(r);
        done[p] = tex;   // 0 for an unreadable file: not retried, like load_texture
        if (p == path) { mine = tex; have_mine = true; }
    }
    return mine;
}
// load_cover's async twin: the cached file of a remote cover, decoded in the background
inline std::uint32_t load_cover_async(const std::string &url)
{
    if (url.empty()) return 0;
    const std::string path = cover_path(url);
    if (FILE *t = std::fopen(path.c_str(), "rb")) { std::fclose(t); return load_texture_async(path); }
    return 0;
}

} // namespace psplay
