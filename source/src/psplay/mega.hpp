// PS Play v10.02 - MEGA (kind "mega") on the media-server framework.
// Everything on MEGA is encrypted on the client side; this does what the official clients do with mbedtls:
//  * sign-in "email:password": v2 accounts (PBKDF2-HMAC-SHA512, 100000 rounds) and old v1 accounts (AES key
//    stretching); the master key decrypts the RSA private key, which decrypts the session id. Accounts with
//    two-factor authentication are not supported. Saved: session id + master key in /data/ps_play/config/mega.cfg
//  * public links: https://mega.nz/file/<h>#<key>, https://mega.nz/folder/<h>#<key> (and the old #! / #F! forms)
//  * the node tree ("f" command) with names decrypted from the attributes
//  * playback: the temporary download URL ("g" command) is registered with its AES-CTR key and nonce in
//    url_auth; the player's curl reader decrypts while streaming and seeks with MEGA's "/start-end" ranges.
// Pictures are not shown (their bytes are encrypted and the photo viewer has no decryption).
#pragma once

#include "psplay/i18n.hpp"

#include "ppcore/cJSON.h"
#include "psplay/apireq.hpp"
#include "psplay/tls.hpp" // v10.03: tls_last_headers (X-Hashcash)
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"
#include "psplay/url_auth.hpp"

