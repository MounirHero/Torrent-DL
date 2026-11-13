// ppweb_pk.cpp (b51) - public-key crypto for crypto.subtle on OpenSSL 3: RSA / EC key pairs, RSASSA-PKCS1-v1_5,
// RSA-PSS, ECDSA (WebCrypto's raw r||s signatures), RSA-OAEP, ECDH, and the key formats (SPKI, PKCS#8, JWK, raw EC).
// Keys travel as DER: SPKI for public keys, PKCS#8 for private ones.
#include <openssl/evp.h>
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#include <openssl/x509.h>
#include <openssl/ec.h>
#include <openssl/rsa.h>
#include <openssl/bn.h>
#include <string>
#include <cstring>
#include <cstdlib>
#include <vector>

namespace pk {
static const EVP_MD *md(const std::string &a) {
    std::string u; for (char c : a) if (c != '-') u += (char)std::toupper((unsigned char)c);
    if (u == "SHA1") return EVP_sha1(); if (u == "SHA256") return EVP_sha256(); if (u == "SHA384") return EVP_sha384(); if (u == "SHA512") return EVP_sha512();
    return nullptr;
}
static std::string curve_ossl(const std::string &c) { return c == "P-256" ? "prime256v1" : c == "P-384" ? "secp384r1" : c == "P-521" ? "secp521r1" : c; }
static std::string curve_web(const std::string &c) { return c == "prime256v1" || c == "P-256" ? "P-256" : c == "secp384r1" ? "P-384" : c == "secp521r1" ? "P-521" : c; }
static int curve_bytes(const std::string &web) { return web == "P-256" ? 32 : web == "P-384" ? 48 : web == "P-521" ? 66 : 32; }
static EVP_PKEY *pub_of(const std::string &spki) { const unsigned char *p = (const unsigned char *)spki.data(); return d2i_PUBKEY(nullptr, &p, (long)spki.size()); }
static EVP_PKEY *priv_of(const std::string &der) { const unsigned char *p = (const unsigned char *)der.data(); return d2i_AutoPrivateKey(nullptr, &p, (long)der.size()); }
static bool to_spki(EVP_PKEY *k, std::string &out) { unsigned char *b = nullptr; const int n = i2d_PUBKEY(k, &b); if (n <= 0) return false; out.assign((char *)b, (size_t)n); OPENSSL_free(b); return true; }
static bool to_pkcs8(EVP_PKEY *k, std::string &out) {
    PKCS8_PRIV_KEY_INFO *p8 = EVP_PKEY2PKCS8(k); if (!p8) return false;
    unsigned char *b = nullptr; const int n = i2d_PKCS8_PRIV_KEY_INFO(p8, &b); PKCS8_PRIV_KEY_INFO_free(p8);
    if (n <= 0) return false; out.assign((char *)b, (size_t)n); OPENSSL_free(b); return true;
}
static std::string b64u(const std::string &s) {
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o; unsigned v = 0; int bits = 0;
    for (unsigned char c : s) { v = (v << 8) | c; bits += 8; while (bits >= 6) { bits -= 6; o += t[(v >> bits) & 63]; } }
    if (bits) o += t[(v << (6 - bits)) & 63];
    return o;
}
static std::string unb64u(const std::string &s) {
    std::string o; unsigned v = 0; int bits = 0;
    for (char c : s) { int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '-' || c == '+' ? 62 : c == '_' || c == '/' ? 63 : -1;
        if (d < 0) continue; v = (v << 6) | (unsigned)d; bits += 6; if (bits >= 8) { bits -= 8; o += (char)((v >> bits) & 255); } }
    return o;
}
static std::string bn_bytes(const BIGNUM *b, int pad = 0) { std::string o(pad > 0 ? (size_t)pad : (size_t)BN_num_bytes(b), '\0'); if (pad > 0) BN_bn2binpad(b, (unsigned char *)&o[0], pad); else BN_bn2bin(b, (unsigned char *)&o[0]); return o; }
// a JSON string member (the JWK is small and flat)
static std::string jget(const std::string &j, const char *k) {
    const std::string key = std::string("\"") + k + "\"";
    std::size_t p = j.find(key); if (p == std::string::npos) return std::string();
    p = j.find(':', p); if (p == std::string::npos) return std::string();
    p = j.find('"', p); if (p == std::string::npos) return std::string();
    const std::size_t e = j.find('"', p + 1); return e == std::string::npos ? std::string() : j.substr(p + 1, e - p - 1);
}

// ---- key pairs
bool generate(const std::string &kind, int bits, const std::string &curve, std::string &spki, std::string &pkcs8) {
    EVP_PKEY *k = nullptr;
    if (kind == "RSA") k = EVP_RSA_gen((unsigned)(bits >= 1024 && bits <= 8192 ? bits : 2048));
    else k = EVP_EC_gen(curve_ossl(curve).c_str());
    if (!k) return false;
    const bool ok = to_spki(k, spki) && to_pkcs8(k, pkcs8);
    EVP_PKEY_free(k);
    return ok;
}
// ---- signatures: "RSASSA-PKCS1-v1_5" / "RSA-PSS" / "ECDSA"
static bool ecdsa_der_to_raw(const std::string &der, int n, std::string &raw) {
    const unsigned char *p = (const unsigned char *)der.data();
    ECDSA_SIG *s = d2i_ECDSA_SIG(nullptr, &p, (long)der.size()); if (!s) return false;
    const BIGNUM *r = nullptr, *ss = nullptr; ECDSA_SIG_get0(s, &r, &ss);
    raw = bn_bytes(r, n) + bn_bytes(ss, n); ECDSA_SIG_free(s); return true;
}
static bool ecdsa_raw_to_der(const std::string &raw, std::string &der) {
    if (raw.empty() || raw.size() % 2) return false;
    const int n = (int)raw.size() / 2;
    ECDSA_SIG *s = ECDSA_SIG_new();
    BIGNUM *r = BN_bin2bn((const unsigned char *)raw.data(), n, nullptr), *ss = BN_bin2bn((const unsigned char *)raw.data() + n, n, nullptr);
    ECDSA_SIG_set0(s, r, ss);
    unsigned char *b = nullptr; const int len = i2d_ECDSA_SIG(s, &b); ECDSA_SIG_free(s);
    if (len <= 0) return false; der.assign((char *)b, (size_t)len); OPENSSL_free(b); return true;
}
static int ec_bytes_of(EVP_PKEY *k) { char g[64] = ""; size_t gl = 0; EVP_PKEY_get_utf8_string_param(k, OSSL_PKEY_PARAM_GROUP_NAME, g, sizeof g, &gl); return curve_bytes(curve_web(g)); }
bool sign(const std::string &alg, const std::string &hash, const std::string &pkcs8, const std::string &data, int salt, std::string &sig) {
    EVP_PKEY *k = priv_of(pkcs8); const EVP_MD *m = md(hash);
    if (!k || !m) { EVP_PKEY_free(k); return false; }
    EVP_MD_CTX *c = EVP_MD_CTX_new(); EVP_PKEY_CTX *pc = nullptr; bool ok = false;
    if (EVP_DigestSignInit(c, &pc, m, nullptr, k) == 1) {
        if (alg == "RSA-PSS") { EVP_PKEY_CTX_set_rsa_padding(pc, RSA_PKCS1_PSS_PADDING); EVP_PKEY_CTX_set_rsa_pss_saltlen(pc, salt); }
        size_t n = 0;
        if (EVP_DigestSign(c, nullptr, &n, (const unsigned char *)data.data(), data.size()) == 1) {
            std::string out(n, '\0');
            if (EVP_DigestSign(c, (unsigned char *)&out[0], &n, (const unsigned char *)data.data(), data.size()) == 1) {
                out.resize(n);
                if (alg == "ECDSA") ok = ecdsa_der_to_raw(out, ec_bytes_of(k), sig); else { sig = out; ok = true; }
            }
        }
    }
    EVP_MD_CTX_free(c); EVP_PKEY_free(k);
    return ok;
}
int verify(const std::string &alg, const std::string &hash, const std::string &spki, const std::string &sig_in, const std::string &data, int salt) {
    EVP_PKEY *k = pub_of(spki); const EVP_MD *m = md(hash);
    if (!k || !m) { EVP_PKEY_free(k); return -1; }
    std::string sig = sig_in;
    if (alg == "ECDSA" && !ecdsa_raw_to_der(sig_in, sig)) { EVP_PKEY_free(k); return 0; }
    EVP_MD_CTX *c = EVP_MD_CTX_new(); EVP_PKEY_CTX *pc = nullptr; int r = -1;
    if (EVP_DigestVerifyInit(c, &pc, m, nullptr, k) == 1) {
        if (alg == "RSA-PSS") { EVP_PKEY_CTX_set_rsa_padding(pc, RSA_PKCS1_PSS_PADDING); EVP_PKEY_CTX_set_rsa_pss_saltlen(pc, salt); }
        r = EVP_DigestVerify(c, (const unsigned char *)sig.data(), sig.size(), (const unsigned char *)data.data(), data.size()) == 1 ? 1 : 0;
    }
    EVP_MD_CTX_free(c); EVP_PKEY_free(k);
    return r;
}
// ---- RSA-OAEP
bool oaep(bool enc, const std::string &hash, const std::string &der, const std::string &data, const std::string &label, std::string &out) {
    EVP_PKEY *k = enc ? pub_of(der) : priv_of(der); const EVP_MD *m = md(hash);
    if (!k || !m) { EVP_PKEY_free(k); return false; }
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(k, nullptr); bool ok = false;
    if (c && (enc ? EVP_PKEY_encrypt_init(c) : EVP_PKEY_decrypt_init(c)) == 1 && EVP_PKEY_CTX_set_rsa_padding(c, RSA_PKCS1_OAEP_PADDING) == 1 &&
        EVP_PKEY_CTX_set_rsa_oaep_md(c, m) == 1 && EVP_PKEY_CTX_set_rsa_mgf1_md(c, m) == 1) {
        if (!label.empty()) { unsigned char *l = (unsigned char *)OPENSSL_malloc(label.size()); std::memcpy(l, label.data(), label.size()); EVP_PKEY_CTX_set0_rsa_oaep_label(c, l, (int)label.size()); }
        size_t n = 0;
        if ((enc ? EVP_PKEY_encrypt(c, nullptr, &n, (const unsigned char *)data.data(), data.size()) : EVP_PKEY_decrypt(c, nullptr, &n, (const unsigned char *)data.data(), data.size())) == 1) {
            out.assign(n, '\0');
            if ((enc ? EVP_PKEY_encrypt(c, (unsigned char *)&out[0], &n, (const unsigned char *)data.data(), data.size()) : EVP_PKEY_decrypt(c, (unsigned char *)&out[0], &n, (const unsigned char *)data.data(), data.size())) == 1) { out.resize(n); ok = true; }
        }
    }
    EVP_PKEY_CTX_free(c); EVP_PKEY_free(k);
    return ok;
}
// ---- ECDH: the shared secret of my private key and their public one
bool ecdh(const std::string &pkcs8, const std::string &spki, std::string &out) {
    EVP_PKEY *a = priv_of(pkcs8), *b = pub_of(spki);
    if (!a || !b) { EVP_PKEY_free(a); EVP_PKEY_free(b); return false; }
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(a, nullptr); bool ok = false; size_t n = 0;
    if (c && EVP_PKEY_derive_init(c) == 1 && EVP_PKEY_derive_set_peer(c, b) == 1 && EVP_PKEY_derive(c, nullptr, &n) == 1) {
        out.assign(n, '\0');
        if (EVP_PKEY_derive(c, (unsigned char *)&out[0], &n) == 1) { out.resize(n); ok = true; }
    }
    EVP_PKEY_CTX_free(c); EVP_PKEY_free(a); EVP_PKEY_free(b);
    return ok;
}
// ---- formats: JWK (RSA / EC) and raw EC points
bool to_jwk(const std::string &der, bool priv, std::string &json) {
    EVP_PKEY *k = priv ? priv_of(der) : pub_of(der);
    if (!k) return false;
    auto bn = [&](const char *name) { BIGNUM *b = nullptr; std::string r; if (EVP_PKEY_get_bn_param(k, name, &b) == 1 && b) { r = bn_bytes(b); BN_free(b); } return r; };
    if (EVP_PKEY_base_id(k) == EVP_PKEY_RSA) {
        json = "{\"kty\":\"RSA\",\"n\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_N)) + "\",\"e\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_E)) + "\"";
        if (priv) json += ",\"d\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_D)) + "\",\"p\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_FACTOR1)) + "\",\"q\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_FACTOR2)) +
                          "\",\"dp\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_EXPONENT1)) + "\",\"dq\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_EXPONENT2)) + "\",\"qi\":\"" + b64u(bn(OSSL_PKEY_PARAM_RSA_COEFFICIENT1)) + "\"";
        json += "}";
    } else {
        char g[64] = ""; size_t gl = 0; EVP_PKEY_get_utf8_string_param(k, OSSL_PKEY_PARAM_GROUP_NAME, g, sizeof g, &gl);
        const std::string crv = curve_web(g); const int n = curve_bytes(crv);
        unsigned char pt[256]; size_t pl = 0;
        EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, pt, sizeof pt, &pl);
        if (pl != (size_t)(1 + 2 * n)) { EVP_PKEY_free(k); return false; }
        json = "{\"kty\":\"EC\",\"crv\":\"" + crv + "\",\"x\":\"" + b64u(std::string((char *)pt + 1, (size_t)n)) + "\",\"y\":\"" + b64u(std::string((char *)pt + 1 + n, (size_t)n)) + "\"";
        if (priv) { BIGNUM *d = nullptr; if (EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_PRIV_KEY, &d) == 1) { json += ",\"d\":\"" + b64u(bn_bytes(d, n)) + "\""; BN_free(d); } }
        json += "}";
    }
    EVP_PKEY_free(k);
    return true;
}
bool from_jwk(const std::string &j, bool &priv, std::string &der) {
    const std::string kty = jget(j, "kty");
    OSSL_PARAM_BLD *b = OSSL_PARAM_BLD_new(); std::vector<BIGNUM *> keep;
    auto addbn = [&](const char *name, const std::string &v) { if (v.empty()) return; BIGNUM *x = BN_bin2bn((const unsigned char *)v.data(), (int)v.size(), nullptr); keep.push_back(x); OSSL_PARAM_BLD_push_BN(b, name, x); };
    priv = !jget(j, "d").empty();
    const char *type = nullptr;
    std::string point, group;
    if (kty == "RSA") {
        type = "RSA";
        addbn(OSSL_PKEY_PARAM_RSA_N, unb64u(jget(j, "n"))); addbn(OSSL_PKEY_PARAM_RSA_E, unb64u(jget(j, "e")));
        if (priv) { addbn(OSSL_PKEY_PARAM_RSA_D, unb64u(jget(j, "d"))); addbn(OSSL_PKEY_PARAM_RSA_FACTOR1, unb64u(jget(j, "p"))); addbn(OSSL_PKEY_PARAM_RSA_FACTOR2, unb64u(jget(j, "q")));
                    addbn(OSSL_PKEY_PARAM_RSA_EXPONENT1, unb64u(jget(j, "dp"))); addbn(OSSL_PKEY_PARAM_RSA_EXPONENT2, unb64u(jget(j, "dq"))); addbn(OSSL_PKEY_PARAM_RSA_COEFFICIENT1, unb64u(jget(j, "qi"))); }
    } else if (kty == "EC") {
        type = "EC";
        group = curve_ossl(jget(j, "crv"));
        OSSL_PARAM_BLD_push_utf8_string(b, OSSL_PKEY_PARAM_GROUP_NAME, group.c_str(), 0);
        point = std::string(1, '\x04') + unb64u(jget(j, "x")) + unb64u(jget(j, "y"));
        OSSL_PARAM_BLD_push_octet_string(b, OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size());
        if (priv) addbn(OSSL_PKEY_PARAM_PRIV_KEY, unb64u(jget(j, "d")));
    }
    bool ok = false;
    if (type) {
        OSSL_PARAM *ps = OSSL_PARAM_BLD_to_param(b);
        EVP_PKEY_CTX *c = EVP_PKEY_CTX_new_from_name(nullptr, type, nullptr); EVP_PKEY *k = nullptr;
        if (c && EVP_PKEY_fromdata_init(c) == 1 && EVP_PKEY_fromdata(c, &k, priv ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, ps) == 1 && k)
            ok = priv ? to_pkcs8(k, der) : to_spki(k, der);
        EVP_PKEY_free(k); EVP_PKEY_CTX_free(c); OSSL_PARAM_free(ps);
    }
    for (auto *x : keep) BN_free(x);
    OSSL_PARAM_BLD_free(b);
    return ok;
}
bool ec_raw_from_spki(const std::string &spki, std::string &raw) {
    EVP_PKEY *k = pub_of(spki); if (!k) return false;
    unsigned char pt[256]; size_t pl = 0;
    const bool ok = EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, pt, sizeof pt, &pl) == 1;
    if (ok) raw.assign((char *)pt, pl);
    EVP_PKEY_free(k); return ok;
}
bool spki_from_ec_raw(const std::string &curve, const std::string &raw, std::string &spki) {
    const int n = curve_bytes(curve_web(curve));
    if (raw.size() != (size_t)(1 + 2 * n) || raw[0] != 4) return false;
    const std::string j = "{\"kty\":\"EC\",\"crv\":\"" + curve_web(curve) + "\",\"x\":\"" + b64u(raw.substr(1, (size_t)n)) + "\",\"y\":\"" + b64u(raw.substr(1 + (size_t)n)) + "\"}";
    bool priv = false;
    return from_jwk(j, priv, spki);
}
// what a DER key is: "RSA" / "EC:P-256"..., and its size in bits (RSA modulus)
std::string describe(const std::string &der, bool priv, int &bits) {
    EVP_PKEY *k = priv ? priv_of(der) : pub_of(der);
    if (!k) return std::string();
    bits = EVP_PKEY_get_bits(k);
    std::string r = EVP_PKEY_base_id(k) == EVP_PKEY_RSA ? "RSA" : "EC";
    if (r == "EC") { char g[64] = ""; size_t gl = 0; EVP_PKEY_get_utf8_string_param(k, OSSL_PKEY_PARAM_GROUP_NAME, g, sizeof g, &gl); r += ":" + curve_web(g); }
    EVP_PKEY_free(k);
    return r;
}
// the public half of a private key (SPKI)
bool public_of(const std::string &pkcs8, std::string &spki) { EVP_PKEY *k = priv_of(pkcs8); if (!k) return false; const bool ok = to_spki(k, spki); EVP_PKEY_free(k); return ok; }
}
