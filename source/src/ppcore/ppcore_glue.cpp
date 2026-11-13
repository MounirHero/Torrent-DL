// PS Play Native GL v7.9 - ponte fra i moduli C dell'ELF (src/ppcore, importati
// invariati) e lo stack di rete nativo (psplay::http_get / http_post).
//
// I moduli ELF chiedono due cose all'app:
//   - pp_http_download_file(url, dest, err, cap)  -> usato da pp_iptv.c
//   - un backend psport_http (vtable get/post)    -> usato da pp_xtream.c
// Qui le implementiamo sopra psplay::http_*, cosi' TLS, log di rete,
// redazione delle password e diagnostica restano quelli dell'app.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ppcore/ppcore_glue.hpp"

#include "psplay/net.hpp"
#include "psplay/plog.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{

constexpr int kMaxBody = 48 << 20; // get_live_streams di pannelli grandi supera i 20 MB

char *dup_body(const std::string &body)
{
    char *out = static_cast<char *>(std::malloc(body.size() + 1));
    if (!out)
        return nullptr;
    std::memcpy(out, body.data(), body.size());
    out[body.size()] = 0;
    return out;
}

std::string header_block(const psport_hdr *hdrs, int n)
{
    std::string h;
    for (int i = 0; hdrs && i < n; ++i)
        if (hdrs[i].key && hdrs[i].value)
            h += std::string(hdrs[i].key) + ": " + hdrs[i].value + "\r\n";
    return h;
}

int glue_get(psport_http *, const char *url, const psport_hdr *hdrs, int n_hdrs, long,
             char **out_body, long *http_status)
{
    if (out_body)
        *out_body = nullptr;
    if (http_status)
        *http_status = 0;
    if (!url || !out_body)
        return PSPORT_ERR_ARG;
    if (hdrs && n_hdrs > 0)
        PPL_W("ppcore", "GET con %d header extra: http_get nativo non li invia", n_hdrs);
    std::string body;
    const int st = psplay::http_get(url, body, kMaxBody);
    if (http_status)
        *http_status = st;
    if (st <= 0)
        return PSPORT_ERR_HTTP;
    *out_body = dup_body(body);
    return *out_body ? PSPORT_OK : PSPORT_ERR_MEM;
}

int glue_post(psport_http *, const char *url, const psport_hdr *hdrs, int n_hdrs,
              const char *payload, long, char **out_body, long *http_status)
{
    if (out_body)
        *out_body = nullptr;
    if (http_status)
        *http_status = 0;
    if (!url || !out_body)
        return PSPORT_ERR_ARG;
    std::string body;
    const int st = psplay::http_post(url, header_block(hdrs, n_hdrs),
                                     payload ? payload : "", body, kMaxBody);
    if (http_status)
        *http_status = st;
    if (st <= 0)
        return PSPORT_ERR_HTTP;
    *out_body = dup_body(body);
    return *out_body ? PSPORT_OK : PSPORT_ERR_MEM;
}

psport_http g_http{&glue_get, &glue_post, nullptr};

} // namespace

namespace ppcore
{

psport_http *http()
{
    return &g_http;
}

bool parse_base_url(const std::string &base, std::string &scheme, std::string &host, int &port)
{
    std::string rest = base;
    scheme = "http";
    const std::size_t sep = rest.find("://");
    if (sep != std::string::npos)
    {
        scheme = rest.substr(0, sep);
        rest = rest.substr(sep + 3);
    }
    const std::size_t slash = rest.find('/');
    if (slash != std::string::npos)
        rest = rest.substr(0, slash);
    port = 0;
    const std::size_t colon = rest.rfind(':');
    if (colon != std::string::npos)
    {
        port = std::atoi(rest.c_str() + colon + 1);
        rest = rest.substr(0, colon);
    }
    host = rest;
    return !host.empty() && (scheme == "http" || scheme == "https");
}

} // namespace ppcore

extern "C" int pp_http_download_file(const char *url, const char *dest, char *err, size_t cap)
{
    auto fail = [&](const char *why) {
        if (err && cap > 0)
            std::snprintf(err, cap, "%s", why);
        PPL_W("ppcore", "download fallito (%s): %s", why, url ? url : "?");
        return -1;
    };
    if (!url || !dest)
        return fail("argomenti");
    std::string body;
    const int st = psplay::http_get(url, body, kMaxBody);
    if (st != 200)
        return fail(st <= 0 ? "rete" : "http");
    const std::string tmp = std::string(dest) + ".part";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f)
        return fail("scrittura");
    const bool ok = std::fwrite(body.data(), 1, body.size(), f) == body.size();
    std::fclose(f);
    if (!ok || std::rename(tmp.c_str(), dest) != 0)
    {
        std::remove(tmp.c_str());
        return fail("scrittura");
    }
    PPL_I("ppcore", "scaricato %zu B -> %s", body.size(), dest);
    return 0;
}

// ---------------------------------------------------------------- v7.11
// pp_subtrans.c (traduttore sottotitoli dell'ELF) usa pp_http_request e legge la lingua
// di destinazione dall'impostazione "sub_trans" (indice: 0 = spento, 1 = it, 2 = en ...)
extern "C"
{
#include "ppcore/pp_http.h"
}

namespace
{
std::atomic<int> g_sub_trans{0};
}

namespace ppcore
{
void set_sub_trans_index(int index)
{
    g_sub_trans = index;
}
} // namespace ppcore

extern "C" int pp_db_setting_get_int(const char *key, int def)
{
    if (key && std::strcmp(key, "sub_trans") == 0)
        return g_sub_trans.load();
    return def;
}

extern "C" int pp_http_request(const char *method, const char *url, const char *extra_headers,
                               const char *body, pp_http_response *resp, char *err, size_t errsz)
{
    if (!resp || !url)
        return 0;
    std::memset(resp, 0, sizeof(*resp));
    std::string out;
    const bool post = method && std::strcmp(method, "POST") == 0;
    const int st = post ? psplay::http_post(url, extra_headers ? extra_headers : "",
                                            body ? body : "", out, 4 << 20)
                        : psplay::http_get(url, out, 4 << 20);
    if (st <= 0)
    {
        if (err && errsz)
            std::snprintf(err, errsz, "trasporto (%d)", st);
        return 0;
    }
    resp->status = st;
    resp->body = static_cast<char *>(std::malloc(out.size() + 1));
    if (resp->body)
    {
        std::memcpy(resp->body, out.data(), out.size());
        resp->body[out.size()] = 0;
        resp->body_len = out.size();
    }
    return 1;
}

extern "C" void pp_http_response_free(pp_http_response *resp)
{
    if (!resp)
        return;
    std::free(resp->body);
    std::free(resp->headers);
    resp->body = nullptr;
    resp->headers = nullptr;
    resp->body_len = 0;
}