#include <cstdlib>
#include <mbedtls/aes.h>
#include <mbedtls/bignum.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace psplay
{
namespace ms
{
namespace mega
{

using Bytes = std::string; // raw bytes

inline Bytes b64d(std::string s)
{
    for (char &c : s) { if (c == '-') c = '+'; else if (c == '_') c = '/'; }
    static int T[256];
    static bool init = false;
    if (!init) { for (int i = 0; i < 256; ++i) T[i] = -1; const char *a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; for (int i = 0; i < 64; ++i) T[static_cast<unsigned char>(a[i])] = i; init = true; }
    Bytes o;
    int val = 0, bits = -8;
    for (unsigned char c : s)
    {
        if (T[c] < 0) continue;
        val = (val << 6) + T[c];
        bits += 6;
        if (bits >= 0) { o += static_cast<char>((val >> bits) & 0xFF); bits -= 8; }
    }
    return o;
}
inline std::string b64e(const Bytes &b)
{
    std::string s = ::psplay::ms::b64(b);
    for (char &c : s) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    while (!s.empty() && s.back() == '=') s.pop_back();
    return s;
}
inline Bytes aes_ecb(const Bytes &key16, const Bytes &data, bool enc)
{
    if (key16.size() < 16) return Bytes();
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    if (enc) mbedtls_aes_setkey_enc(&ctx, reinterpret_cast<const unsigned char *>(key16.data()), 128);
    else mbedtls_aes_setkey_dec(&ctx, reinterpret_cast<const unsigned char *>(key16.data()), 128);
    Bytes out(data.size() / 16 * 16, '\0');
    for (std::size_t i = 0; i + 16 <= data.size(); i += 16)
        mbedtls_aes_crypt_ecb(&ctx, enc ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, reinterpret_cast<const unsigned char *>(data.data() + i),
                              reinterpret_cast<unsigned char *>(&out[i]));
    mbedtls_aes_free(&ctx);
    return out;
}
inline Bytes aes_cbc_dec0(const Bytes &key16, const Bytes &data) // zero IV
{
    if (key16.size() < 16) return Bytes();
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    mbedtls_aes_setkey_dec(&ctx, reinterpret_cast<const unsigned char *>(key16.data()), 128);
    unsigned char iv[16] = {0};
    Bytes out(data.size() / 16 * 16, '\0');
    if (!out.empty())
        mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_DECRYPT, out.size(), iv, reinterpret_cast<const unsigned char *>(data.data()),
                              reinterpret_cast<unsigned char *>(&out[0]));
    mbedtls_aes_free(&ctx);
    return out;
}
// file keys are 32 bytes: AES key = first half XOR second half, nonce = bytes 16..24
inline Bytes file_aes(const Bytes &k32)
{
    Bytes k(16, '\0');
    for (int i = 0; i < 16; ++i) k[i] = static_cast<char>(k32[i] ^ k32[i + 16]);
    return k;
}
inline std::string attr_name(const std::string &attr_b64, const Bytes &key)
{
    if (key.size() < 16) return "";
    const Bytes k = key.size() == 32 ? file_aes(key) : key.substr(0, 16);
    Bytes d = aes_cbc_dec0(k, b64d(attr_b64));
    if (d.rfind("MEGA{", 0) != 0) return "";
    d = d.substr(4);
    while (!d.empty() && d.back() == '\0') d.pop_back();
    cJSON *j = cJSON_Parse(d.c_str());
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(j, "n");
    const std::string name = cJSON_IsString(n) ? n->valuestring : "";
    cJSON_Delete(j);
    return name;
}


// ---- v10.02: MEGA X-Hashcash (as the MEGA SDK / megajs): challenge "1:<easiness>:<time>:<token b64url>"; buffer = 4-byte
// nonce + 262144 copies of the 48-byte token; find a nonce whose SHA-256 starts (big-endian u32) <= threshold
inline std::string header_value(const std::string &headers, const char *name_lower)
{
    std::string low = headers;
    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string key = std::string("\n") + name_lower + ":";
    std::size_t p = low.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    while (p < headers.size() && headers[p] == ' ') ++p;
    const std::size_t e = headers.find('\r', p);
    return headers.substr(p, e == std::string::npos ? std::string::npos : e - p);
}
inline std::string hashcash_solve(const std::string &challenge)
{
    std::vector<std::string> part;
    { std::size_t a = 0; for (;;) { const std::size_t b = challenge.find(':', a); part.push_back(challenge.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; } }
    if (part.size() < 4 || part[0] != "1") return "";
    const unsigned easiness = static_cast<unsigned>(std::atoi(part[1].c_str()));
    auto b64v = [](char c) -> int { if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26; if (c >= '0' && c <= '9') return c - '0' + 52; if (c == '-' || c == '+') return 62; if (c == '_' || c == '/') return 63; return -1; };
    std::vector<unsigned char> token;
    { unsigned acc = 0; int bits = 0; for (char c : part[3]) { const int v = b64v(c); if (v < 0) continue; acc = (acc << 6) | static_cast<unsigned>(v); bits += 6; if (bits >= 8) { bits -= 8; token.push_back(static_cast<unsigned char>((acc >> bits) & 0xff)); } } }
    if (token.size() != 48) return "";
    const std::uint32_t threshold = static_cast<std::uint32_t>((((easiness & 63u) << 1) + 1u) << ((easiness >> 6) * 7u + 3u));
    std::vector<unsigned char> buf(4 + 262144u * 48u);
    for (std::size_t i = 0; i < 262144u; ++i) std::memcpy(&buf[4 + i * 48], token.data(), 48);
    unsigned char h[32];
    for (std::uint64_t tries = 0; tries < 2000000ull; ++tries)
    {
        mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), buf.data(), buf.size(), h);
        const std::uint32_t v = (static_cast<std::uint32_t>(h[0]) << 24) | (static_cast<std::uint32_t>(h[1]) << 16) | (static_cast<std::uint32_t>(h[2]) << 8) | h[3];
        if (v <= threshold)
        {
            static const char *k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
            std::string n;
            const std::uint32_t x = (static_cast<std::uint32_t>(buf[0]) << 16) | (static_cast<std::uint32_t>(buf[1]) << 8) | buf[2];
            n += k[(x >> 18) & 63]; n += k[(x >> 12) & 63]; n += k[(x >> 6) & 63]; n += k[x & 63];
            n += k[(buf[3] >> 2) & 63]; n += k[(buf[3] & 3) << 4];
            return "1:" + part[3] + ":" + n;
        }
        for (int j = 0; j < 4 && ++buf[j] == 0; ++j) {} // the nonce, byte 0 first
    }
    return "";
}
// ------------------------------------------------------------------ API
inline int seq() { static int s = static_cast<int>(std::time(nullptr)) & 0xFFFFFF; return ++s; }
// one command; returns the parsed first element of the answer array (caller deletes), or nullptr with err set
inline cJSON *api(const std::string &cmd_json, const std::string &sid, const std::string &folder, std::string &err)
{
    std::string url = "https://g.api.mega.co.nz/cs?id=" + std::to_string(seq());
    if (!sid.empty()) url += "&sid=" + sid;
    if (!folder.empty()) url += "&n=" + folder;
    std::string body;
    int st = api_req("POST", url, "Content-Type: application/json\r\n", "[" + cmd_json + "]", body, 64 << 20);
    if (st == 402) // v10.03: MEGA's proof of work (log #63: login -> HTTP 402): solve X-Hashcash and send it again
    {
        const std::string sol = hashcash_solve(header_value(tls_last_headers(), "x-hashcash"));
        if (!sol.empty())
        {
            body.clear();
            st = api_req("POST", url, "Content-Type: application/json\r\nX-Hashcash: " + sol + "\r\n", "[" + cmd_json + "]", body, 64 << 20);
        }
    }
    if (st != 200) { err = "MEGA HTTP " + std::to_string(st); return nullptr; }
    cJSON *r = cJSON_Parse(body.c_str());
    if (cJSON_IsNumber(r)) { err = L("MEGA error ") + std::to_string(r->valueint); cJSON_Delete(r); return nullptr; }
    cJSON *first = cJSON_IsArray(r) && cJSON_GetArraySize(r) > 0 ? cJSON_DetachItemFromArray(r, 0) : nullptr;
    cJSON_Delete(r);
    if (cJSON_IsNumber(first))
    {
        const int e = first->valueint;
        err = e == -9 ? L("not found or invalid link") : e == -16 ? L("account blocked") : e == -26 ? L("accounts with two-step verification are not supported")
              : e == -3 ? L("MEGA server busy, try again") : L("MEGA error ") + std::to_string(e);
        cJSON_Delete(first);
        return nullptr;
    }
    return first;
}

// ------------------------------------------------------------------ login
inline Bytes a32_to_bytes(const std::vector<uint32_t> &v)
{
    Bytes b;
    for (uint32_t w : v) { b += static_cast<char>(w >> 24); b += static_cast<char>(w >> 16); b += static_cast<char>(w >> 8); b += static_cast<char>(w); }
    return b;
}
inline std::vector<uint32_t> bytes_to_a32(Bytes b)
{
    while (b.size() % 4) b += '\0';
    std::vector<uint32_t> v;
    for (std::size_t i = 0; i < b.size(); i += 4)
        v.push_back((static_cast<uint32_t>(static_cast<unsigned char>(b[i])) << 24) | (static_cast<unsigned char>(b[i + 1]) << 16) |
                    (static_cast<unsigned char>(b[i + 2]) << 8) | static_cast<unsigned char>(b[i + 3]));
    return v;
}
// old accounts: key stretching with 65536 AES rounds, the user hash from the e-mail
inline void v1_keys(const std::string &email, const std::string &pw, Bytes &pwkey, std::string &uh)
{
    std::vector<uint32_t> pa = bytes_to_a32(pw);
    Bytes pk = a32_to_bytes({0x93C467E3u, 0x7DB0C7A4u, 0xD1BE3F81u, 0x0152CB56u});
    for (int r = 0; r < 0x10000; ++r)
        for (std::size_t j = 0; j < pa.size(); j += 4)
        {
            std::vector<uint32_t> k(4, 0);
            for (std::size_t i = 0; i < 4 && j + i < pa.size(); ++i) k[i] = pa[j + i];
            pk = aes_ecb(a32_to_bytes(k), pk, true);
        }
    pwkey = pk;
    std::string lower;
    for (char c : email) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<uint32_t> ea = bytes_to_a32(lower), h(4, 0);
    for (std::size_t i = 0; i < ea.size(); ++i) h[i % 4] ^= ea[i];
    Bytes hb = a32_to_bytes(h);
    for (int r = 0; r < 0x4000; ++r) hb = aes_ecb(pk, hb, true);
    const std::vector<uint32_t> hh = bytes_to_a32(hb);
    uh = b64e(a32_to_bytes({hh[0], hh[2]}));
}
// MEGA MPI: 2-byte big-endian bit count, then the bytes
inline bool read_mpi(const Bytes &b, std::size_t &pos, mbedtls_mpi &x)
{
    if (pos + 2 > b.size()) return false;
    const std::size_t bits = (static_cast<unsigned char>(b[pos]) << 8) | static_cast<unsigned char>(b[pos + 1]);
    const std::size_t n = (bits + 7) / 8;
    pos += 2;
    if (pos + n > b.size()) return false;
    mbedtls_mpi_read_binary(&x, reinterpret_cast<const unsigned char *>(b.data() + pos), n);
    pos += n;
    return true;
}
inline bool login(const std::string &email_in, const std::string &pw, std::string &err)
{
    std::string email;
    for (char c : email_in) email += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    cJSON *pre = api("{\"a\":\"us0\",\"user\":\"" + email + "\"}", "", "", err);
    if (!pre) return false;
    const int v = std::atoi(js(pre, "v").c_str());
    const Bytes salt = b64d(js(pre, "s"));
    cJSON_Delete(pre);
    Bytes pwkey;
    std::string uh;
    if (v == 2)
    {
        unsigned char dk[32];
        mbedtls_md_context_t md;
        mbedtls_md_init(&md);
        mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA512), 1);
        mbedtls_pkcs5_pbkdf2_hmac(&md, reinterpret_cast<const unsigned char *>(pw.data()), pw.size(),
                                  reinterpret_cast<const unsigned char *>(salt.data()), salt.size(), 100000, 32, dk);
        mbedtls_md_free(&md);
        pwkey.assign(reinterpret_cast<char *>(dk), 16);
        uh = b64e(Bytes(reinterpret_cast<char *>(dk + 16), 16));
    }
    else
        v1_keys(email, pw, pwkey, uh);
    cJSON *r = api("{\"a\":\"us\",\"user\":\"" + email + "\",\"uh\":\"" + uh + "\"}", "", "", err);
    if (!r) { if (err.find("-9") != std::string::npos || err.find(L("not found")) != std::string::npos) err = L("wrong email or password"); return false; }
    const Bytes master = aes_ecb(pwkey, b64d(js(r, "k")), false);
    const Bytes privk = aes_ecb(master, b64d(js(r, "privk")), false);
    const Bytes csid = b64d(js(r, "csid"));
    const std::string user = js(r, "u");
    cJSON_Delete(r);
    if (csid.empty()) { err = L("sign-in answer without csid"); return false; }
    mbedtls_mpi p, q, d, u, n, c, m;
    for (mbedtls_mpi *x : {&p, &q, &d, &u, &n, &c, &m}) mbedtls_mpi_init(x);
    std::size_t pos = 0, cp = 0;
    bool ok = read_mpi(privk, pos, p) && read_mpi(privk, pos, q) && read_mpi(privk, pos, d) && read_mpi(privk, pos, u) && read_mpi(csid, cp, c);
    std::string sid;
    if (ok)
    {
        mbedtls_mpi_mul_mpi(&n, &p, &q);
        ok = mbedtls_mpi_exp_mod(&m, &c, &d, &n, nullptr) == 0;
        if (ok)
        {
            const std::size_t len = mbedtls_mpi_size(&m);
            Bytes mb(len, '\0');
            mbedtls_mpi_write_binary(&m, reinterpret_cast<unsigned char *>(&mb[0]), len);
            sid = b64e(mb.substr(0, 43));
        }
    }
    for (mbedtls_mpi *x : {&p, &q, &d, &u, &n, &c, &m}) mbedtls_mpi_free(x);
    if (!ok || sid.empty()) { err = L("could not decrypt the session (wrong password?)"); return false; }
    cfg_save("mega", {{"sid", sid}, {"mk", b64e(master)}, {"u", user}});
    PPL_I("mega", "signed in (v%d account)", v);
    return true;
}

