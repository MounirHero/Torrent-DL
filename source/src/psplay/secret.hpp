// PS Play v10.03 - passwords and tokens are never written in clear: "enc1:" + base64(IV 16 | AES-256-CTR(text) | tag 16),
// tag = HMAC-SHA256(key, IV | ciphertext) truncated. The key is 32 random bytes made once on this console
// (/data/ps_play/config/.psk, mode 0600, never logged, never sent by the web panel). Every value decrypted is handed to
// the logger's scrubber (psplay::log::add_secret), so it is masked in any log line even if some code tried to print it.
// Old clear values are read as they are and written back encrypted the next time they are saved.
#pragma once

#include "psplay/log.hpp"
#include "psplay/paths.hpp"

#include <mbedtls/aes.h>
#include <mbedtls/md.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <sys/stat.h>

namespace psplay
{
namespace secret
{
inline const unsigned char *key()
{
    static unsigned char k[32];
    static bool ready = false;
    static std::mutex mx;
    std::lock_guard<std::mutex> lk(mx);
    if (ready) return k;
    const std::string path = std::string(dp("/data/ps_play/config")) + "/.psk";
    bool ok = false;
    if (FILE *f = std::fopen(path.c_str(), "rb")) { ok = std::fread(k, 1, 32, f) == 32; std::fclose(f); }
    if (!ok)
    {
        arc4random_buf(k, sizeof k);
        ::mkdir(dp("/data/ps_play/config"), 0700);
        if (FILE *f = std::fopen(path.c_str(), "wb")) { std::fwrite(k, 1, 32, f); std::fclose(f); }
        ::chmod(path.c_str(), 0600);
    }
    ready = true;
    return k;
}
inline std::string b64(const unsigned char *d, std::size_t n)
{
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (std::size_t i = 0; i < n; i += 3)
    {
        const unsigned v = (d[i] << 16) | ((i + 1 < n ? d[i + 1] : 0) << 8) | (i + 2 < n ? d[i + 2] : 0);
        o += t[(v >> 18) & 63]; o += t[(v >> 12) & 63];
        o += i + 1 < n ? t[(v >> 6) & 63] : '=';
        o += i + 2 < n ? t[v & 63] : '=';
    }
    return o;
}
inline std::string unb64(const std::string &s)
{
    auto val = [](char c) -> int { if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26; if (c >= '0' && c <= '9') return c - '0' + 52; if (c == '+') return 62; if (c == '/') return 63; return -1; };
    std::string o;
    unsigned acc = 0;
    int bits = 0;
    for (char c : s) { const int v = val(c); if (v < 0) continue; acc = (acc << 6) | static_cast<unsigned>(v); bits += 6; if (bits >= 8) { bits -= 8; o += static_cast<char>((acc >> bits) & 0xff); } }
    return o;
}
inline void tag(const unsigned char *data, std::size_t n, unsigned char out[32])
{
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key(), 32, data, n, out);
}
inline void ctr(const unsigned char iv[16], const unsigned char *in, unsigned char *out, std::size_t n)
{
    mbedtls_aes_context a;
    mbedtls_aes_init(&a);
    mbedtls_aes_setkey_enc(&a, key(), 256);
    unsigned char nonce[16], stream[16];
    std::memcpy(nonce, iv, 16);
    std::size_t off = 0;
    mbedtls_aes_crypt_ctr(&a, n, &off, nonce, stream, in, out);
    mbedtls_aes_free(&a);
}
// a value to store: "" stays "", anything else becomes "enc1:..."
inline std::string seal(const std::string &plain)
{
    if (plain.empty() || plain.rfind("enc1:", 0) == 0) return plain;
    std::string buf(16 + plain.size() + 16, '\0');
    auto *b = reinterpret_cast<unsigned char *>(&buf[0]);
    arc4random_buf(b, 16);
    ctr(b, reinterpret_cast<const unsigned char *>(plain.data()), b + 16, plain.size());
    unsigned char t[32];
    tag(b, 16 + plain.size(), t);
    std::memcpy(b + 16 + plain.size(), t, 16);
    return "enc1:" + b64(b, buf.size());
}
// a stored value back to text (a clear value from an older version is returned as it is); masked in the logs from now on
inline std::string open(const std::string &stored)
{
    if (stored.rfind("enc1:", 0) != 0) { if (!stored.empty()) log::add_secret(stored); return stored; }
    const std::string raw = unb64(stored.substr(5));
    if (raw.size() < 33) return "";
    const auto *b = reinterpret_cast<const unsigned char *>(raw.data());
    const std::size_t n = raw.size() - 32;
    unsigned char t[32];
    tag(b, 16 + n, t);
    if (std::memcmp(t, b + 16 + n, 16) != 0) return ""; // altered, or made with another console's key
    std::string out(n, '\0');
    ctr(b, b + 16, reinterpret_cast<unsigned char *>(&out[0]), n);
    log::add_secret(out);
    return out;
}
} // namespace secret
} // namespace psplay
