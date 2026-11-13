# v7.68 (d): Gallery - miniature leggere, niente piu' blocchi con album grandi
# Causa del blocco: 4 thread decodificavano in parallelo foto a piena risoluzione (12 MP =
# ~48 MB ciascuna, piu' i buffer del decodificatore; quelle progressive passano da FFmpeg
# senza limiti) e le miniature delle foto locali non venivano mai salvate: a ogni scorrimento
# si ridecodificava tutto. Ora, per i file locali:
#  1. miniatura gia' salvata su disco (<dati>/thumbs, RGB565 compresso zlib, pochi KB)
#  2. altrimenti la miniatura EXIF incorporata nella foto (160x120 circa, istantanea)
#  3. altrimenti decodifica completa, ma UNA ALLA VOLTA per i file oltre 1 MB
#  e il risultato di 2 e 3 viene salvato su disco per le aperture successive.
# In piu': gli screenshot e le registrazioni della console (/user/av_contents) si cercano piu'
# in profondita' (4 livelli invece di 2).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

# ---- image.hpp: lucchetto di nanojpeg condiviso + decodifica da memoria
im = load('src/psplay/image.hpp')
im = rep(im, '''// Decodifica JPEG baseline (nanojpeg) in RGBA8.
inline bool jpeg_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                        int &h)
{''', '''// nanojpeg ha uno stato globale: un solo lucchetto per tutte le decodifiche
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
{''')
im = rep(im, '''    static pthread_mutex_t nj_lock = PTHREAD_MUTEX_INITIALIZER;
    ::pthread_mutex_lock(&nj_lock);''', '''    pthread_mutex_t &nj_lock = nj_mutex(); // v7.68: condiviso con jpeg_decode_mem
    ::pthread_mutex_lock(&nj_lock);''')
save('src/psplay/image.hpp', im)

# ---- cover_cache.hpp: miniature locali
cc = load('src/psplay/cover_cache.hpp')
cc = rep(cc, '''#include "psplay/plog.hpp"
''', '''#include "psplay/plog.hpp"
#include "zlib/zlib.h"
''')
cc = rep(cc, '''        root_ = root;
        ::mkdir((root_ + "/covers").c_str(), 0755);''', '''        root_ = root;
        ::mkdir((root_ + "/covers").c_str(), 0755);
        ::mkdir((root_ + "/thumbs").c_str(), 0755); // v7.68: miniature delle foto locali''')
cc = rep(cc, '''            const bool local = url.rfind("http", 0) != 0;
            const bool ok = fetch(url, path) && decode_small(local ? url : path, rgba, w, h);''',
     '''            const bool local = url.rfind("http", 0) != 0;
            // v7.68: i file locali passano dalla cache delle miniature (vedi decode_local)
            const bool ok = local ? decode_local(url, root_copy, rgba, w, h)
                                  : fetch(url, path) && decode_small(path, rgba, w, h);''')
cc = rep(cc, '''            it->second.state = State::working;
            path = it->second.path;
            unlock();''', '''            it->second.state = State::working;
            path = it->second.path;
            const std::string root_copy = root_; // v7.68: copiata sotto il lucchetto
            unlock();''')
cc = rep(cc, '''    // decodifica e riduce a kMaxSide (media per aree: niente aliasing sui titoli)''', r'''    // ---- v7.68: miniature delle foto locali ----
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
    static bool decode_local(const std::string &path, const std::string &root, std::vector<std::uint8_t> &out,
                             int &w, int &h)
    {
        struct stat st {};
        if (::stat(path.c_str(), &st) != 0)
            return false;
        std::string tp;
        if (!root.empty())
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

    // decodifica e riduce a kMaxSide (media per aree: niente aliasing sui titoli)''')
save('src/psplay/cover_cache.hpp', cc)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            scan_media_into("/user/av_contents", {"jpg", "jpeg", "png", "webp", "gif", "bmp"},
                            found, 2);''', '''            scan_media_into("/user/av_contents", {"jpg", "jpeg", "png", "webp", "gif", "bmp"},
                            found, 4); // v7.68: screenshot della console piu' in profondita\'''')
save('src/concepts/psplay.cpp', s)
print('patch_v768_d_gallery_thumbs: ok')