// ------------------------------------------------------------------ nodes
struct Node
{
    std::string h, parent, name;
    int t = 0; // 0 file, 1 folder, 2 root, 3 inbox, 4 rubbish
    Bytes key;
    double size = 0;
};
struct Tree
{
    std::map<std::string, Node> nodes;
    std::string root, folder; // folder = public folder handle (empty for the account)
    std::time_t loaded = 0;
};
inline std::mutex &tmx() { static std::mutex m; return m; }
inline std::map<std::string, Tree> &trees() { static std::map<std::string, Tree> t; return t; } // "" = account, else public folder handle
// every file seen: handle -> (key, folder handle, size) for playback
struct FileRef { Bytes key; std::string folder; double size; };
inline std::map<std::string, FileRef> &files() { static std::map<std::string, FileRef> f; return f; }
inline std::map<std::string, Bytes> &folder_keys() { static std::map<std::string, Bytes> k; return k; }

inline bool load_tree(const std::string &folder, const Bytes &folder_key, std::string &err)
{
    auto c = cfg_load("mega");
    const std::string sid = folder.empty() ? c["sid"] : "";
    const Bytes mk = b64d(c["mk"]);
    const std::string me = c["u"];
    {
        std::lock_guard<std::mutex> lk(tmx());
        auto it = trees().find(folder);
        if (it != trees().end() && std::time(nullptr) - it->second.loaded < 300) return true;
    }
    cJSON *r = api("{\"a\":\"f\",\"c\":1,\"r\":1" + std::string(folder.empty() ? "" : ",\"ca\":1") + "}", sid, folder, err);
    if (!r) return false;
    Tree t;
    t.folder = folder;
    t.loaded = std::time(nullptr);
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "f");
    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
    {
        const cJSON *x = cJSON_GetArrayItem(arr, i);
        Node nd;
        nd.h = js(x, "h");
        nd.parent = js(x, "p");
        nd.t = std::atoi(js(x, "t").c_str());
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(x, "s");
        nd.size = cJSON_IsNumber(sz) ? sz->valuedouble : 0;
        if (nd.t == 2) { nd.name = "Cloud Drive"; t.root = nd.h; }
        if (nd.t >= 2) { t.nodes[nd.h] = nd; continue; }
        // "k": "owner:key/owner2:key2" - ours (or, in a public folder, any: it is encrypted with the folder key)
        const std::string kf = js(x, "k");
        std::size_t at = 0;
        while (at < kf.size() && nd.key.empty())
        {
            std::size_t sl = kf.find('/', at);
            const std::string part = kf.substr(at, sl == std::string::npos ? std::string::npos : sl - at);
            at = sl == std::string::npos ? kf.size() : sl + 1;
            const std::size_t colon = part.find(':');
            if (colon == std::string::npos) continue;
            if (!folder.empty() || part.substr(0, colon) == me)
                nd.key = aes_ecb(folder.empty() ? mk : folder_key, b64d(part.substr(colon + 1)), false);
        }
        if (nd.key.empty()) continue; // shared with us by someone else: its share key is not handled
        nd.name = attr_name(js(x, "a"), nd.key);
        if (nd.name.empty()) continue;
        t.nodes[nd.h] = nd;
        if (nd.t == 0) { std::lock_guard<std::mutex> lk(tmx()); files()[nd.h] = {nd.key, folder, nd.size}; }
    }
    cJSON_Delete(r);
    if (!folder.empty()) // public folder: its top node is the one whose parent is not in the list
        for (const auto &e : t.nodes)
            if (e.second.t == 1 && t.nodes.find(e.second.parent) == t.nodes.end()) { t.root = e.first; break; }
    std::lock_guard<std::mutex> lk(tmx());
    trees()[folder] = std::move(t);
    return true;
}

