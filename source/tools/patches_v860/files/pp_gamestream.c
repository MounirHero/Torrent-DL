/*
 * v8.59: GameStream control protocol for Moonlight (pairing, server info, app list) - the part that
 * moonlight-common-c does not contain. Talks to Sunshine or GeForce Experience:
 *   http://host:47989   serverinfo, pair (phases 1-4), unpair
 *   https://host:47984  pair (phase 5), applist, launch - with the console's client certificate
 * Pairing (PIN shown on the TV, typed on the PC):
 *   key = SHA256(salt || PIN)[0..16] (AES-128-ECB, no padding)
 *   1 getservercert(salt, our cert)      -> server cert (the PC waits here for the PIN)
 *   2 clientchallenge(E(challenge))      -> E(server_hash || server_challenge)
 *   3 serverchallengeresp(E(SHA256(server_challenge || our cert signature || client_secret)))
 *                                        -> server_secret || RSA-SHA256 signature of it by the PC
 *     we verify that signature with the PC's certificate AND that
 *     SHA256(challenge || server cert signature || server_secret) == server_hash  (no impostor)
 *   4 clientpairingsecret(client_secret || our signature of it) -> paired
 *   5 pairchallenge over https            -> paired
 * Any failure unpairs. Files in <dir>: key.pem, cert.pem, uniqueid.txt, <host>.crt (paired PCs).
 */
#include "pp_gamestream.h"
#include <curl/curl.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_dir[512], g_uid[17];
static EVP_PKEY *g_key;
static X509 *g_cert;
static char *g_cert_pem, *g_key_pem;
static size_t g_cert_len, g_key_len;

static char *read_all(const char *p, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) == (size_t)n) { b[n] = 0; if (len) *len = (size_t)n; } else { free(b); b = NULL; }
    fclose(f);
    return b;
}
static void hex_enc(const unsigned char *in, size_t n, char *out)
{
    static const char *h = "0123456789ABCDEF";
    for (size_t i = 0; i < n; ++i) { out[i * 2] = h[in[i] >> 4]; out[i * 2 + 1] = h[in[i] & 15]; }
    out[n * 2] = 0;
}
static int hex_dec(const char *in, unsigned char *out, size_t cap)
{
    size_t n = strlen(in) / 2;
    if (n > cap) return -1;
    for (size_t i = 0; i < n; ++i) { unsigned v; if (sscanf(in + i * 2, "%2x", &v) != 1) return -1; out[i] = (unsigned char)v; }
    return (int)n;
}
/* <tag>value</tag> (first one after *from, if from) */
static int xml_get(const char *body, const char *tag, char *out, size_t cap)
{
    char o[64], c[64];
    snprintf(o, sizeof(o), "<%s>", tag); snprintf(c, sizeof(c), "</%s>", tag);
    const char *a = body ? strstr(body, o) : NULL;
    if (!a) return -1;
    a += strlen(o);
    const char *b = strstr(a, c);
    if (!b) return -1;
    size_t n = (size_t)(b - a);
    if (n >= cap) n = cap - 1;
    memcpy(out, a, n); out[n] = 0;
    return 0;
}
int pp_gs_init(const char *dir)
{
    if (g_key && g_cert) return 0;
    snprintf(g_dir, sizeof(g_dir), "%s", dir);
    mkdir(g_dir, 0777);
    char p[640];
    snprintf(p, sizeof(p), "%s/uniqueid.txt", g_dir);
    char *u = read_all(p, NULL);
    if (u && strlen(u) >= 16) { memcpy(g_uid, u, 16); g_uid[16] = 0; }
    else
    {
        unsigned char r[8]; RAND_bytes(r, 8); hex_enc(r, 8, g_uid);
        FILE *f = fopen(p, "wb"); if (f) { fputs(g_uid, f); fclose(f); }
    }
    free(u);
    char kp[640], cp[640];
    snprintf(kp, sizeof(kp), "%s/key.pem", g_dir); snprintf(cp, sizeof(cp), "%s/cert.pem", g_dir);
    g_key_pem = read_all(kp, &g_key_len); g_cert_pem = read_all(cp, &g_cert_len);
    if (!g_key_pem || !g_cert_pem)
    {
        free(g_key_pem); free(g_cert_pem); g_key_pem = g_cert_pem = NULL;
        EVP_PKEY *k = EVP_RSA_gen(2048);
        X509 *x = X509_new();
        if (!k || !x) return -1;
        X509_set_version(x, 2);
        ASN1_INTEGER_set(X509_get_serialNumber(x), 1); /* RFC 5280: positive */
        X509_gmtime_adj(X509_getm_notBefore(x), 0);
        X509_gmtime_adj(X509_getm_notAfter(x), 60L * 60 * 24 * 365 * 20);
        X509_set_pubkey(x, k);
        X509_NAME *nm = X509_get_subject_name(x);
        X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC, (const unsigned char *)"NVIDIA GameStream Client", -1, -1, 0);
        X509_set_issuer_name(x, nm);
        if (!X509_sign(x, k, EVP_sha256())) return -1;
        FILE *f = fopen(kp, "wb"); if (f) { PEM_write_PrivateKey(f, k, NULL, NULL, 0, NULL, NULL); fclose(f); }
        f = fopen(cp, "wb"); if (f) { PEM_write_X509(f, x); fclose(f); }
        EVP_PKEY_free(k); X509_free(x);
        g_key_pem = read_all(kp, &g_key_len); g_cert_pem = read_all(cp, &g_cert_len);
        if (!g_key_pem || !g_cert_pem) return -1;
    }
    BIO *b = BIO_new_mem_buf(g_key_pem, (int)g_key_len); g_key = PEM_read_bio_PrivateKey(b, NULL, NULL, NULL); BIO_free(b);
    b = BIO_new_mem_buf(g_cert_pem, (int)g_cert_len); g_cert = PEM_read_bio_X509(b, NULL, NULL, NULL); BIO_free(b);
    return g_key && g_cert ? 0 : -1;
}
const char *pp_gs_uniqueid(void) { return g_uid; }

