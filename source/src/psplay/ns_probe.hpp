#pragma once
// v9.14: NetSurf's own startup steps, run from PS Play with every result logged (browser font error on the console)
#include <zlib.h>
#include <curl/curl.h>
#include <cerrno>
#include <cstdlib>
#include "psplay/plog.hpp"

extern "C" {
char **filepath_path_to_strvec(const char *path);
char **filepath_generate(char *const *pathv, const char *const *langv);
char *filepath_find(char **respathv, const char *filename);
void filepath_free_strvec(char **pathv);
struct FT_LibraryRec_;
struct FT_FaceRec_;
int FT_Init_FreeType(FT_LibraryRec_ **alibrary);
int FT_New_Face(FT_LibraryRec_ *library, const char *filepathname, long face_index, FT_FaceRec_ **aface);
int FT_Done_Face(FT_FaceRec_ *face);
int FT_Done_FreeType(FT_LibraryRec_ *library);
}

namespace psplay
{
inline void ns_probe(const char *respath)
{
    char **pathv = filepath_path_to_strvec(respath);
    int n = 0;
    for (; pathv && pathv[n]; ++n)
        PPL_I("browser", "probe 1 path[%d] = %s", n, pathv[n]);
    if (n == 0)
        PPL_I("browser", "probe 1 FAIL: filepath_path_to_strvec gave no paths");
    const char *langv[] = {"en", "C", nullptr};
    char **rp = pathv ? filepath_generate(pathv, langv) : nullptr;
    int m = 0;
    for (; rp && rp[m]; ++m)
        PPL_I("browser", "probe 2 respath[%d] = %s", m, rp[m]);
    if (m == 0)
        PPL_I("browser", "probe 2 FAIL: filepath_generate kept no folder");
    char *msg = rp ? filepath_find(rp, "Messages") : nullptr;
    char *font = rp ? filepath_find(rp, "DejaVuSans.ttf") : nullptr;
    PPL_I("browser", "probe 3 Messages -> %s", msg ? msg : "NOT FOUND");
    PPL_I("browser", "probe 3 DejaVuSans.ttf -> %s", font ? font : "NOT FOUND");
    if (msg)
    {
        errno = 0;
        gzFile g = gzopen(msg, "r");
        const int ge = errno;
        char b[256];
        const int r = g ? gzread(g, b, sizeof b) : -1;
        PPL_I("browser", "probe 4 gzopen Messages %s (errno %d), gzread %d B", g ? "ok" : "FAIL", ge, r);
        if (g)
            gzclose(g);
    }
    if (font)
    {
        FT_LibraryRec_ *lib = nullptr;
        FT_FaceRec_ *face = nullptr;
        const int e1 = FT_Init_FreeType(&lib);
        errno = 0;
        const int e2 = e1 == 0 ? FT_New_Face(lib, font, 0, &face) : -1;
        PPL_I("browser", "probe 5 FreeType init %d, FT_New_Face %d (0 = ok, errno %d)", e1, e2, errno);
        if (face)
            FT_Done_Face(face);
        if (lib)
            FT_Done_FreeType(lib);
    }
    std::free(msg);
    std::free(font);
    if (rp)
        filepath_free_strvec(rp);
    if (pathv)
        filepath_free_strvec(pathv);
}
// v9.23: the network as NetSurf sees it - same libcurl, same CA list
inline void ns_probe_net_once(const char *url, const char *ca, bool verify)
{
    CURL *c = curl_easy_init();
    if (!c)
    {
        PPL_I("browser", "probe 6 FAIL: curl_easy_init");
        return;
    }
    std::size_t got = 0;
    char err[CURL_ERROR_SIZE] = {0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    if (ca && *ca)
        curl_easy_setopt(c, CURLOPT_CAINFO, ca);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "NetSurf/3.11 (PS Play probe)");
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char *, std::size_t s, std::size_t n, void *u) -> std::size_t {
        *static_cast<std::size_t *>(u) += s * n;
        return s * n;
    });
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &got);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0;
    double tn = 0, tc = 0, ta = 0, tt = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_getinfo(c, CURLINFO_NAMELOOKUP_TIME, &tn);
    curl_easy_getinfo(c, CURLINFO_CONNECT_TIME, &tc);
    curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &ta);
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &tt);
    PPL_I("browser", "probe 6 %s GET %s -> curl %d %s [%s], HTTP %ld, %zu B, dns %.2f s, connect %.2f s, tls %.2f s, total %.2f s",
          verify ? "verified" : "UNVERIFIED", url, static_cast<int>(rc), curl_easy_strerror(rc), err, code, got, tn, tc, ta, tt);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK && verify) // certificates or network?
        ns_probe_net_once(url, ca, false);
}
inline void ns_probe_net(const char *url, const char *ca)
{
    PPL_I("browser", "probe 6 %s", curl_version());
    ns_probe_net_once(url, ca, true);
}
} // namespace psplay