inline void children(const std::string &folder, const std::string &parent, std::vector<Item> &out)
{
    std::lock_guard<std::mutex> lk(tmx());
    const Tree &t = trees()[folder];
    std::vector<Item> dirs, fl;
    for (const auto &e : t.nodes)
    {
        const Node &nd = e.second;
        if (nd.parent != parent || nd.t > 1) continue;
        Item it;
        it.title = nd.name;
        if (nd.t == 1) { it.id = "mega:d:" + folder + ":" + nd.h; it.folder = true; it.type = "Folder"; dirs.push_back(std::move(it)); continue; }
        std::string type;
        if (!media_like(nd.name, type) || type == "Photo") continue;
        it.type = type;
        it.id = "mega:f:" + nd.h;
        it.play = "mega:" + nd.h;
        it.sub = human_size(nd.size);
        fl.push_back(std::move(it));
    }
    auto by = [](const Item &a, const Item &b) { return a.title < b.title; };
    std::sort(dirs.begin(), dirs.end(), by);
    std::sort(fl.begin(), fl.end(), by);
    for (auto &d : dirs) out.push_back(std::move(d));
    for (auto &f : fl) out.push_back(std::move(f));
}

// "https://mega.nz/folder/H#K", "https://mega.nz/file/H#K", "https://mega.nz/#F!H!K", "https://mega.nz/#!H!K"
inline bool parse_link(const std::string &l, bool &is_folder, std::string &h, std::string &k)
{
    std::size_t p;
    if ((p = l.find("/folder/")) != std::string::npos || (p = l.find("/file/")) != std::string::npos)
    {
        is_folder = l.compare(p, 8, "/folder/") == 0;
        const std::string rest = l.substr(p + (is_folder ? 8 : 6));
        const std::size_t hash = rest.find('#');
        if (hash == std::string::npos) return false;
        h = rest.substr(0, hash);
        k = rest.substr(hash + 1);
        const std::size_t extra = k.find_first_of("/?");
        if (extra != std::string::npos) k.resize(extra);
        return true;
    }
    if ((p = l.find("#F!")) != std::string::npos || (p = l.find("#!")) != std::string::npos)
    {
        is_folder = l.compare(p, 3, "#F!") == 0;
        const std::string rest = l.substr(p + (is_folder ? 3 : 2));
        const std::size_t bang = rest.find('!');
        if (bang == std::string::npos) return false;
        h = rest.substr(0, bang);
        k = rest.substr(bang + 1);
        return true;
    }
    return false;
}