typedef struct { char *p; size_t n; } buf_t;
static size_t on_data(char *d, size_t s, size_t m, void *u)
{
    buf_t *b = (buf_t *)u; size_t a = s * m;
    if (b->n + a > (4u << 20)) return 0;
    char *np = (char *)realloc(b->p, b->n + a + 1); if (!np) return 0;
    b->p = np; memcpy(b->p + b->n, d, a); b->n += a; b->p[b->n] = 0;
    return a;
}
/* GET; https uses our certificate (the PC's own certificate is self-signed: not verified by curl,
   pairing verifies it cryptographically instead). Returns the body (malloc) or NULL + err. */
static char *gs_get(const char *url, int https, long timeout_s, char *err, size_t ecap)
{
    CURL *c = curl_easy_init();
    if (!c) { snprintf(err, ecap, "curl"); return NULL; }
    buf_t b = {NULL, 0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (https)
    {
        struct curl_blob cb = {g_cert_pem, g_cert_len, CURL_BLOB_COPY}, kb = {g_key_pem, g_key_len, CURL_BLOB_COPY};
        curl_easy_setopt(c, CURLOPT_SSLCERT_BLOB, &cb);
        curl_easy_setopt(c, CURLOPT_SSLCERTTYPE, "PEM");
        curl_easy_setopt(c, CURLOPT_SSLKEY_BLOB, &kb);
        curl_easy_setopt(c, CURLOPT_SSLKEYTYPE, "PEM");
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    CURLcode rc = curl_easy_perform(c);
    long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK || code != 200)
    {
        if (rc != CURLE_OK) snprintf(err, ecap, "%s", curl_easy_strerror(rc));
        else snprintf(err, ecap, "HTTP %ld", code);
        free(b.p);
        return NULL;
    }
    if (!b.p) b.p = strdup("");
    return b.p;
}
static void uuid_hex(char out[33]) { unsigned char r[16]; RAND_bytes(r, 16); hex_enc(r, 16, out); }

int pp_gs_serverinfo(const char *host, int https, pp_gs_info *out, char *err, size_t ecap)
{
    memset(out, 0, sizeof(*out));
    char url[512], uu[33]; uuid_hex(uu);
    if (https) snprintf(url, sizeof(url), "https://%s:47984/serverinfo?uniqueid=%s&uuid=%s", host, g_uid, uu);
    else snprintf(url, sizeof(url), "http://%s:47989/serverinfo?uniqueid=%s&uuid=%s", host, g_uid, uu);
    char *b = gs_get(url, https, 8, err, ecap);
    if (!b) return -1;
    char v[64] = "";
    xml_get(b, "hostname", out->hostname, sizeof(out->hostname));
    xml_get(b, "appversion", out->appversion, sizeof(out->appversion));
    xml_get(b, "state", out->state, sizeof(out->state));
    if (xml_get(b, "PairStatus", v, sizeof(v)) == 0) out->paired = atoi(v);
    if (xml_get(b, "currentgame", v, sizeof(v)) == 0) out->current_game = atoi(v);
    xml_get(b, "GfeVersion", out->gfeversion, sizeof(out->gfeversion));           /* v8.60 */
    if (xml_get(b, "ServerCodecModeSupport", v, sizeof(v)) == 0) out->codec_support = atoi(v);
    free(b);
    return 0;
}
static int aes_ecb(const unsigned char *key, const unsigned char *in, int n, unsigned char *out, int enc)
{
    EVP_CIPHER_CTX *x = EVP_CIPHER_CTX_new();
    int l1 = 0, l2 = 0, ok = x && EVP_CipherInit_ex(x, EVP_aes_128_ecb(), NULL, key, NULL, enc) &&
                         EVP_CIPHER_CTX_set_padding(x, 0) && EVP_CipherUpdate(x, out, &l1, in, n) && EVP_CipherFinal_ex(x, out + l1, &l2);
    EVP_CIPHER_CTX_free(x);
    return ok ? l1 + l2 : -1;
}
static void sha256(const unsigned char *a, size_t an, const unsigned char *b, size_t bn, const unsigned char *c, size_t cn, unsigned char out[32])
{
    EVP_MD_CTX *m = EVP_MD_CTX_new(); unsigned int ol = 32;
    EVP_DigestInit_ex(m, EVP_sha256(), NULL);
    if (a) EVP_DigestUpdate(m, a, an); if (b) EVP_DigestUpdate(m, b, bn); if (c) EVP_DigestUpdate(m, c, cn);
    EVP_DigestFinal_ex(m, out, &ol); EVP_MD_CTX_free(m);
}
static void cert_sig(X509 *x, const unsigned char **p, size_t *n)
{
    const ASN1_BIT_STRING *s = NULL; X509_get0_signature(&s, NULL, x);
    *p = ASN1_STRING_get0_data(s); *n = (size_t)ASN1_STRING_length(s);
}
static void unpair(const char *host)
{
    char url[512], e[128]; snprintf(url, sizeof(url), "http://%s:47989/unpair?uniqueid=%s", host, g_uid);
    free(gs_get(url, 0, 5, e, sizeof(e)));
}
#define FAIL(...) do { snprintf(err, ecap, __VA_ARGS__); free(b); unpair(host); return -1; } while (0)
int pp_gs_pair(const char *host, const char *pin, char *err, size_t ecap)
{
    char *b = NULL, url[16384], uu[33], v[8192];
    unsigned char salt[16], key[32], challenge[16], dec[64], client_secret[16], h[32];
    RAND_bytes(salt, 16);
    sha256(salt, 16, (const unsigned char *)pin, strlen(pin), NULL, 0, key); /* AES-128 key = first 16 bytes */
    /* 1: certificates (the PC waits for the PIN here) */
    char salt_hex[33], *cert_hex = (char *)malloc(g_cert_len * 2 + 1);
    hex_enc(salt, 16, salt_hex); hex_enc((const unsigned char *)g_cert_pem, g_cert_len, cert_hex);
    uuid_hex(uu);
    snprintf(url, sizeof(url), "http://%s:47989/pair?uniqueid=%s&uuid=%s&devicename=roth&updateState=1&phrase=getservercert&salt=%s&clientcert=%s",
             host, g_uid, uu, salt_hex, cert_hex);
    free(cert_hex);
    if (!(b = gs_get(url, 0, 180, err, ecap))) return -1;
    if (xml_get(b, "paired", v, sizeof(v)) || strcmp(v, "1") || xml_get(b, "plaincert", v, sizeof(v))) FAIL("the PC refused the pairing (already pairing with another device?)");
    unsigned char *pem = (unsigned char *)malloc(strlen(v) / 2 + 1);
    int pn = hex_dec(v, pem, strlen(v) / 2 + 1);
    BIO *bio = BIO_new_mem_buf(pem, pn); X509 *srv = PEM_read_bio_X509(bio, NULL, NULL, NULL); BIO_free(bio);
    if (!srv) { free(pem); FAIL("bad PC certificate"); }
    free(b); b = NULL;
    /* 2: our challenge */
    RAND_bytes(challenge, 16);
    unsigned char enc[64]; char hx[129];
    aes_ecb(key, challenge, 16, enc, 1); hex_enc(enc, 16, hx); uuid_hex(uu);
    snprintf(url, sizeof(url), "http://%s:47989/pair?uniqueid=%s&uuid=%s&devicename=roth&updateState=1&clientchallenge=%s", host, g_uid, uu, hx);
    if (!(b = gs_get(url, 0, 15, err, ecap))) { X509_free(srv); free(pem); unpair(host); return -1; }
    if (xml_get(b, "paired", v, sizeof(v)) || strcmp(v, "1") || xml_get(b, "challengeresponse", v, sizeof(v)) || hex_dec(v, enc, sizeof(enc)) != 48)
    { X509_free(srv); free(pem); FAIL("wrong PIN or bad answer from the PC"); }
    aes_ecb(key, enc, 48, dec, 0);                 /* dec = server_hash(32) || server_challenge(16) */
    free(b); b = NULL;
    /* 3: our answer */
    RAND_bytes(client_secret, 16);
    const unsigned char *sig; size_t sn; cert_sig(g_cert, &sig, &sn);
    sha256(dec + 32, 16, sig, sn, client_secret, 16, h);
    aes_ecb(key, h, 32, enc, 1); hex_enc(enc, 32, hx); uuid_hex(uu);
    snprintf(url, sizeof(url), "http://%s:47989/pair?uniqueid=%s&uuid=%s&devicename=roth&updateState=1&serverchallengeresp=%s", host, g_uid, uu, hx);
    if (!(b = gs_get(url, 0, 15, err, ecap))) { X509_free(srv); free(pem); unpair(host); return -1; }
    unsigned char ps[600];
    int psn = (!xml_get(b, "paired", v, sizeof(v)) && !strcmp(v, "1") && !xml_get(b, "pairingsecret", v, sizeof(v))) ? hex_dec(v, ps, sizeof(ps)) : -1;
    if (psn <= 16) { X509_free(srv); free(pem); FAIL("wrong PIN"); }
    /* 4: check the PC: its signature on server_secret, and the hash it sent in step 2 */
    EVP_PKEY *spk = X509_get_pubkey(srv);
    EVP_MD_CTX *m = EVP_MD_CTX_new();
    int sig_ok = spk && m && EVP_DigestVerifyInit(m, NULL, EVP_sha256(), NULL, spk) == 1 &&
                 EVP_DigestVerify(m, ps + 16, (size_t)(psn - 16), ps, 16) == 1;
    EVP_MD_CTX_free(m); EVP_PKEY_free(spk);
    const unsigned char *ssig; size_t ssn; cert_sig(srv, &ssig, &ssn);
    sha256(challenge, 16, ssig, ssn, ps, 16, h);
    const int hash_ok = memcmp(h, dec, 32) == 0;
    if (!sig_ok || !hash_ok) { X509_free(srv); free(pem); FAIL("the PC's answer does not match its certificate (wrong PIN or not the real PC)"); }
    free(b); b = NULL;
    unsigned char out[16 + 512]; size_t on = sizeof(out) - 16;
    memcpy(out, client_secret, 16);
    m = EVP_MD_CTX_new();
    int s_ok = EVP_DigestSignInit(m, NULL, EVP_sha256(), NULL, g_key) == 1 && EVP_DigestSign(m, out + 16, &on, client_secret, 16) == 1;
    EVP_MD_CTX_free(m);
    if (!s_ok) { X509_free(srv); free(pem); FAIL("cannot sign"); }
    char *ohx = (char *)malloc((16 + on) * 2 + 1); hex_enc(out, 16 + on, ohx); uuid_hex(uu);
    snprintf(url, sizeof(url), "http://%s:47989/pair?uniqueid=%s&uuid=%s&devicename=roth&updateState=1&clientpairingsecret=%s", host, g_uid, uu, ohx);
    free(ohx);
    if (!(b = gs_get(url, 0, 15, err, ecap))) { X509_free(srv); free(pem); unpair(host); return -1; }
    if (xml_get(b, "paired", v, sizeof(v)) || strcmp(v, "1")) { X509_free(srv); free(pem); FAIL("the PC did not accept the pairing"); }
    free(b); b = NULL;
    /* 5: confirm over https with our certificate */
    uuid_hex(uu);
    snprintf(url, sizeof(url), "https://%s:47984/pair?uniqueid=%s&uuid=%s&devicename=roth&updateState=1&phrase=pairchallenge", host, g_uid, uu);
    if (!(b = gs_get(url, 1, 15, err, ecap))) { X509_free(srv); free(pem); unpair(host); return -1; }
    if (xml_get(b, "paired", v, sizeof(v)) || strcmp(v, "1")) { X509_free(srv); free(pem); FAIL("final pairing step refused"); }
    free(b);
    char cp[700]; snprintf(cp, sizeof(cp), "%s/%s.crt", g_dir, host);
    FILE *f = fopen(cp, "wb"); if (f) { fwrite(pem, 1, (size_t)pn, f); fclose(f); }
    X509_free(srv); free(pem);
    return 0;
}
int pp_gs_applist(const char *host, char *json, size_t cap, char *err, size_t ecap)
{
    char url[512], uu[33]; uuid_hex(uu);
    snprintf(url, sizeof(url), "https://%s:47984/applist?uniqueid=%s&uuid=%s", host, g_uid, uu);
    char *b = gs_get(url, 1, 10, err, ecap);
    if (!b) return -1;
    size_t o = (size_t)snprintf(json, cap, "[");
    int n = 0;
    for (const char *p = strstr(b, "<App>"); p && o + 600 < cap; p = strstr(p + 5, "<App>"))
    {
        char t[256] = "", id[32] = "", e[520];
        xml_get(p, "AppTitle", t, sizeof(t)); xml_get(p, "ID", id, sizeof(id));
        size_t k = 0; for (const char *q = t; *q && k + 3 < sizeof(e); ++q) { if (*q == '"' || *q == '\\') e[k++] = '\\'; e[k++] = *q; } e[k] = 0;
        o += (size_t)snprintf(json + o, cap - o, "%s{\"n\":\"%s\",\"id\":%d}", n ? "," : "", e, atoi(id));
        ++n;
    }
    snprintf(json + o, cap - o, "]");
    free(b);
    return n;
}
int pp_gs_is_paired_file(const char *host)
{
    char cp[700]; struct stat st; snprintf(cp, sizeof(cp), "%s/%s.crt", g_dir, host);
    return stat(cp, &st) == 0;
}

/* v8.60 */
extern const char *LiGetLaunchUrlQueryParameters(void);
int pp_gs_launch(const char *host, int appid, int resume, int w, int h, int fps, const unsigned char rikey[16], int rikeyid,
                 char *session_url, size_t ucap, char *err, size_t ecap)
{
    char url[1400], uu[33], kh[33], v[600];
    uuid_hex(uu); hex_enc(rikey, 16, kh);
    snprintf(url, sizeof(url),
             "https://%s:47984/%s?uniqueid=%s&uuid=%s&appid=%d&mode=%dx%dx%d&additionalStates=1&sops=0&rikey=%s&rikeyid=%d"
             "&localAudioPlayMode=0&surroundAudioInfo=196610&remoteControllersBitmap=1&gcmap=1%s",
             host, resume ? "resume" : "launch", g_uid, uu, appid, w, h, fps, kh, rikeyid, LiGetLaunchUrlQueryParameters());
    char *b = gs_get(url, 1, 40, err, ecap);
    if (!b) return -1;
    const int ok = resume ? (xml_get(b, "resume", v, sizeof(v)) == 0 && strcmp(v, "0") != 0)
                          : (xml_get(b, "gamesession", v, sizeof(v)) == 0 && strcmp(v, "0") != 0);
    session_url[0] = 0;
    xml_get(b, "sessionUrl0", session_url, ucap);
    if (!ok) { snprintf(err, ecap, "the PC did not start the game"); free(b); return -1; }
    free(b);
    return 0;
}