inline std::string links_path() { return std::string(dp("/data/ps_play/config")) + "/mega_links.txt"; }

inline bool list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    auto c = cfg_load("mega");
    const bool signed_in = !c["sid"].empty();
    if (node.rfind("megalogin:q:", 0) == 0)
    {
        const std::string v = node.substr(12);
        const std::size_t colon = v.find(':');
        if (colon == std::string::npos) { err = L("enter the e-mail, then the password"); return false; }
        if (!login(v.substr(0, colon), v.substr(colon + 1), err)) return false;
        { std::lock_guard<std::mutex> lk(tmx()); trees().erase(""); }
        return list("", out, err);
    }
    if (node.rfind("megalink:q:", 0) == 0) // a public link: saved, then opened
    {
        bool isf = false;
        std::string h, k;
        if (!parse_link(node.substr(11), isf, h, k)) { err = L("MEGA link not recognised"); return false; }
        ::mkdir(dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(links_path().c_str(), "ab")) { std::fprintf(f, "%s|%s|%s\n", isf ? "folder" : "file", h.c_str(), k.c_str()); std::fclose(f); }
        return list(std::string(isf ? "mega:pf:" : "mega:pfile:") + h + "#" + k, out, err);
    }
    if (node == "mega:logout") { cfg_save("mega", {}); std::lock_guard<std::mutex> lk(tmx()); trees().erase(""); return list("", out, err); }
    if (node.empty())
    {
        if (signed_in) out.push_back(act_item("mega:d::", "Cloud Drive", L("Your account")));
        else
        {
            Item k = act_item("megalogin:search", L("Sign in with your MEGA account"), L("Accounts without two-step verification"));
            k.type = "LoginPage"; k.image = "MEGA"; // v10.03: full-screen sign-in
            out.push_back(std::move(k));
        }
        out.push_back(act_item("megalink:search", L("Open a public link (file or folder)"), L("Paste it from the phone")));
        if (FILE *f = std::fopen(links_path().c_str(), "rb"))
        {
            char ln[600];
            while (std::fgets(ln, sizeof ln, f))
            {
                std::string s = ln;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                const std::size_t a = s.find('|'), b = s.find('|', a + 1);
                if (a == std::string::npos || b == std::string::npos) continue;
                const bool isf = s.substr(0, a) == "folder";
                const std::string h = s.substr(a + 1, b - a - 1), k = s.substr(b + 1);
                out.push_back(act_item(std::string(isf ? "mega:pf:" : "mega:pfile:") + h + "#" + k, std::string(isf ? L("Shared folder ") : L("Shared file ")) + h));
            }
            std::fclose(f);
        }
        if (signed_in) out.push_back(act_item("mega:logout", L("Sign out")));
        return true;
    }
    if (node.rfind("mega:d:", 0) == 0) // mega:d:<public folder or empty>:<node or empty = root>
    {
        const std::string rest = node.substr(7);
        const std::size_t colon = rest.find(':');
        const std::string folder = rest.substr(0, colon), h = colon == std::string::npos ? "" : rest.substr(colon + 1);
        Bytes fk;
        if (!folder.empty())
        {
            std::lock_guard<std::mutex> lk(tmx());
            fk = folder_keys()[folder];
        }
        if (!folder.empty() && fk.size() < 16) { err = L("open the folder link again"); return false; }
        if (!load_tree(folder, fk, err)) return false;
        std::string parent = h;
        if (parent.empty()) { std::lock_guard<std::mutex> lk(tmx()); parent = trees()[folder].root; }
        children(folder, parent, out);
        if (out.empty()) err = L("no video or audio in this folder");
        return !out.empty();
    }
    if (node.rfind("mega:pf:", 0) == 0) // public folder "<handle>#<key>"
    {
        const std::string rest = node.substr(8);
        const std::size_t hash = rest.find('#');
        const std::string h = rest.substr(0, hash), k = hash == std::string::npos ? "" : rest.substr(hash + 1);
        const Bytes fk = b64d(k);
        if (fk.size() < 16) { err = L("invalid link key"); return false; }
        { std::lock_guard<std::mutex> lk(tmx()); trees().erase(h); folder_keys()[h] = fk; }
        if (!load_tree(h, fk, err)) return false;
        std::string root;
        { std::lock_guard<std::mutex> lk(tmx()); root = trees()[h].root; }
        children(h, root, out);
        if (out.empty()) err = L("no video or audio in the folder");
        return !out.empty();
    }
    if (node.rfind("mega:pfile:", 0) == 0) // public file "<handle>#<key>": its name from the attributes
    {
        const std::string rest = node.substr(11);
        const std::size_t hash = rest.find('#');
        const std::string h = rest.substr(0, hash);
        const Bytes key = b64d(hash == std::string::npos ? "" : rest.substr(hash + 1));
        if (key.size() < 32) { err = L("invalid link key"); return false; }
        cJSON *r = api("{\"a\":\"g\",\"p\":\"" + h + "\"}", "", "", err);
        if (!r) return false;
        Item it;
        it.title = attr_name(js(r, "at"), key);
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(r, "s");
        const double size = cJSON_IsNumber(sz) ? sz->valuedouble : 0;
        cJSON_Delete(r);
        std::string type;
        if (it.title.empty()) it.title = "File MEGA";
        if (!media_like(it.title, type)) type = "Video";
        it.type = type;
        it.sub = human_size(size);
        it.id = "mega:pub:" + h;
        it.play = "megapub:" + h;
        { std::lock_guard<std::mutex> lk(tmx()); files()["pub:" + h] = {key, "", size}; }
        out.push_back(std::move(it));
        return true;
    }
    err = "unknown node";
    return false;
}

// "mega:<handle>" (account or public folder) / "megapub:<handle>" (public file) -> download URL, decryption registered
inline std::string resolve(const std::string &play, std::string &err)
{
    const bool pub = play.rfind("megapub:", 0) == 0;
    const std::string h = play.substr(pub ? 8 : 5);
    FileRef f;
    {
        std::lock_guard<std::mutex> lk(tmx());
        auto it = files().find(pub ? "pub:" + h : h);
        if (it == files().end()) { err = L("open the MEGA folder again"); return ""; }
        f = it->second;
    }
    auto c = cfg_load("mega");
    cJSON *r = pub ? api("{\"a\":\"g\",\"g\":1,\"ssl\":2,\"p\":\"" + h + "\"}", "", "", err)
                   : api("{\"a\":\"g\",\"g\":1,\"ssl\":2,\"n\":\"" + h + "\"}", f.folder.empty() ? c["sid"] : "", f.folder, err);
    if (!r) return "";
    const std::string url = js(r, "g");
    const cJSON *sz = cJSON_GetObjectItemCaseSensitive(r, "s");
    const double size = cJSON_IsNumber(sz) ? sz->valuedouble : f.size;
    cJSON_Delete(r);
    if (url.empty() || f.key.size() < 32) { err = L("no download link (transfer quota used up?)"); return ""; }
    url_auth::Ctr ctr;
    const Bytes ak = file_aes(f.key);
    std::memcpy(ctr.key, ak.data(), 16);
    std::memcpy(ctr.nonce, f.key.data() + 16, 8);
    ctr.size = static_cast<long long>(size);
    url_auth::set_ctr(url, ctr);
    return url;
}

} // namespace mega
} // namespace ms
} // namespace psplay
