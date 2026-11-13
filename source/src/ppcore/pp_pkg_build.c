/*
 * pp_pkg_build.c - PS Play: PS4 fake package builder, on the console (API in pp_pkg_build.h).
 *
 * C port of LibOrbisPkg (maxton/LibOrbisPkg, LGPL-3.0; PS Play is GPL-3.0-or-later): PKG/PkgBuilder.cs, Entry.cs,
 * PkgWriter.cs, Pkg.cs, PFS/PFSBuilder.cs, PfsStructs.cs, FlatPathTable.cs, FSTree.cs, PFSCWriter.cs, PfsProperties.cs,
 * Rif/LicenseDat.cs, LicenseInfo.cs, PlayGo/ChunkDat.cs, Manifest.cs, SFO/ParamSfo.cs, Util/Crypto.cs,
 * MersenneTwister.cs, XtsBlockTransform.cs. Keys: pp_pkg_keys.h (generated from Util/Keys.cs).
 * With `compat` set the output is byte-identical to LibOrbisPkg's PkgBuilder for the same tree and time
 * (checked on the host, tools/fpkg/pkgbuild_host_test.c + LibOrbisPkg under .NET).
 *
 * Streaming, so a 4-8 GB PS2 game needs only a few MB of RAM:
 *   1) the inner PFS image is generated block by block (metadata in RAM, file data read from disk) straight into
 *      pfs_image.dat (PFSC: blocks of `compress` files zlib level 7 when they shrink, the rest raw - as MkPFS and
 *      orbis-pub-cmd do), and the HMAC of every 64 KiB chunk (= the outer PFS data-block signatures) is taken;
 *   2) the outer PFS metadata (inodes, indirect signature blocks) is completed in RAM and the outer image is written
 *      once, XTS-encrypted, while the PlayGo chunk hashes and the image digests are computed;
 *   3) body entries and header (all in RAM) are written last, then <out>.part is renamed to <out>.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#if defined(__x86_64__)
#include <cpuid.h>
#include <immintrin.h>
#endif
#include "pp_pkg_build.h"
#include "pp_pkg_keys.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;
#define BS 0x10000u
#define SPB (BS / 36u)   /* signatures per indirect block */

static void wbe16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void wbe32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static void wbe64(u8 *p, u64 v) { wbe32(p, (u32)(v >> 32)); wbe32(p + 4, (u32)v); }
static void wle16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wle32(u8 *p, u32 v) { for (int i = 0; i < 4; ++i) p[i] = (u8)(v >> (8 * i)); }
static void wle64(u8 *p, u64 v) { for (int i = 0; i < 8; ++i) p[i] = (u8)(v >> (8 * i)); }
static u16 rle16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rle32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 align_up(u64 v, u64 a) { return (v + a - 1) / a * a; }
static u64 cdiv(u64 a, u64 b) { return a / b + (a % b ? 1 : 0); }

/* ================================================================== CPU features (SHA-NI / AES-NI, Zen 2 has both) */
static int g_cpu = -1, g_force_sw;
static int cpu_bits(void)
{
    if (g_cpu < 0) {
        int v = 0;
#if defined(__x86_64__)
        unsigned a, b, c, d;
        if (__get_cpuid(1, &a, &b, &c, &d)) {
            const int ssse3 = (c >> 9) & 1, sse41 = (c >> 19) & 1, aes = (c >> 25) & 1;
            if (aes) v |= 2;
            if (ssse3 && sse41 && __get_cpuid_count(7, 0, &a, &b, &c, &d) && ((b >> 29) & 1)) v |= 1;
        }
#endif
        g_cpu = v;
    }
    return g_force_sw ? 0 : g_cpu;
}

/* ================================================================== SHA-256 */
static const u32 K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_sw(u32 h[8], const u8 *p, size_t nb)
{
    while (nb--) {
        u32 w[64];
        for (int i = 0; i < 16; ++i) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
        for (int i = 0; i < 64; ++i) {
            const u32 t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
            const u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
        p += 64;
    }
}
#if defined(__x86_64__)
__attribute__((target("sha,sse4.1,ssse3"))) static void sha_ni(u32 st[8], const u8 *p, size_t nb)
{
    const __m128i MASK = _mm_set_epi64x(0x0c0d0e0f08090a0bULL, 0x0405060700010203ULL);
    __m128i tmp = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)&st[0]), 0xB1);   /* CDAB */
    __m128i s1 = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)&st[4]), 0x1B);    /* EFGH */
    __m128i s0 = _mm_alignr_epi8(tmp, s1, 8);                                          /* ABEF */
    s1 = _mm_blend_epi16(s1, tmp, 0xF0);                                               /* CDGH */
    while (nb--) {
        const __m128i a0 = s0, b0 = s1;
        __m128i w[4];
        for (int i = 0; i < 4; ++i) w[i] = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 16 * i)), MASK);
        for (int r = 0; r < 16; ++r) {
            __m128i x;
            if (r < 4) x = w[r];
            else {   /* W[r] = msg2(msg1(W[r-4], W[r-3]) + alignr(W[r-1], W[r-2], 4), W[r-1]) */
                __m128i t = _mm_sha256msg1_epu32(w[r & 3], w[(r + 1) & 3]);
                t = _mm_add_epi32(t, _mm_alignr_epi8(w[(r + 3) & 3], w[(r + 2) & 3], 4));
                x = w[r & 3] = _mm_sha256msg2_epu32(t, w[(r + 3) & 3]);
            }
            __m128i m = _mm_add_epi32(x, _mm_loadu_si128((const __m128i *)&K256[4 * r]));
            s1 = _mm_sha256rnds2_epu32(s1, s0, m);
            s0 = _mm_sha256rnds2_epu32(s0, s1, _mm_shuffle_epi32(m, 0x0E));
        }
        s0 = _mm_add_epi32(s0, a0);
        s1 = _mm_add_epi32(s1, b0);
        p += 64;
    }
    tmp = _mm_shuffle_epi32(s0, 0x1B);   /* FEBA */
    s1 = _mm_shuffle_epi32(s1, 0xB1);    /* DCHG */
    s0 = _mm_blend_epi16(tmp, s1, 0xF0); /* DCBA */
    s1 = _mm_alignr_epi8(s1, tmp, 8);    /* HGFE */
    _mm_storeu_si128((__m128i *)&st[0], s0);
    _mm_storeu_si128((__m128i *)&st[4], s1);
}
#endif
static void sha_blocks(u32 h[8], const u8 *p, size_t nb)
{
#if defined(__x86_64__)
    if (cpu_bits() & 1) { sha_ni(h, p, nb); return; }
#endif
    sha_sw(h, p, nb);
}
typedef struct { u32 h[8]; u64 len; u8 buf[64]; size_t n; } sha_t;
static void sha_init(sha_t *s)
{
    static const u32 iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv); s->len = 0; s->n = 0;
}
static void sha_update(sha_t *s, const void *d, size_t n)
{
    const u8 *p = (const u8 *)d;
    s->len += n;
    if (s->n) {
        size_t k = 64 - s->n; if (k > n) k = n;
        memcpy(s->buf + s->n, p, k); s->n += k; p += k; n -= k;
        if (s->n == 64) { sha_blocks(s->h, s->buf, 1); s->n = 0; }
    }
    if (n >= 64) { const size_t nb = n / 64; sha_blocks(s->h, p, nb); p += nb * 64; n -= nb * 64; }
    if (n) { memcpy(s->buf, p, n); s->n = n; }
}
static void sha_final(sha_t *s, u8 out[32])
{
    const u64 bits = s->len * 8;
    s->buf[s->n++] = 0x80;
    if (s->n > 56) { memset(s->buf + s->n, 0, 64 - s->n); sha_blocks(s->h, s->buf, 1); s->n = 0; }
    memset(s->buf + s->n, 0, 56 - s->n);
    for (int i = 0; i < 8; ++i) s->buf[56 + i] = (u8)(bits >> (56 - 8 * i));
    sha_blocks(s->h, s->buf, 1);
    for (int i = 0; i < 8; ++i) wbe32(out + 4 * i, s->h[i]);
}
static void sha256(const void *d, size_t n, u8 out[32]) { sha_t s; sha_init(&s); sha_update(&s, d, n); sha_final(&s, out); }
typedef struct { sha_t in, out; } hmac_t;
static void hmac_init(hmac_t *h, const u8 *key, size_t kl)
{
    u8 k[64] = {0}, pad[64];
    if (kl > 64) sha256(key, kl, k); else memcpy(k, key, kl);
    for (int i = 0; i < 64; ++i) pad[i] = (u8)(k[i] ^ 0x36);
    sha_init(&h->in); sha_update(&h->in, pad, 64);
    for (int i = 0; i < 64; ++i) pad[i] = (u8)(k[i] ^ 0x5c);
    sha_init(&h->out); sha_update(&h->out, pad, 64);
}
static void hmac_calc(const hmac_t *h, const void *d, size_t n, u8 out[32])
{
    sha_t s = h->in; u8 ih[32];
    sha_update(&s, d, n); sha_final(&s, ih);
    s = h->out; sha_update(&s, ih, 32); sha_final(&s, out);
}
static void hmac_sha256(const u8 *key, size_t kl, const void *d, size_t n, u8 out[32]) { hmac_t h; hmac_init(&h, key, kl); hmac_calc(&h, d, n, out); }

/* ================================================================== AES-128 (encryption only), XTS, CBC */
static u8 SBOX[256];
static int sbox_ok;
static u8 xt(u8 x) { return (u8)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }
static void sbox_init(void)
{
    if (sbox_ok) return;
    u8 lg[256] = {0}, al[256];
    u8 x = 1;
    for (int i = 0; i < 255; ++i) { al[i] = x; lg[x] = (u8)i; x = (u8)(x ^ xt(x)); }
    for (int i = 0; i < 256; ++i) {
        const u8 inv = i ? al[(255 - lg[i]) % 255] : 0;
        u8 s = inv;
        for (int k = 1; k < 5; ++k) s ^= (u8)((inv << k) | (inv >> (8 - k)));
        SBOX[i] = (u8)(s ^ 0x63);
    }
    sbox_ok = 1;
}
typedef struct { u8 rk[176]; } aes_t;
static void aes_key(aes_t *a, const u8 key[16])
{
    sbox_init();
    memcpy(a->rk, key, 16);
    u8 rc = 1;
    for (int i = 4; i < 44; ++i) {
        u8 t[4];
        memcpy(t, a->rk + 4 * (i - 1), 4);
        if (i % 4 == 0) {
            const u8 f = t[0];
            t[0] = (u8)(SBOX[t[1]] ^ rc); t[1] = SBOX[t[2]]; t[2] = SBOX[t[3]]; t[3] = SBOX[f];
            rc = xt(rc);
        }
        for (int j = 0; j < 4; ++j) a->rk[4 * i + j] = (u8)(a->rk[4 * (i - 4) + j] ^ t[j]);
    }
}
static void aes_enc_sw(const aes_t *a, u8 b[16])
{
    for (int i = 0; i < 16; ++i) b[i] ^= a->rk[i];
    for (int r = 1; r <= 10; ++r) {
        u8 t[16];
        for (int c = 0; c < 4; ++c)
            for (int row = 0; row < 4; ++row) t[4 * c + row] = SBOX[b[4 * ((c + row) & 3) + row]];
        if (r != 10)
            for (int c = 0; c < 4; ++c) {
                u8 *s = t + 4 * c;
                const u8 a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3], all = (u8)(a0 ^ a1 ^ a2 ^ a3);
                s[0] ^= (u8)(all ^ xt((u8)(a0 ^ a1))); s[1] ^= (u8)(all ^ xt((u8)(a1 ^ a2)));
                s[2] ^= (u8)(all ^ xt((u8)(a2 ^ a3))); s[3] ^= (u8)(all ^ xt((u8)(a3 ^ a0)));
            }
        for (int i = 0; i < 16; ++i) b[i] = (u8)(t[i] ^ a->rk[16 * r + i]);
    }
}
static void xts_sw(const aes_t *dk, const aes_t *tk, u64 sector, u8 *p, size_t len)
{
    u8 t[16] = {0};
    wle64(t, sector);
    aes_enc_sw(tk, t);
    for (size_t off = 0; off < len; off += 16) {
        u8 *b = p + off;
        for (int i = 0; i < 16; ++i) b[i] ^= t[i];
        aes_enc_sw(dk, b);
        for (int i = 0; i < 16; ++i) b[i] ^= t[i];
        int fb = 0;
        for (int k = 0; k < 16; ++k) { const int top = t[k] >> 7; t[k] = (u8)(t[k] << 1 | fb); fb = top; }
        if (fb) t[0] ^= 0x87;
    }
}
#if defined(__x86_64__)
__attribute__((target("aes,sse2"))) static void aes_enc_ni(const aes_t *a, u8 b[16])
{
    __m128i x = _mm_xor_si128(_mm_loadu_si128((const __m128i *)b), _mm_loadu_si128((const __m128i *)a->rk));
    for (int r = 1; r < 10; ++r) x = _mm_aesenc_si128(x, _mm_loadu_si128((const __m128i *)(a->rk + 16 * r)));
    x = _mm_aesenclast_si128(x, _mm_loadu_si128((const __m128i *)(a->rk + 160)));
    _mm_storeu_si128((__m128i *)b, x);
}
__attribute__((target("aes,sse2"))) static void xts_ni(const aes_t *dk, const aes_t *tk, u64 sector, u8 *p, size_t len)
{
    __m128i k[11];
    for (int i = 0; i < 11; ++i) k[i] = _mm_loadu_si128((const __m128i *)(dk->rk + 16 * i));
    __m128i t = _mm_xor_si128(_mm_set_epi64x(0, (long long)sector), _mm_loadu_si128((const __m128i *)tk->rk));
    for (int r = 1; r < 10; ++r) t = _mm_aesenc_si128(t, _mm_loadu_si128((const __m128i *)(tk->rk + 16 * r)));
    t = _mm_aesenclast_si128(t, _mm_loadu_si128((const __m128i *)(tk->rk + 160)));
    u8 tb[16];
    _mm_storeu_si128((__m128i *)tb, t);
    u64 lo = 0, hi = 0;
    for (int i = 0; i < 8; ++i) { lo |= (u64)tb[i] << (8 * i); hi |= (u64)tb[8 + i] << (8 * i); }
    for (size_t off = 0; off < len; off += 16) {
        const __m128i tw = _mm_set_epi64x((long long)hi, (long long)lo);
        __m128i x = _mm_xor_si128(_mm_xor_si128(_mm_loadu_si128((const __m128i *)(p + off)), tw), k[0]);
        for (int r = 1; r < 10; ++r) x = _mm_aesenc_si128(x, k[r]);
        x = _mm_aesenclast_si128(x, k[10]);
        _mm_storeu_si128((__m128i *)(p + off), _mm_xor_si128(x, tw));
        const u64 carry = hi >> 63;
        hi = hi << 1 | lo >> 63;
        lo = lo << 1 ^ (carry ? 0x87u : 0u);
    }
}
#endif
static void aes_enc(const aes_t *a, u8 b[16])
{
#if defined(__x86_64__)
    if (cpu_bits() & 2) { aes_enc_ni(a, b); return; }
#endif
    aes_enc_sw(a, b);
}
static void xts_enc(const aes_t *dk, const aes_t *tk, u64 sector, u8 *p, size_t len)
{
#if defined(__x86_64__)
    if (cpu_bits() & 2) { xts_ni(dk, tk, sector, p, len); return; }
#endif
    xts_sw(dk, tk, sector, p, len);
}
static void aes_cbc_enc(const u8 key[16], const u8 iv[16], u8 *p, size_t len)
{
    aes_t a; u8 c[16];
    aes_key(&a, key);
    memcpy(c, iv, 16);
    for (size_t off = 0; off + 16 <= len; off += 16) {
        for (int i = 0; i < 16; ++i) p[off + i] ^= c[i];
        aes_enc(&a, p + off);
        memcpy(c, p + off, 16);
    }
}

/* ================================================================== MT19937 (Util/MersenneTwister.cs) */
typedef struct { u32 mt[624]; int mti; } mt_t;
static void mt_seed_array(mt_t *m, const u32 *key, int len)
{
    m->mt[0] = 19650218u;
    for (int i = 1; i < 624; ++i) m->mt[i] = 1812433253u * (m->mt[i - 1] ^ (m->mt[i - 1] >> 30)) + (u32)i;
    m->mti = 624;
    int i = 1, j = 0;
    for (int k = 624 > len ? 624 : len; k; --k) {
        m->mt[i] = (m->mt[i] ^ ((m->mt[i - 1] ^ (m->mt[i - 1] >> 30)) * 1664525u)) + key[j] + (u32)j;
        ++i; ++j;
        if (i >= 624) { m->mt[0] = m->mt[623]; i = 1; }
        if (j >= len) j = 0;
    }
    for (int k = 623; k; --k) {
        m->mt[i] = (m->mt[i] ^ ((m->mt[i - 1] ^ (m->mt[i - 1] >> 30)) * 1566083941u)) - (u32)i;
        ++i;
        if (i >= 624) { m->mt[0] = m->mt[623]; i = 1; }
    }
    m->mt[0] = 0x80000000u;
}
static u32 mt_next(mt_t *m)
{
    static const u32 mag[2] = {0, 0x9908b0dfu};
    if (m->mti >= 624) {
        int k;
        for (k = 0; k < 624 - 397; ++k) { const u32 y = (m->mt[k] & 0x80000000u) | (m->mt[k + 1] & 0x7fffffffu); m->mt[k] = m->mt[k + 397] ^ (y >> 1) ^ mag[y & 1]; }
        for (; k < 623; ++k) { const u32 y = (m->mt[k] & 0x80000000u) | (m->mt[k + 1] & 0x7fffffffu); m->mt[k] = m->mt[k + 397 - 624] ^ (y >> 1) ^ mag[y & 1]; }
        const u32 y = (m->mt[623] & 0x80000000u) | (m->mt[0] & 0x7fffffffu);
        m->mt[623] = m->mt[396] ^ (y >> 1) ^ mag[y & 1];
        m->mti = 0;
    }
    u32 y = m->mt[m->mti++];
    y ^= y >> 11; y ^= (y << 7) & 0x9d2c5680u; y ^= (y << 15) & 0xefc60000u; y ^= y >> 18;
    return y;
}

/* ================================================================== RSA-2048 (Montgomery, 32-bit limbs) */
#define NL 64
static void be2l(u32 *x, const u8 *b, size_t n)
{
    memset(x, 0, NL * 4);
    for (size_t i = 0; i < n && i < 256; ++i) { const size_t bit = n - 1 - i; x[bit / 4] |= (u32)b[i] << (8 * (bit % 4)); }
}
static void l2be(u8 *b, const u32 *x) { for (int i = 0; i < 256; ++i) { const int bit = 255 - i; b[i] = (u8)(x[bit / 4] >> (8 * (bit % 4))); } }
static int bn_cmp(const u32 *a, const u32 *b) { for (int i = NL - 1; i >= 0; --i) if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1; return 0; }
static void bn_sub(u32 *r, const u32 *a, const u32 *b)
{
    u64 br = 0;
    for (int i = 0; i < NL; ++i) { const u64 d = (u64)a[i] - b[i] - br; r[i] = (u32)d; br = (d >> 63) & 1; }
}
static void mont_mul(u32 *r, const u32 *a, const u32 *b, const u32 *n, u32 ninv)
{
    u32 t[NL + 2];
    memset(t, 0, sizeof t);
    for (int i = 0; i < NL; ++i) {
        u64 c = 0, s;
        for (int j = 0; j < NL; ++j) { s = (u64)t[j] + (u64)a[j] * b[i] + c; t[j] = (u32)s; c = s >> 32; }
        s = (u64)t[NL] + c; t[NL] = (u32)s; t[NL + 1] = (u32)(s >> 32);
        const u32 m = t[0] * ninv;
        c = ((u64)t[0] + (u64)m * n[0]) >> 32;
        for (int j = 1; j < NL; ++j) { s = (u64)t[j] + (u64)m * n[j] + c; t[j - 1] = (u32)s; c = s >> 32; }
        s = (u64)t[NL] + c; t[NL - 1] = (u32)s; t[NL] = t[NL + 1] + (u32)(s >> 32); t[NL + 1] = 0;
    }
    if (t[NL] || bn_cmp(t, n) >= 0) bn_sub(r, t, n); else memcpy(r, t, NL * 4);
}
/* out = in^e mod n; in < n (callers' inputs start with a 0x00 byte) */
static void modexp(u8 out[256], const u8 in[256], const u8 *e, size_t elen, const u8 mod[256])
{
    u32 n[NL], x[NL], r[NL], r1[NL], acc[NL], bm[NL], one[NL];
    be2l(n, mod, 256); be2l(x, in, 256);
    u32 inv = n[0];
    for (int i = 0; i < 5; ++i) inv *= 2u - n[0] * inv;
    const u32 ninv = 0u - inv;
    memset(r, 0, sizeof r); r[0] = 1;
    for (int i = 0; i < 4096; ++i) {   /* r = 2^(i+1) mod n: R mod n after 2048 steps, R^2 mod n after 4096 */
        const u32 carry = r[NL - 1] >> 31;
        for (int k = NL - 1; k > 0; --k) r[k] = r[k] << 1 | r[k - 1] >> 31;
        r[0] <<= 1;
        if (carry || bn_cmp(r, n) >= 0) bn_sub(r, r, n);
        if (i == 2047) memcpy(r1, r, sizeof r);
    }
    mont_mul(bm, x, r, n, ninv);
    memcpy(acc, r1, sizeof acc);
    for (size_t i = 0; i < elen; ++i)
        for (int bit = 7; bit >= 0; --bit) {
            mont_mul(acc, acc, acc, n, ninv);
            if ((e[i] >> bit) & 1) mont_mul(acc, acc, bm, n, ninv);
        }
    memset(one, 0, sizeof one); one[0] = 1;
    mont_mul(acc, acc, one, n, ninv);
    l2be(out, acc);
}
static const u8 E65537[3] = {1, 0, 1};
/* Crypto.RSA2048EncryptKey: deterministic PKCS#1 type-2 padding from MT19937 seeded with SHA256(SHA256(n || hash)) */
static void rsa_encrypt_key(const u8 mod[256], const u8 hash[32], u8 out[256])
{
    u8 buf[288], h1[32], fh[32], pad[256];
    memcpy(buf, mod, 256); memcpy(buf + 256, hash, 32);
    sha256(buf, sizeof buf, h1); sha256(h1, 32, fh);
    u32 seed[8];
    for (int i = 0; i < 8; ++i) seed[i] = (u32)fh[4 * i] << 24 | (u32)fh[4 * i + 1] << 16 | (u32)fh[4 * i + 2] << 8 | fh[4 * i + 3];
    mt_t m;
    mt_seed_array(&m, seed, 8);
    memset(pad, 0, sizeof pad);
    pad[1] = 2;
    memcpy(pad + 224, hash, 32);
    for (int k = 2; k < 223;) {
        u8 src[48], rnd[32];
        for (int i = 0; i < 12; ++i) wbe32(src + 4 * i, mt_next(&m));
        sha256(src, sizeof src, rnd);
        for (int i = 0; i < 32 && k < 223; ++i) if (rnd[i]) pad[k++] = rnd[i];
    }
    modexp(out, pad, E65537, sizeof E65537, mod);
}
/* RSACryptoServiceProvider.SignHash(SHA256): PKCS#1 v1.5; verified with the public exponent */
static int rsa_sign_sha256(const u8 n[256], const u8 d[256], const u8 hash[32], u8 out[256])
{
    static const u8 di[19] = {0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20};
    u8 em[256], chk[256];
    em[0] = 0; em[1] = 1;
    memset(em + 2, 0xff, 202);
    em[204] = 0;
    memcpy(em + 205, di, 19);
    memcpy(em + 224, hash, 32);
    modexp(out, em, d, 256, n);
    modexp(chk, out, E65537, sizeof E65537, n);
    return memcmp(chk, em, 256) ? -1 : 0;
}

/* ================================================================== key derivation */
static void compute_keys(const char *cid, const char *pass, u32 index, u8 out[32])
{
    u8 data[96], be[4], c48[48] = {0};
    wbe32(be, index);
    sha256(be, 4, data);
    memcpy(c48, cid, 36);
    sha256(c48, 48, data + 32);
    memcpy(data + 64, pass, 32);
    sha256(data, 96, out);
}
static void pfs_crypto_key(const u8 ekpfs[32], const u8 seed[16], u32 index, u8 out[32])
{
    u8 d[20];
    wle32(d, index);
    memcpy(d + 4, seed, 16);
    hmac_sha256(ekpfs, 32, d, 20, out);
}
static void make_keystone(const char *pass, u8 out[96])
{
    memset(out, 0, 32);
    memcpy(out, "keystone\x02\x00\x01\x00", 12);
    hmac_sha256(PK_KEYSTONE_HMAC_KEY, 32, pass, 32, out + 32);
    hmac_sha256(PK_KEYSTONE_MAC_DATA, 32, out, 64, out + 64);
}

/* ================================================================== PKG entry names (PKG/Enums.cs EntryNames) */
static int two_digit(const char *s, const char *pre, const char *suf)
{
    const size_t l = strlen(pre);
    if (strncmp(s, pre, l) || !isdigit((unsigned char)s[l]) || !isdigit((unsigned char)s[l + 1]) || strcmp(s + l + 2, suf)) return -1;
    const int v = (s[l] - '0') * 10 + (s[l + 1] - '0');
    return v < 31 ? v : -1;
}
static u32 entry_id_for(const char *name)
{
    static const struct { const char *n; u32 id; } t[] = {
        {".digests", 0x1}, {".entry_keys", 0x10}, {".image_key", 0x20}, {".general_digests", 0x80}, {".metas", 0x100},
        {".entry_names", 0x200}, {"license.dat", 0x400}, {"license.info", 0x401}, {"nptitle.dat", 0x402}, {"npbind.dat", 0x403},
        {"selfinfo.dat", 0x404}, {"imageinfo.dat", 0x406}, {"target-deltainfo.dat", 0x407}, {"origin-deltainfo.dat", 0x408},
        {"psreserved.dat", 0x409}, {"param.sfo", 0x1000}, {"playgo-chunk.dat", 0x1001}, {"playgo-chunk.sha", 0x1002},
        {"playgo-manifest.xml", 0x1003}, {"pronunciation.xml", 0x1004}, {"pronunciation.sig", 0x1005}, {"pic1.png", 0x1006},
        {"pubtoolinfo.dat", 0x1007}, {"shareparam.json", 0x100B}, {"shareoverlayimage.png", 0x100C}, {"save_data.png", 0x100D},
        {"shareprivacyguardimage.png", 0x100E}, {"icon0.png", 0x1200}, {"pic0.png", 0x1220}, {"snd0.at9", 0x1240},
        {"icon0.dds", 0x1280}, {"pic0.dds", 0x12A0}, {"pic1.dds", 0x12C0}};
    for (size_t i = 0; i < sizeof t / sizeof t[0]; ++i) if (!strcmp(name, t[i].n)) return t[i].id;
    int k;
    if ((k = two_digit(name, "icon0_", ".png")) >= 0) return 0x1201u + (u32)k;
    if ((k = two_digit(name, "icon0_", ".dds")) >= 0) return 0x1281u + (u32)k;
    if ((k = two_digit(name, "pic1_", ".png")) >= 0) return 0x1241u + (u32)k;
    if ((k = two_digit(name, "pic1_", ".dds")) >= 0) return 0x12C1u + (u32)k;
    return 0;
}
static int entry_generated(u32 id)   /* written by the builder itself: never taken from sce_sys (no duplicates) */
{
    return id == 0x1 || id == 0x10 || id == 0x20 || id == 0x80 || id == 0x100 || id == 0x200 || id == 0x400 || id == 0x401 ||
           id == 0x409 || id == 0x1000 || id == 0x1001 || id == 0x1002 || id == 0x1003;
}

/* ================================================================== file tree (PFS/FSTree.cs) */
typedef struct pnode pnode;
struct pnode {
    char *name, *path;
    int dir;
    pnode *parent;
    pnode **sd; int nsd, csd;        /* child dirs (insertion order = GP4 order) */
    pnode **sf; int nsf, csf;        /* child files */
    u8 *dent; size_t dlen, dcap;     /* dirents */
    char *src; const u8 *mem; u64 size; int compress; u32 entry_id;
    int (*rd)(void *, uint64_t, void *, size_t); void *rctx;   /* pp_pkg_extra.read */
    u32 ino; u16 mode, nlink; u32 flags; s64 isize, isize_c; u32 blocks; s32 db[12];
};
typedef struct { pnode **v; int n, c; } plist;
static int pl_add(plist *l, pnode *p)
{
    if (l->n == l->c) {
        const int nc = l->c ? l->c * 2 : 32;
        pnode **v = realloc(l->v, sizeof *v * (size_t)nc);
        if (!v) return -1;
        l->v = v; l->c = nc;
    }
    l->v[l->n++] = p;
    return 0;
}
static int path_cmp(const void *a, const void *b) { return strcmp((*(pnode *const *)a)->path, (*(pnode *const *)b)->path); }
static pnode *node_new(const char *name, pnode *parent, int dir)
{
    pnode *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    n->name = strdup(name);
    const size_t pl = parent ? strlen(parent->path) : 0;
    n->path = malloc(pl + strlen(name) + 2);
    if (!n->name || !n->path) { free(n->name); free(n->path); free(n); return NULL; }
    if (parent) sprintf(n->path, "%s/%s", parent->path, name); else n->path[0] = 0;
    n->dir = dir; n->parent = parent;
    if (parent) {
        pnode ***v = dir ? &parent->sd : &parent->sf;
        int *cnt = dir ? &parent->nsd : &parent->nsf, *cap = dir ? &parent->csd : &parent->csf;
        if (*cnt == *cap) {
            const int nc = *cap ? *cap * 2 : 8;
            pnode **nv = realloc(*v, sizeof *nv * (size_t)nc);
            if (!nv) { free(n->name); free(n->path); free(n); return NULL; }
            *v = nv; *cap = nc;
        }
        (*v)[(*cnt)++] = n;
    }
    return n;
}
static void node_free(pnode *n)
{
    if (!n) return;
    for (int i = 0; i < n->nsd; ++i) node_free(n->sd[i]);
    for (int i = 0; i < n->nsf; ++i) node_free(n->sf[i]);
    free(n->sd); free(n->sf); free(n->dent); free(n->src); free(n->name); free(n->path); free(n);
}
static pnode *child(pnode *d, const char *name, int dir)
{
    if (dir) { for (int i = 0; i < d->nsd; ++i) if (!strcmp(d->sd[i]->name, name)) return d->sd[i]; }
    else for (int i = 0; i < d->nsf; ++i) if (!strcmp(d->sf[i]->name, name)) return d->sf[i];
    return NULL;
}
static int name_ok(const char *s)
{
    const size_t n = strlen(s);
    if (!n || n > 255) return 0;
    for (; *s; ++s) if ((unsigned char)*s < 0x20 || (unsigned char)*s >= 0x7f || *s == '/' || *s == '\\') return 0;
    return 1;
}
static int str_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int scan_dir(pnode *d, const char *fs, char *err, size_t cap)
{
    DIR *dh = opendir(fs);
    if (!dh) { snprintf(err, cap, "cannot open %s", fs); return -1; }
    char **names = NULL; int n = 0, c = 0, rc = 0;
    for (struct dirent *e; (e = readdir(dh));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n == c) { c = c ? c * 2 : 32; char **nn = realloc(names, sizeof *nn * (size_t)c); if (!nn) { rc = -1; break; } names = nn; }
        if (!(names[n] = strdup(e->d_name))) { rc = -1; break; }
        ++n;
    }
    closedir(dh);
    if (rc) { snprintf(err, cap, "out of memory"); goto out; }
    qsort(names, (size_t)n, sizeof *names, str_cmp);
    for (int i = 0; i < n && !rc; ++i) {
        char p[2048];
        snprintf(p, sizeof p, "%s/%s", fs, names[i]);
        struct stat st;
        if (stat(p, &st)) continue;
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        if (!name_ok(names[i])) { snprintf(err, cap, "unsupported (non-ASCII) file name: %s", p); rc = -1; break; }
        pnode *k = node_new(names[i], d, S_ISDIR(st.st_mode));
        if (!k) { snprintf(err, cap, "out of memory"); rc = -1; break; }
        if (k->dir) rc = scan_dir(k, p, err, cap);
        else { k->src = strdup(p); k->size = (u64)st.st_size; if (!k->src) { snprintf(err, cap, "out of memory"); rc = -1; } }
    }
out:
    for (int i = 0; i < n; ++i) free(names[i]);
    free(names);
    return rc;
}
static int all_dirs(pnode *d, plist *out)   /* FSDir.GetAllChildrenDirs */
{
    for (int i = 0; i < d->nsd; ++i) if (pl_add(out, d->sd[i])) return -1;
    for (int i = 0; i < d->nsd; ++i) if (all_dirs(d->sd[i], out)) return -1;
    return 0;
}
static int dirent_add(pnode *d, u32 ino, u32 type, const char *name)
{
    const size_t nl = strlen(name), es = align_up(nl + 17, 8);
    if (d->dlen + es > d->dcap) {
        const size_t nc = d->dcap ? d->dcap * 2 + es : 512 + es;
        u8 *nd = realloc(d->dent, nc);
        if (!nd) return -1;
        d->dent = nd; d->dcap = nc;
    }
    u8 *p = d->dent + d->dlen;
    memset(p, 0, es);
    wle32(p, ino); wle32(p + 4, type); wle32(p + 8, (u32)nl); wle32(p + 12, (u32)es);
    memcpy(p + 16, name, nl);
    d->dlen += es;
    return 0;
}
static u32 fpt_hash(const char *s) { u32 h = 0; for (; *s; ++s) h = (u32)toupper((unsigned char)*s) + 31u * h; return h; }

/* ================================================================== the build context */
#define MODE_DIR 0x416D   /* dir | r-x r-x r-x */
#define MODE_FILE 0x816D
#define FL_COMPRESSED 0x1u
#define FL_UNK23 0xCu
#define FL_READONLY 0x10u
#define FL_INTERNAL 0x20000u
#define PDT_FILE 2
#define PDT_DIR 3
#define PDT_DOT 4
#define PDT_DOTDOT 5
typedef struct {
    const pp_pkg_opts *o;
    char *err; size_t cap;
    char cid[37], pass[33];
    s64 t;
    u8 ekpfs[32];
    /* inner PFS */
    pnode *root, *sce_sys, sr, fpt, cr;
    int has_cr;
    plist dirs, files, inodes;       /* dirs sorted by path; files in layout order; inodes by number */
    u8 *fpt_data, *cr_data; size_t fpt_len, cr_len;
    u64 in_blocks, meta_blocks;      /* inner image size and its leading metadata blocks (in RAM) */
    u8 *meta;
    u64 raw_bytes;
    /* pfs_image.dat */
    char img_path[1100];
    u64 stored;                      /* PFSC file size */
    u8 *sigs; u64 nsig;              /* HMAC per 64 KiB chunk of pfs_image.dat */
    hmac_t sign;
    /* outer PFS */
    u64 out_blocks, file_start, root_block, ib_start, empty_block, n_ib;
    u8 *ometa;                       /* blocks [0, file_start) */
    u64 *fsig_off;                   /* signature slot of each file block */
    struct fsig { u64 block, off; u32 size; } *fin; size_t nfin, cfin;
    aes_t dk, tk;
    /* package */
    u8 pfs_image_digest[32], pfs_signed_digest[32];
    u8 *chunk_sha; u64 chunk_sha_len, chunk_sha_est;
    int fd;
    char part[1100];
} ctx_t;
static int fail(ctx_t *c, const char *fmt, const char *arg)
{
    if (!c->err[0]) snprintf(c->err, c->cap, fmt, arg ? arg : "");
    return -1;
}
static int cancelled(ctx_t *c) { return c->o->cancel && *c->o->cancel; }
static int wr_all(int fd, u64 off, const void *p, size_t n)
{
    const u8 *b = (const u8 *)p;
    while (n) {
        const ssize_t k = pwrite(fd, b, n, (off_t)off);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        b += k; n -= (size_t)k; off += (u64)k;
    }
    return 0;
}
static int rd_all(int fd, u64 off, void *p, size_t n)
{
    u8 *b = (u8 *)p;
    while (n) {
        const ssize_t k = pread(fd, b, n, (off_t)off);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        b += k; n -= (size_t)k; off += (u64)k;
    }
    return 0;
}

/* ---------------------------------------------------------------- param.sfo (SFO/ParamSfo.cs) */
typedef struct { char key[64]; u16 fmt; u32 len, max; u8 *val; } sfov;
typedef struct { sfov v[64]; int n; } sfo_t;
static int sfo_parse(sfo_t *s, const u8 *b, size_t n)
{
    memset(s, 0, sizeof *s);
    if (n < 20 || memcmp(b, "\0PSF", 4)) return -1;
    const u32 kt = rle32(b + 8), dt = rle32(b + 12), cnt = rle32(b + 16);
    if (cnt > 64) return -1;
    for (u32 i = 0; i < cnt; ++i) {
        if (20 + 16 * (u64)i + 16 > n) return -1;
        const u8 *e = b + 20 + 16 * i;
        sfov *v = &s->v[s->n];
        const u32 ko = rle16(e), len = rle32(e + 4), max = rle32(e + 8), dof = rle32(e + 12);
        v->fmt = rle16(e + 2);
        if ((u64)kt + ko >= n || (u64)dt + dof + len > n) return -1;
        snprintf(v->key, sizeof v->key, "%s", (const char *)b + kt + ko);
        if (v->fmt == 0x404) { v->len = 4; v->max = 4; }
        else if (v->fmt == 0x204) { v->len = len; v->max = max; }
        else if (v->fmt == 0x4) { v->len = len; v->max = max; }
        else return -1;
        v->val = calloc(1, (v->fmt == 0x404 ? 4 : len) + 1);
        if (!v->val) return -1;
        memcpy(v->val, b + dt + dof, v->fmt == 0x404 ? 4 : (v->fmt == 0x204 && len ? len - 1 : len));
        if (v->fmt == 0x204 && len) v->len = (u32)strlen((const char *)v->val) + 1;   /* Utf8Value.Length */
        ++s->n;
    }
    return 0;
}
static void sfo_free(sfo_t *s) { for (int i = 0; i < s->n; ++i) free(s->v[i].val); s->n = 0; }
static sfov *sfo_get(sfo_t *s, const char *k) { for (int i = 0; i < s->n; ++i) if (!strcmp(s->v[i].key, k)) return &s->v[i]; return NULL; }
static int sfo_set_str(sfo_t *s, const char *k, const char *val, u32 max)
{
    sfov *v = sfo_get(s, k);
    if (!v) { if (s->n == 64) return -1; v = &s->v[s->n++]; memset(v, 0, sizeof *v); snprintf(v->key, sizeof v->key, "%s", k); }
    free(v->val);
    v->fmt = 0x204; v->max = max; v->val = (u8 *)strdup(val); v->len = (u32)strlen(val) + 1;
    return v->val ? 0 : -1;
}
static int sfo_set_int(sfo_t *s, const char *k, u32 val)
{
    sfov *v = sfo_get(s, k);
    if (!v) { if (s->n == 64) return -1; v = &s->v[s->n++]; memset(v, 0, sizeof *v); snprintf(v->key, sizeof v->key, "%s", k); }
    free(v->val);
    v->fmt = 0x404; v->len = 4; v->max = 4; v->val = malloc(4);
    if (!v->val) return -1;
    wle32(v->val, val);
    return 0;
}
static int sfov_cmp(const void *a, const void *b) { return strcmp(((const sfov *)a)->key, ((const sfov *)b)->key); }
static u8 *sfo_serialize(sfo_t *s, u32 *size)
{
    qsort(s->v, (size_t)s->n, sizeof s->v[0], sfov_cmp);
    const u32 kto = 0x14 + 0x10 * (u32)s->n;
    u32 ks = 0, ds = 0;
    for (int i = 0; i < s->n; ++i) { ks += (u32)strlen(s->v[i].key) + 1; ds += s->v[i].max; }
    const u32 dto = (u32)align_up(kto + ks, 4), total = dto + ds;
    u8 *b = calloc(1, total + 4);
    if (!b) return NULL;
    memcpy(b, "\0PSF", 4); wle32(b + 4, 0x101); wle32(b + 8, kto); wle32(b + 12, dto); wle32(b + 16, (u32)s->n);
    u32 ko = 0, dof = 0;
    for (int i = 0; i < s->n; ++i) {
        const sfov *v = &s->v[i];
        u8 *e = b + 0x14 + 0x10 * i;
        wle16(e, (u16)ko); wle16(e + 2, v->fmt); wle32(e + 4, v->len); wle32(e + 8, v->max); wle32(e + 12, dof);
        memcpy(b + kto + ko, v->key, strlen(v->key) + 1);
        const u32 vl = v->fmt == 0x404 ? 4 : v->fmt == 0x204 ? (u32)strlen((const char *)v->val) + 1 : v->len;
        if ((u64)dto + dof + vl <= total) memcpy(b + dto + dof, v->val, vl);
        ko += (u32)strlen(v->key) + 1; dof += v->max;
    }
    *size = total;
    return b;
}
static void sfo_str(const sfov *v, char *out, size_t cap)   /* Value.ToString() */
{
    if (!v) { out[0] = 0; return; }
    if (v->fmt == 0x404) snprintf(out, cap, "0x%08x", rle32(v->val));
    else snprintf(out, cap, "%.*s", (int)(v->fmt == 0x4 ? v->len : (u32)strlen((const char *)v->val)), (const char *)v->val);
}

/* ---------------------------------------------------------------- inner PFS (unsigned, unencrypted) */
static void inode_common(u8 *o, const pnode *n, s64 t)
{
    wle16(o, n->mode); wle16(o + 2, n->nlink); wle32(o + 4, n->flags);
    wle64(o + 8, (u64)n->isize); wle64(o + 16, (u64)n->isize_c);
    for (int i = 0; i < 4; ++i) wle64(o + 24 + 8 * i, (u64)t);
    wle32(o + 96, n->blocks);
}
static void set_inode(pnode *n, u16 mode, u16 nlink, u32 flags, s64 size, s64 size_c, u32 blocks)
{
    n->mode = mode; n->nlink = nlink; n->flags = flags; n->isize = size; n->isize_c = size_c; n->blocks = blocks;
    memset(n->db, 0, sizeof n->db);
}
static void pfs_header(u8 *h, int sign, u64 ninodes, u64 ndblock, u64 dbc, s64 t)
{
    memset(h, 0, BS);
    wle64(h, 1); wle64(h + 8, 20130315);
    h[0x1A] = 1;                                 /* ReadOnly */
    wle16(h + 0x1C, sign ? 0xD : 0x8);           /* Signed | Encrypted | UnknownFlagAlwaysSet */
    wle32(h + 0x20, BS); wle64(h + 0x28, 1); wle64(h + 0x30, ninodes); wle64(h + 0x38, ndblock); wle64(h + 0x40, dbc);
    u8 *s = h + 0x50;                            /* InodeBlockSig (DinodeS64) */
    wle16(s + 2, 1); wle32(s + 4, sign ? 0 : FL_READONLY);
    wle64(s + 8, dbc * BS); wle64(s + 16, dbc * BS);
    for (int i = 0; i < 4; ++i) wle64(s + 24 + 8 * i, (u64)t);
    wle32(s + 96, (u32)dbc);
    for (u64 i = 0; i < dbc && i < 12; ++i) wle64(s + 104 + 40 * i + 32, sign ? 1 + i : (i ? (u64)-1 : 1));
    if (sign) wle32(h + 0x36C, 1);               /* UnknownIndex, then the 16-byte seed (zeros) at 0x370 */
    else wle32(h + 0x368, 1);
}
static int inner_build(ctx_t *c)
{
    const pp_pkg_opts *o = c->o;
    c->root = node_new("", NULL, 1);
    if (!c->root) return fail(c, "out of memory", NULL);
    if (scan_dir(c->root, o->app_dir, c->err, c->cap)) return -1;
    for (int i = 0; i < o->nextra; ++i) {   /* GP4 <file targ_path orig_path>: disc images stay where they are */
        const pp_pkg_extra *x = &o->extra[i];
        struct stat st;
        if (!x->target || !x->source) return fail(c, "invalid extra file", NULL);
        if (x->read) st.st_size = (off_t)x->size;
        else if (stat(x->source, &st) || !S_ISREG(st.st_mode)) return fail(c, "file not found: %s", x->source);
        char tp[1024]; snprintf(tp, sizeof tp, "%s", x->target);
        pnode *d = c->root; char *p = tp;
        for (char *s; (s = strchr(p, '/'));) {
            *s = 0;
            if (!name_ok(p)) return fail(c, "bad target path: %s", x->target);
            pnode *k = child(d, p, 1);
            if (!k && !(k = node_new(p, d, 1))) return fail(c, "out of memory", NULL);
            d = k; p = s + 1;
        }
        if (!name_ok(p)) return fail(c, "bad target path: %s", x->target);
        pnode *f = child(d, p, 0);
        if (!f && !(f = node_new(p, d, 0))) return fail(c, "out of memory", NULL);
        free(f->src);
        f->src = strdup(x->source); f->size = (u64)st.st_size; f->compress = x->compress && !o->compat;
        f->rd = x->read; f->rctx = x->rctx;
        if (!f->src) return fail(c, "out of memory", NULL);
    }
    c->sce_sys = child(c->root, "sce_sys", 1);
    if (!c->sce_sys) return fail(c, "the app folder has no sce_sys", NULL);
    if (!child(c->sce_sys, "keystone", 0)) {   /* PfsProperties.MakeInnerPFSProps (GD) */
        static u8 ks[96];
        make_keystone(c->pass, ks);
        pnode *k = node_new("keystone", c->sce_sys, 0);
        if (!k) return fail(c, "out of memory", NULL);
        k->mem = ks; k->size = sizeof ks;
    }
    /* dirs sorted by path; files in GetAllChildrenFiles order minus the sce_sys entries */
    plist alld = {0};
    if (all_dirs(c->root, &alld)) return fail(c, "out of memory", NULL);
    plist walk = {0};
    if (pl_add(&walk, c->root)) return fail(c, "out of memory", NULL);
    for (int i = 0; i < alld.n; ++i) if (pl_add(&walk, alld.v[i])) return fail(c, "out of memory", NULL);
    for (int i = 0; i < walk.n; ++i)
        for (int j = 0; j < walk.v[i]->nsf; ++j) {
            pnode *f = walk.v[i]->sf[j];
            f->entry_id = !strcmp(walk.v[i]->name, "sce_sys") ? entry_id_for(f->name) : 0;
            if (f->entry_id) continue;
            if (pl_add(&c->files, f)) return fail(c, "out of memory", NULL);
            c->raw_bytes += f->size;
        }
    free(walk.v);
    c->dirs = alld;
    qsort(c->dirs.v, (size_t)c->dirs.n, sizeof *c->dirs.v, path_cmp);
    plist fsorted = {0};
    for (int i = 0; i < c->files.n; ++i) if (pl_add(&fsorted, c->files.v[i])) return fail(c, "out of memory", NULL);
    qsort(fsorted.v, (size_t)fsorted.n, sizeof *fsorted.v, path_cmp);
    /* flat path table over dirs + files (FlatPathTable.Create) */
    const int nn = c->dirs.n + c->files.n;
    struct fe { u32 h, v; pnode *n; } *fe = calloc((size_t)nn + 1, sizeof *fe);
    if (!fe) return fail(c, "out of memory", NULL);
    for (int i = 0; i < nn; ++i) {
        pnode *n = i < c->dirs.n ? c->dirs.v[i] : c->files.v[i - c->dirs.n];
        fe[i].h = fpt_hash(n->path); fe[i].n = n;
    }
    for (int i = 0; i < nn && !c->has_cr; ++i) for (int j = i + 1; j < nn; ++j) if (fe[i].h == fe[j].h) { c->has_cr = 1; break; }
    /* inodes: superroot, flat_path_table, [collision_resolver], uroot, dirs, files (SetupRootStructure + add*Inodes) */
    u32 num = 0;
    set_inode(&c->sr, MODE_DIR, 1, FL_INTERNAL | FL_READONLY, BS, BS, 1); c->sr.ino = num++;
    set_inode(&c->fpt, MODE_FILE, 1, FL_INTERNAL | FL_READONLY, 0, 0, 1); c->fpt.ino = num++;
    pl_add(&c->inodes, &c->sr); pl_add(&c->inodes, &c->fpt);
    if (c->has_cr) { set_inode(&c->cr, MODE_FILE, 1, FL_INTERNAL | FL_READONLY, 0, 0, 1); c->cr.ino = num++; pl_add(&c->inodes, &c->cr); }
    pnode *r = c->root;
    set_inode(r, MODE_DIR, 3, FL_READONLY, BS, BS, 1); r->ino = num++; pl_add(&c->inodes, r);
    if (dirent_add(r, r->ino, PDT_DOT, ".") || dirent_add(r, r->ino, PDT_DOTDOT, "..")) return fail(c, "out of memory", NULL);
    for (int i = 0; i < c->dirs.n; ++i) {
        pnode *d = c->dirs.v[i];
        set_inode(d, MODE_DIR, 2, FL_READONLY, BS, 0, 1); d->ino = num++;
        if (dirent_add(d, d->ino, PDT_DOT, ".") || dirent_add(d, d->parent->ino, PDT_DOTDOT, "..") ||
            dirent_add(d->parent, d->ino, PDT_DIR, d->name) || pl_add(&c->inodes, d)) return fail(c, "out of memory", NULL);
        d->parent->nlink++;
    }
    for (int i = 0; i < fsorted.n; ++i) {
        pnode *f = fsorted.v[i];
        set_inode(f, MODE_FILE, 1, FL_READONLY, (s64)f->size, (s64)f->size, (u32)cdiv(f->size, BS)); f->ino = num++;
        if (dirent_add(f->parent, f->ino, PDT_FILE, f->name) || pl_add(&c->inodes, f)) return fail(c, "out of memory", NULL);
    }
    free(fsorted.v);
    /* flat path table values, sorted by hash; collisions go to the collision resolver */
    for (int i = 0; i < nn; ++i) fe[i].v = fe[i].n->ino | (fe[i].n->dir ? 0x20000000u : 0u);
    for (int i = 1; i < nn; ++i) { struct fe k = fe[i]; int j = i - 1; while (j >= 0 && fe[j].h > k.h) { fe[j + 1] = fe[j]; --j; } fe[j + 1] = k; }
    c->fpt_data = malloc((size_t)nn * 8 + 8);
    if (!c->fpt_data) { free(fe); return fail(c, "out of memory", NULL); }
    pnode crn; memset(&crn, 0, sizeof crn);
    u32 cr_off = 0;
    for (int i = 0; i < nn;) {
        int j = i; while (j < nn && fe[j].h == fe[i].h) ++j;
        u32 v = fe[i].v;
        if (j - i > 1) {   /* insertion order inside a hash = node order, as the C# dictionary lists */
            v = 0x80000000u | cr_off;
            for (int k = i; k < j; ++k) {
                if (dirent_add(&crn, fe[k].n->ino, fe[k].n->dir ? PDT_DIR : PDT_FILE, fe[k].n->path)) { free(fe); return fail(c, "out of memory", NULL); }
                cr_off = (u32)crn.dlen;
            }
            if (crn.dlen + 0x18 > crn.dcap) {
                u8 *nd = realloc(crn.dent, crn.dlen + 0x18 + 256);
                if (!nd) { free(fe); return fail(c, "out of memory", NULL); }
                crn.dent = nd; crn.dcap = crn.dlen + 0x18 + 256;
            }
            memset(crn.dent + crn.dlen, 0, 0x18);
            crn.dlen += 0x18;
            cr_off = (u32)crn.dlen;
        }
        wle32(c->fpt_data + c->fpt_len, fe[i].h);
        wle32(c->fpt_data + c->fpt_len + 4, v);
        c->fpt_len += 8;
        i = j;
    }
    free(fe);
    c->cr_data = crn.dent; c->cr_len = crn.dlen;
    /* superroot dirents */
    if (dirent_add(&c->sr, c->fpt.ino, PDT_FILE, "flat_path_table") ||
        (c->has_cr && dirent_add(&c->sr, c->cr.ino, PDT_FILE, "collision_resolver")) ||
        dirent_add(&c->sr, r->ino, PDT_DIR, "uroot")) return fail(c, "out of memory", NULL);
    /* layout (CalculateDataBlockLayout, unsigned) */
    const u64 per = BS / 0xA8, ninodes = (u64)c->inodes.n, dbc = cdiv(ninodes, per);
    u64 nd = 1 + dbc;
    c->sr.db[0] = (s32)nd; nd += c->sr.blocks;
    c->fpt.db[0] = (s32)nd++;
    c->fpt.isize = c->fpt.isize_c = (s64)c->fpt_len; c->fpt.blocks = (u32)cdiv(c->fpt_len, BS);
    for (u32 i = 1; i < c->fpt.blocks && i < 12; ++i) c->fpt.db[i] = (s32)nd++;
    if (!c->has_cr) nd++;
    else {
        c->cr.db[0] = (s32)nd++;
        c->cr.isize = c->cr.isize_c = (s64)c->cr_len; c->cr.blocks = (u32)cdiv(c->cr_len, BS);
        for (u32 i = 1; i < c->cr.blocks && i < 12; ++i) c->cr.db[i] = (s32)nd++;
    }
    plist nodes = {0};   /* root, dirs, files */
    pl_add(&nodes, r);
    for (int i = 0; i < c->dirs.n; ++i) pl_add(&nodes, c->dirs.v[i]);
    for (int i = 0; i < c->files.n; ++i) pl_add(&nodes, c->files.v[i]);
    if (nodes.n != 1 + c->dirs.n + c->files.n) { free(nodes.v); return fail(c, "out of memory", NULL); }
    c->meta_blocks = 0;
    for (int i = 0; i < nodes.n; ++i) {
        pnode *n = nodes.v[i];
        const u64 sz = n->dir ? n->dlen : n->size, blocks = cdiv(sz, BS);
        if (n->dir && n->dlen > BS - 280) { free(nodes.v); return fail(c, "directory with too many files: %s", n->path); }
        if (!n->dir && !c->meta_blocks) c->meta_blocks = nd;
        n->db[0] = (s32)nd; n->blocks = (u32)blocks;
        n->isize = n->dir ? (s64)align_up(sz, BS) : (s64)sz;
        if (!n->isize_c) n->isize_c = n->isize;
        for (u64 k = 1; k < blocks && k < 12; ++k) n->db[k] = -1;
        nd += blocks;
    }
    free(nodes.v);
    if (!c->meta_blocks) c->meta_blocks = nd;
    if (nd < 0x55) nd = 0x55;   /* MinBlocks hack for GD (5.3 MiB) */
    c->in_blocks = nd;
    /* metadata blocks in RAM */
    c->meta = calloc((size_t)c->meta_blocks, BS);
    if (!c->meta) return fail(c, "out of memory", NULL);
    pfs_header(c->meta, 0, ninodes, nd, dbc, c->t);
    u64 pos = BS;
    for (int i = 0; i < c->inodes.n; ++i) {
        pnode *n = c->inodes.v[i];
        u8 *ip = c->meta + pos;
        inode_common(ip, n, c->t);
        for (int k = 0; k < 12; ++k) wle32(ip + 100 + 4 * k, (u32)n->db[k]);
        pos += 0xA8;
        if (pos % BS > BS - 0xA8) pos += BS - pos % BS;
    }
    memcpy(c->meta + (dbc + 1) * BS, c->sr.dent, c->sr.dlen);
    memcpy(c->meta + (u64)c->fpt.db[0] * BS, c->fpt_data, c->fpt_len);
    if (c->has_cr) memcpy(c->meta + (u64)c->cr.db[0] * BS, c->cr_data, c->cr_len);
    for (int i = -1; i < c->dirs.n; ++i) {
        pnode *d = i < 0 ? r : c->dirs.v[i];
        memcpy(c->meta + (u64)d->db[0] * BS, d->dent, d->dlen);
    }
    return 0;
}

/* ---------------------------------------------------------------- stage 1: inner image -> pfs_image.dat (PFSC) */
typedef struct { u8 *in, *out; uLongf olen; int want; } cjob;
typedef struct { cjob *j; int n, tid, nt; } cwork;
static void *cwork_run(void *a)
{
    cwork *w = (cwork *)a;
    for (int i = w->tid; i < w->n; i += w->nt) {
        cjob *j = &w->j[i];
        j->olen = 0;
        if (!j->want) continue;
        uLongf cl = compressBound(BS);
        if (compress2(j->out, &cl, j->in, BS, 7) == Z_OK && cl < BS) j->olen = cl;
    }
    return NULL;
}
typedef struct { int fi; int fd; } rcur;
static int inner_block(ctx_t *c, rcur *rc, u64 b, u8 *buf, int *compress)
{
    *compress = 0;
    if (b < c->meta_blocks) { memcpy(buf, c->meta + b * BS, BS); return 0; }
    while (rc->fi < c->files.n) {
        pnode *f = c->files.v[rc->fi];
        const u64 s = (u64)f->db[0], e = s + f->blocks;
        if (b < e && f->blocks) {
            if (b < s) break;
            const u64 off = (b - s) * BS, want = f->size - off < BS ? f->size - off : BS;
            if (f->mem) memcpy(buf, f->mem + off, (size_t)want);
            else if (f->rd) { if (f->rd(f->rctx, off, buf, (size_t)want)) return fail(c, "read error: %s", f->src); }
            else {
                if (rc->fd < 0 && (rc->fd = open(f->src, O_RDONLY)) < 0) return fail(c, "cannot read %s", f->src);
                if (rd_all(rc->fd, off, buf, (size_t)want)) return fail(c, "read error: %s", f->src);
            }
            if (want < BS) memset(buf + want, 0, BS - want);
            *compress = f->compress;
            return 0;
        }
        if (rc->fd >= 0) { close(rc->fd); rc->fd = -1; }
        ++rc->fi;
    }
    memset(buf, 0, BS);
    return 0;
}
static int img_chunk(ctx_t *c, u8 *chunk, size_t *fill, const u8 *p, size_t n, u64 *at, int fd)
{   /* appends to pfs_image.dat, signing each completed 64 KiB chunk (outer data-block HMAC) */
    while (n) {
        size_t k = BS - *fill; if (k > n) k = n;
        memcpy(chunk + *fill, p, k); *fill += k; p += k; n -= k;
        if (*fill == BS) {
            const u64 idx = *at / BS;
            if (wr_all(fd, *at, chunk, BS)) return fail(c, "write error (disk full?)", NULL);
            hmac_calc(&c->sign, chunk, BS, c->sigs + 32 * idx);
            *at += BS; *fill = 0;
        }
    }
    return 0;
}
static int stage_image(ctx_t *c)
{
    const pp_pkg_opts *o = c->o;
    const u64 nb = c->in_blocks, ptab = (nb + 1) * 8;
    const u64 hsize = BS + (ptab > BS - 0x400 ? cdiv(ptab - (BS - 0x400), BS) * BS : 0);
    c->nsig = cdiv(hsize + nb * BS, BS) + 1;
    c->sigs = calloc((size_t)c->nsig, 32);
    u64 *offs = malloc(sizeof *offs * (size_t)(nb + 1));
    const int nt = o->threads > 0 ? (o->threads > 8 ? 8 : o->threads) : 4, NB = 16 * nt;
    cjob *jobs = calloc((size_t)NB, sizeof *jobs);
    u8 *inb = malloc((size_t)NB * BS), *outb = malloc((size_t)NB * compressBound(BS)), *chunk = malloc(BS);
    int fd = -1, rc = -1;
    rcur cur = {0, -1};
    if (!c->sigs || !offs || !jobs || !inb || !outb || !chunk) { fail(c, "out of memory", NULL); goto out; }
    for (int i = 0; i < NB; ++i) { jobs[i].in = inb + (size_t)i * BS; jobs[i].out = outb + (size_t)i * compressBound(BS); }
    fd = open(c->img_path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { fail(c, "cannot create %s", c->img_path); goto out; }
    u64 at = hsize; size_t fill = 0;
    offs[0] = hsize;
    for (u64 b0 = 0; b0 < nb; b0 += (u64)NB) {
        if (cancelled(c)) { rc = 1; goto out; }
        const int n = (int)(nb - b0 < (u64)NB ? nb - b0 : (u64)NB);
        for (int i = 0; i < n; ++i) if (inner_block(c, &cur, b0 + (u64)i, jobs[i].in, &jobs[i].want)) goto out;
        int any = 0;
        for (int i = 0; i < n; ++i) any |= jobs[i].want;
        if (any) {
            pthread_t th[8]; cwork w[8]; int ok[8] = {0}, all = 1;
            for (int t = 0; t < nt; ++t) w[t] = (cwork){jobs, n, t, nt};
            for (int t = 1; t < nt; ++t) { ok[t] = pthread_create(&th[t], NULL, cwork_run, &w[t]) == 0; all &= ok[t]; }
            if (all) cwork_run(&w[0]);
            for (int t = 1; t < nt; ++t) if (ok[t]) pthread_join(th[t], NULL);
            if (!all) { cwork one = {jobs, n, 0, 1}; cwork_run(&one); }   /* no threads: everything inline */
        } else for (int i = 0; i < n; ++i) jobs[i].olen = 0;
        for (int i = 0; i < n; ++i) {
            const int cz = jobs[i].olen > 0;
            if (img_chunk(c, chunk, &fill, cz ? jobs[i].out : jobs[i].in, cz ? jobs[i].olen : BS, &at, fd)) goto out;
            offs[b0 + (u64)i + 1] = offs[b0 + (u64)i] + (cz ? jobs[i].olen : BS);
        }
        if (o->progress) o->progress(o->ctx, PP_PKG_STAGE_IMAGE, b0 + (u64)n, nb);
    }
    c->stored = offs[nb];
    if (fill) {   /* last partial chunk: the file ends here, the outer block is zero-padded */
        if (wr_all(fd, at, chunk, fill)) { fail(c, "write error (disk full?)", NULL); goto out; }
        memset(chunk + fill, 0, BS - fill);
        hmac_calc(&c->sign, chunk, BS, c->sigs + 32 * (at / BS));
    }
    {   /* PFSC header (PFSCWriter / MkPFS layout), then its chunks' signatures */
        u8 *h = calloc(1, (size_t)hsize);
        if (!h) { fail(c, "out of memory", NULL); goto out; }
        memcpy(h, "PFSC", 4); wle32(h + 4, 0); wle32(h + 8, 6); wle32(h + 12, BS);
        wle64(h + 16, BS); wle64(h + 24, 0x400); wle64(h + 32, hsize); wle64(h + 40, nb * BS);
        for (u64 b = 0; b <= nb; ++b) wle64(h + 0x400 + 8 * b, offs[b]);
        const int bad = wr_all(fd, 0, h, (size_t)hsize);
        for (u64 k = 0; !bad && k < hsize / BS; ++k) hmac_calc(&c->sign, h + k * BS, BS, c->sigs + 32 * k);
        free(h);
        if (bad) { fail(c, "write error (disk full?)", NULL); goto out; }
    }
    rc = 0;
out:
    if (cur.fd >= 0) close(cur.fd);
    if (fd >= 0 && close(fd) && !rc) rc = fail(c, "write error (disk full?)", NULL);
    free(offs); free(jobs); free(inb); free(outb); free(chunk);
    return rc;
}

/* ---------------------------------------------------------------- stage 2: outer PFS (signed + encrypted) */
static int fin_push(ctx_t *c, u64 block, u64 off, u32 size)
{
    if (c->nfin == c->cfin) {
        const size_t nc = c->cfin ? c->cfin * 2 : 64;
        struct fsig *nf = realloc(c->fin, sizeof *nf * nc);
        if (!nf) return -1;
        c->fin = nf; c->cfin = nc;
    }
    c->fin[c->nfin++] = (struct fsig){block, off, size};
    return 0;
}
static u64 ino_off(u32 number, u32 slot) { return BS + 0x2C8ull * number + 0x64 + 36ull * slot; }
static u64 calc_ib(u64 size)
{
    u64 blocks = cdiv(size, BS), ib = 0;
    if (blocks > 12) { blocks -= 12; ib++; }
    if (blocks > SPB) { blocks -= SPB; ib += 1 + cdiv(blocks, SPB); }
    return ib;
}
static int outer_layout(ctx_t *c)
{
    const u64 S = c->stored, fblocks = cdiv(S, BS);
    if (fin_push(c, 0, 0x380, 0x5A0) || fin_push(c, 1, 0xB8, BS) || fin_push(c, 2, ino_off(0, 0), BS) || fin_push(c, 3, ino_off(1, 0), BS))
        return fail(c, "out of memory", NULL);
    c->empty_block = 4;
    c->ib_start = 5;
    c->n_ib = calc_ib(S);   /* the root dir needs none */
    u64 nd = c->ib_start + c->n_ib;
    c->root_block = nd++;
    c->file_start = nd;
    c->fsig_off = malloc(sizeof *c->fsig_off * (size_t)(fblocks + 1));
    if (!c->fsig_off) return fail(c, "out of memory", NULL);
    u64 ib = c->ib_start, k = 0;
    for (; k < fblocks && k < 12; ++k) c->fsig_off[k] = ino_off(3, (u32)k);
    nd += k;
    if (fblocks > 12) {
        if (fin_push(c, ib, ino_off(3, 12), BS)) return fail(c, "out of memory", NULL);
        for (u64 po = 0; k < fblocks && k < 12 + SPB; ++k, po += 36) c->fsig_off[k] = ib * BS + po;
        nd += k - 12;
        ib++;
    }
    if (fblocks > 12 + SPB) {
        if (fin_push(c, ib, ino_off(3, 13), BS)) return fail(c, "out of memory", NULL);
        const u64 ib1 = ib;
        for (u64 i = 0; i < SPB && k < fblocks; ++i) {
            if (fin_push(c, ++ib, ib1 * BS + i * 36, BS)) return fail(c, "out of memory", NULL);
            for (u64 j = 0; j < SPB && k < fblocks; ++j, ++k, ++nd) c->fsig_off[k] = ib * BS + j * 36;
        }
    }
    if (k != fblocks) return fail(c, "package too large", NULL);
    c->out_blocks = nd;
    return 0;
}
static int outer_meta(ctx_t *c)
{
    const u64 S = c->stored, fblocks = cdiv(S, BS);
    c->ometa = calloc((size_t)c->file_start, BS);
    if (!c->ometa) return fail(c, "out of memory", NULL);
    u8 *m = c->ometa;
    pfs_header(m, 1, 4, c->out_blocks, 1, c->t);
    pnode sr, fp, ur, fi;   /* superroot 0, flat_path_table 1, uroot 2, pfs_image.dat 3 */
    memset(&sr, 0, sizeof sr); memset(&fp, 0, sizeof fp); memset(&ur, 0, sizeof ur); memset(&fi, 0, sizeof fi);
    set_inode(&sr, MODE_DIR, 1, FL_INTERNAL | FL_UNK23, BS, BS, 1);
    set_inode(&fp, MODE_FILE, 1, FL_INTERNAL | FL_UNK23, 8, 8, 1);
    set_inode(&ur, MODE_DIR, 3, FL_UNK23, BS, BS, 1);
    set_inode(&fi, MODE_FILE, 1, FL_COMPRESSED | FL_UNK23, (s64)S, (s64)(c->in_blocks * BS), (u32)fblocks);
    pnode *in[4] = {&sr, &fp, &ur, &fi};
    const u64 start[4] = {2, 3, c->root_block, c->file_start};
    for (int i = 0; i < 4; ++i) {
        u8 *ip = m + BS + 0x2C8ull * i;
        inode_common(ip, in[i], c->t);
        wle32(ip + 100 + 32, (u32)start[i]);
    }
    if (dirent_add(&sr, 1, PDT_FILE, "flat_path_table") || dirent_add(&sr, 2, PDT_DIR, "uroot") ||
        dirent_add(&ur, 2, PDT_DOT, ".") || dirent_add(&ur, 2, PDT_DOTDOT, "..") || dirent_add(&ur, 3, PDT_FILE, "pfs_image.dat")) {
        free(sr.dent); free(ur.dent);
        return fail(c, "out of memory", NULL);
    }
    memcpy(m + 2 * BS, sr.dent, sr.dlen);
    wle32(m + 3 * BS, fpt_hash("/pfs_image.dat")); wle32(m + 3 * BS + 4, 3);
    memcpy(m + c->root_block * BS, ur.dent, ur.dlen);
    free(sr.dent); free(ur.dent);
    /* data signatures: the root dir block, then every chunk of pfs_image.dat (taken in stage 1) */
    u8 sig[32];
    hmac_calc(&c->sign, m + c->root_block * BS, BS, sig);
    memcpy(m + ino_off(2, 0), sig, 32); wle32(m + ino_off(2, 0) + 32, (u32)c->root_block);
    for (u64 k = 0; k < fblocks; ++k) {
        u8 *d = m + c->fsig_off[k];
        if (c->fsig_off[k] + 36 > c->file_start * BS) return fail(c, "signature layout error", NULL);
        memcpy(d, c->sigs + 32 * k, 32); wle32(d + 32, (u32)(c->file_start + k));
    }
    /* indirect blocks, inode block, header: last pushed first (dependency order) */
    for (size_t i = c->nfin; i-- > 0;) {
        const struct fsig *f = &c->fin[i];
        hmac_calc(&c->sign, m + f->block * BS, f->size, sig);
        memcpy(m + f->off, sig, 32); wle32(m + f->off + 32, (u32)f->block);
    }
    return 0;
}
static int stage_package_pfs(ctx_t *c, u64 pfs_off)
{
    const pp_pkg_opts *o = c->o;
    const u64 fblocks = cdiv(c->stored, BS);
    int ifd = open(c->img_path, O_RDONLY);
    if (ifd < 0) return fail(c, "cannot read %s", c->img_path);
    const int NB = 16;
    u8 *buf = malloc((size_t)NB * BS), h[32];
    if (!buf) { close(ifd); return fail(c, "out of memory", NULL); }
    sha_t full; sha_init(&full);
    int rc = -1;
    for (u64 b0 = 0; b0 < c->out_blocks; b0 += (u64)NB) {
        if (cancelled(c)) { rc = 1; goto out; }
        const u64 n = c->out_blocks - b0 < (u64)NB ? c->out_blocks - b0 : (u64)NB;
        for (u64 i = 0; i < n; ++i) {
            const u64 b = b0 + i;
            u8 *p = buf + i * BS;
            if (b < c->file_start) memcpy(p, c->ometa + b * BS, BS);
            else {
                const u64 k = b - c->file_start, off = k * BS, want = k + 1 == fblocks ? c->stored - off : BS;
                if (rd_all(ifd, off, p, (size_t)want)) { fail(c, "read error: %s", c->img_path); goto out; }
                if (want < BS) memset(p + want, 0, BS - want);
            }
            if (b != 0 && b != c->empty_block)
                for (u64 s = 0; s < 16; ++s) xts_enc(&c->dk, &c->tk, b * 16 + s, p + s * 0x1000, 0x1000);
            sha_update(&full, p, BS);
            sha256(p, BS, h);
            const u64 chunk = pfs_off / BS + b;
            if (4 * chunk + 4 <= c->chunk_sha_len) memcpy(c->chunk_sha + 4 * chunk, h, 4);
            if (b == 0) memcpy(c->pfs_signed_digest, h, 32);
        }
        if (wr_all(c->fd, pfs_off + b0 * BS, buf, (size_t)(n * BS))) { fail(c, "write error (disk full?)", NULL); goto out; }
        if (o->progress) o->progress(o->ctx, PP_PKG_STAGE_PACKAGE, b0 + n, c->out_blocks);
    }
    sha_final(&full, c->pfs_image_digest);
    rc = 0;
out:
    free(buf);
    close(ifd);
    return rc;
}

/* ---------------------------------------------------------------- stage 3: PKG body and header */
enum { E_KEYS, E_IMGKEY, E_GDIG, E_METAS, E_DIGESTS, E_NAMES, E_CHUNKDAT, E_CHUNKSHA, E_CHUNKXML, E_LIC, E_LICINFO, E_SFO, E_PSRES, E_FIRSTFILE };
typedef struct { u32 id; char name[40]; u8 *data; u32 len; u32 f1, f2, off, size, noff; } entry_t;
static void meta_bytes(const entry_t *e, u8 out[32])
{
    memset(out, 0, 32);
    wbe32(out, e->id); wbe32(out + 4, e->noff); wbe32(out + 8, e->f1); wbe32(out + 12, e->f2); wbe32(out + 16, e->off); wbe32(out + 20, e->size);
}
static int ent_cmp_id(const void *a, const void *b) { const entry_t *x = *(entry_t *const *)a, *y = *(entry_t *const *)b; return x->id < y->id ? -1 : x->id > y->id; }
static int ent_cmp_name(const void *a, const void *b)
{
    const entry_t *x = *(entry_t *const *)a, *y = *(entry_t *const *)b;
    if (!x->name[0] || !y->name[0]) return x->name[0] ? 1 : y->name[0] ? -1 : 0;
    return strcmp(x->name, y->name);
}
static void pkg_header(u8 *h, const ctx_t *c, u32 nent, u32 main_size, u64 body_size, u32 promote, u64 pfs_off, u64 pfs_size,
                       const u8 *sc1, const u8 *sc2, const u8 *dth, const u8 *bd)
{
    memset(h, 0, 0x1000);
    memcpy(h, "\x7f" "CNT", 4);
    wbe32(h + 4, 1); wbe32(h + 0x0C, 0xF); wbe32(h + 0x10, nent); wbe16(h + 0x14, 6); wbe16(h + 0x16, (u16)nent);
    wbe32(h + 0x18, 0x2A80); wbe32(h + 0x1C, main_size); wbe64(h + 0x20, 0x2000); wbe64(h + 0x28, body_size);
    memcpy(h + 0x40, c->cid, 36);
    wbe32(h + 0x70, 0xF); wbe32(h + 0x74, 0x1A); wbe32(h + 0x78, 0x0A000000); wbe32(h + 0x7C, promote);
    wbe32(h + 0x80, 0x20161020); wbe32(h + 0x84, 0x1738551); wbe32(h + 0x9C, 1);
    if (sc1) memcpy(h + 0x100, sc1, 32);
    if (sc2) memcpy(h + 0x120, sc2, 32);
    if (dth) memcpy(h + 0x140, dth, 32);
    if (bd) memcpy(h + 0x160, bd, 32);
    wbe32(h + 0x400, 1); wbe32(h + 0x404, 1); wbe64(h + 0x408, 0x80000000000003CCull);
    wbe64(h + 0x410, pfs_off); wbe64(h + 0x418, pfs_size); wbe64(h + 0x420, 0); wbe64(h + 0x428, pfs_off + pfs_size);
    wbe64(h + 0x430, pfs_off + pfs_size); wbe32(h + 0x438, 0x10000); wbe32(h + 0x43C, 0xD0000);
    memcpy(h + 0x440, c->pfs_image_digest, 32); memcpy(h + 0x460, c->pfs_signed_digest, 32);
}
static const char MANIFEST[] =
    "\xef\xbb\xbf<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\"?>\r\n"
    "<psproject fmt=\"playgo-manifest\" version=\"0990\">\r\n"
    "  <volume>\r\n"
    "    <chunk_info chunk_count=\"1\" scenario_count=\"1\">\r\n"
    "      <scenarios default_id=\"0\">\r\n"
    "        <scenario id=\"0\" type=\"sp\" initial_chunk_count=\"1\" label=\"Scenario #0\">0</scenario>\r\n"
    "      </scenarios>\r\n"
    "    </chunk_info>\r\n"
    "  </volume>\r\n"
    "</psproject>\r\n";
static void chunkdat(u8 *b, const char *cid, u64 pkg_size, u64 inner_size)
{
    static const u32 tab[16] = {256, 32, 288, 2, 304, 9, 320, 16, 352, 32, 384, 2, 400, 12, 336, 16};
    memset(b, 0, 416);
    wle32(b, 0x6f676c70); wle16(b + 8, 1); wle16(b + 10, 1); wle16(b + 12, 1); wle16(b + 14, 1);
    wle32(b + 16, 416); wle16(b + 22, 1);
    memset(b + 32, 0xff, 32); memcpy(b + 64, cid, 36);
    for (int i = 0; i < 16; ++i) wle32(b + 0xC0 + 4 * i, tab[i]);
    b[0x100] = 0x80; b[0x102] = 3; wle16(b + 0x10E, 1); wle64(b + 0x110, ~0ull);
    memcpy(b + 0x130, "Chunk #0", 8);
    wle64(b + 0x148, pkg_size); wle64(b + 0x158, inner_size);
    b[0x160] = 1; wle16(b + 0x174, 1); wle16(b + 0x176, 1);
    memcpy(b + 0x190, "Scenario #0", 11);
}
static int license_dat(u8 *b, const char *cid)
{
    memset(b, 0, 0x400);
    wbe32(b, 0x52494600); wbe16(b + 4, 1); wbe16(b + 6, 0xFFFF); wbe64(b + 0x10, 1364222275ull); wbe64(b + 0x18, 0x7FFFFFFFFFFFFFFFull);
    memcpy(b + 0x20, cid, 36);
    wbe16(b + 0x50, 0x200); wbe16(b + 0x52, 0xF); wbe16(b + 0x54, 0x1A); wbe16(b + 0x56, 3); wbe32(b + 0x64, 1);
    u8 c48[48] = {0}, h[32];
    memcpy(c48, cid, 36);
    sha256(c48, 48, h);
    memcpy(b + 0x260, h, 16);        /* SecretIv */
    memcpy(b + 0x270, h + 16, 16);   /* Secret (144 bytes; no entitlement key) */
    aes_cbc_enc(PK_RIF_DEBUG_KEY, b + 0x260, b + 0x270, 144);
    u8 hash[32];
    sha256(b, 0x300, hash);
    return rsa_sign_sha256(PK_RIF_N, PK_RIF_D, hash, b + 0x300);
}
static int stage_body(ctx_t *c, entry_t *E, int ne, u8 *sfo, u32 sfo_len, u64 body_size, u64 pfs_off, u64 pfs_size)
{
    const u64 pkg_size = pfs_off + pfs_size;
    const u32 main_size = E[E_KEYS].size + E[E_IMGKEY].size + E[E_GDIG].size + E[E_METAS].size + E[E_DIGESTS].size;
    /* general digests (Pkg.CalcGeneralDigests) */
    u8 hd[0x1000], hdig[32], cdig[32], mpd[32], pdig[32];
    pkg_header(hd, c, (u32)ne, main_size, body_size, (u32)(body_size + 0x2000), pfs_off, pfs_size, NULL, NULL, NULL, NULL);
    {   /* Pkg.ComputeHeaderDigest: header fields so far, [0:64] + [0x400:0x480] */
        sha_t s; sha_init(&s);
        sha_update(&s, hd, 64); sha_update(&s, hd + 0x400, 128); sha_final(&s, hdig);
    }
    sfo_t sp;
    if (sfo_parse(&sp, sfo, sfo_len)) return fail(c, "param.sfo is not valid", NULL);
    char mp[512], v[256];
    snprintf(mp, sizeof mp, "ATTRIBUTE"); sfo_str(sfo_get(&sp, "ATTRIBUTE"), v, sizeof v); strncat(mp, v, sizeof mp - strlen(mp) - 1);
    if (sfo_get(&sp, "ATTRIBUTE2")) { strncat(mp, "ATTRIBUTE2", sizeof mp - strlen(mp) - 1); sfo_str(sfo_get(&sp, "ATTRIBUTE2"), v, sizeof v); strncat(mp, v, sizeof mp - strlen(mp) - 1); }
    strncat(mp, "CATEGORY", sizeof mp - strlen(mp) - 1); sfo_str(sfo_get(&sp, "CATEGORY"), v, sizeof v); strncat(mp, v, sizeof mp - strlen(mp) - 1);
    strncat(mp, "FORMAT", sizeof mp - strlen(mp) - 1); sfo_str(sfo_get(&sp, "FORMAT"), v, sizeof v); strncat(mp, v, sizeof mp - strlen(mp) - 1);
    strncat(mp, "PUBTOOLVER", sizeof mp - strlen(mp) - 1); sfo_str(sfo_get(&sp, "PUBTOOLVER"), v, sizeof v); strncat(mp, v, sizeof mp - strlen(mp) - 1);
    sfo_free(&sp);
    sha256(mp, strlen(mp), mpd);
    sha256(sfo, sfo_len, pdig);
    {
        u8 cd[48 + 8 + 64];
        memset(cd, 0, sizeof cd);
        memcpy(cd, c->cid, 36); wbe32(cd + 48, 0xF); wbe32(cd + 52, 0x1A);
        memcpy(cd + 56, c->pfs_image_digest, 32); memcpy(cd + 88, mpd, 32);
        sha256(cd, sizeof cd, cdig);
    }
    u8 *g = E[E_GDIG].data;
    memset(g, 0, 0x180);
    wbe16(g, 0xD256); wbe16(g + 2, 0x100); wbe32(g + 28, 0x6E);
    memcpy(g + 32, cdig, 32); memcpy(g + 64, c->pfs_image_digest, 32); memcpy(g + 96, hdig, 32);
    memcpy(g + 160, mpd, 32); memcpy(g + 192, pdig, 32);
    /* ChunkSha / ChunkDat final values */
    memcpy(E[E_CHUNKSHA].data, c->chunk_sha, (size_t)c->chunk_sha_len);
    chunkdat(E[E_CHUNKDAT].data, c->cid, pkg_size, c->in_blocks * BS);
    /* metas (sorted by id) */
    entry_t *byid[64];
    for (int i = 0; i < ne; ++i) byid[i] = &E[i];
    qsort(byid, (size_t)ne, sizeof *byid, ent_cmp_id);
    for (int i = 0; i < ne; ++i) meta_bytes(byid[i], E[E_METAS].data + 32 * i);
    /* body in RAM: entries at their offsets, the three encrypted ones AES-CBC with their per-entry key */
    u8 *body = calloc(1, (size_t)body_size);
    if (!body) return fail(c, "out of memory", NULL);
    for (int i = 0; i < ne; ++i) {
        entry_t *e = &E[i];
        u8 *dst = body + (e->off - 0x2000);
        memcpy(dst, e->data, e->size);
        if (e->f1 & 0x80000000u) {
            u8 mb[32 + 32], ik[32];
            meta_bytes(e, mb);
            compute_keys(c->cid, c->pass, (e->f2 & 0xF000) >> 12, mb + 32);
            sha256(mb, 64, ik);
            aes_cbc_enc(ik + 16, ik, dst, e->size);
        }
    }
    /* entry digests (CalcBodyDigests), skipping metas[0] = DIGESTS */
    entry_t *dg = &E[E_DIGESTS];
    for (int i = 1; i < ne; ++i) {
        u8 hh[32];
        sha256(body + (byid[i]->off - 0x2000), byid[i]->size, hh);
        memcpy(dg->data + 32 * i, hh, 32);
        memcpy(body + (dg->off - 0x2000) + 32 * i, hh, 32);
    }
    u8 bdig[32], dth[32], sc1[32], sc2[32];
    sha256(body, (size_t)body_size, bdig);
    sha256(dg->data, dg->size, dth);
    {
        sha_t s1, s2; sha_init(&s1); sha_init(&s2);
        const int sc[5] = {E_KEYS, E_IMGKEY, E_GDIG, E_METAS, E_DIGESTS};
        for (int k = 0; k < 5; ++k) sha_update(&s1, body + (E[sc[k]].off - 0x2000), E[sc[k]].size);
        for (int k = 0; k < 4; ++k) sha_update(&s2, body + (E[sc[k]].off - 0x2000), sc[k] == E_METAS ? 6 * 0x20 : E[sc[k]].size);
        sha_final(&s1, sc1); sha_final(&s2, sc2);
    }
    pkg_header(hd, c, (u32)ne, main_size, body_size, (u32)(body_size + 0x2000), pfs_off, pfs_size, sc1, sc2, dth, bdig);
    u8 head[0x2000];
    memset(head, 0, sizeof head);
    memcpy(head, hd, 0x1000);
    sha256(head, 0xFE0, head + 0xFE0);
    u8 h1000[32];
    sha256(head, 0x1000, h1000);
    rsa_encrypt_key(PK_PKG_PUBLIC_KEYS + 3 * 256, h1000, head + 0x1000);
    int rc = wr_all(c->fd, 0x2000, body, (size_t)body_size) || wr_all(c->fd, 0, head, sizeof head) ? -1 : 0;
    free(body);
    return rc ? fail(c, "write error (disk full?)", NULL) : 0;
}

/* ================================================================== driver */
static void ctx_free(ctx_t *c)
{
    node_free(c->root);
    free(c->sr.dent); free(c->fpt.dent); free(c->cr.dent);
    free(c->dirs.v); free(c->files.v); free(c->inodes.v);
    free(c->fpt_data); free(c->cr_data); free(c->meta); free(c->sigs);
    free(c->ometa); free(c->fsig_off); free(c->fin); free(c->chunk_sha);
}
static u8 *slurp(const char *p, u32 *len, u32 max)
{
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    u8 *b = NULL;
    if (!fstat(fd, &st) && st.st_size > 0 && (u64)st.st_size <= max && (b = malloc((size_t)st.st_size + 1))) {
        if (rd_all(fd, 0, b, (size_t)st.st_size)) { free(b); b = NULL; } else *len = (u32)st.st_size;
    }
    close(fd);
    return b;
}
int pp_pkg_build(const pp_pkg_opts *o, pp_pkg_result *res, char *err, size_t cap)
{
    ctx_t cx, *c = &cx;
    memset(c, 0, sizeof *c);
    c->o = o; c->err = err; c->cap = cap; c->fd = -1;
    err[0] = 0;
    if (res) memset(res, 0, sizeof *res);
    if (!o || !o->app_dir || !o->out_pkg) { snprintf(err, cap, "invalid request"); return -1; }
    {   /* the accelerated paths must agree with the portable code, else use the portable code */
        char e2[64];
        if (pp_pkg_selftest(e2, sizeof e2)) g_force_sw = 1;
    }
    snprintf(c->pass, sizeof c->pass, "%s", o->passcode ? o->passcode : "00000000000000000000000000000000");
    if (strlen(c->pass) != 32) { snprintf(err, cap, "the passcode must be 32 characters"); return -1; }
    c->t = o->time ? o->time : (s64)time(NULL);
    snprintf(c->img_path, sizeof c->img_path, "%s.pfsimg", o->out_pkg);
    snprintf(c->part, sizeof c->part, "%s.part", o->out_pkg);
    int rc = -1;
    u8 *sfo = NULL, *sfo2 = NULL;
    entry_t E[64];
    memset(E, 0, sizeof E);
    int ne = 0;
    /* content ID from param.sfo */
    char sp[2048];
    snprintf(sp, sizeof sp, "%s/sce_sys/param.sfo", o->app_dir);
    u32 sfo_len = 0;
    if (!(sfo = slurp(sp, &sfo_len, 1u << 20))) { fail(c, "cannot read %s", sp); goto out; }
    {
        sfo_t s;
        if (sfo_parse(&s, sfo, sfo_len)) { fail(c, "param.sfo is not valid", NULL); goto out; }
        sfov *v = sfo_get(&s, "CONTENT_ID");
        if (v && v->fmt != 0x404) snprintf(c->cid, sizeof c->cid, "%s", (const char *)v->val);
        sfo_free(&s);
        if (strlen(c->cid) != 36) { fail(c, "CONTENT_ID in param.sfo must be 36 characters", NULL); goto out; }
    }
    compute_keys(c->cid, c->pass, 1, c->ekpfs);
    {
        u8 seed[16] = {0}, k[32];
        pfs_crypto_key(c->ekpfs, seed, 2, k);
        hmac_init(&c->sign, k, 32);
        pfs_crypto_key(c->ekpfs, seed, 1, k);
        aes_key(&c->tk, k); aes_key(&c->dk, k + 16);
    }
    if (inner_build(c)) goto out;
    {
        struct statvfs vf;   /* PS Play's statvfs is a stub (ENOSYS): the app checks the space itself */
        char dir[1100]; snprintf(dir, sizeof dir, "%s", o->out_pkg);
        char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
        const u64 need = 2 * (c->in_blocks * BS) + (64ull << 20);
        if (!statvfs(dir, &vf) && (u64)vf.f_bavail * (vf.f_frsize ? vf.f_frsize : vf.f_bsize) < need) {   /* b101: f_frsize can be 0 */
            char m[160];
            snprintf(m, sizeof m, "not enough free space (%llu MB needed)", (unsigned long long)(need >> 20));
            fail(c, "%s", m); goto out;
        }
    }
    if ((rc = stage_image(c)) != 0) goto out;
    rc = -1;
    if (outer_layout(c) || outer_meta(c)) goto out;
    const u64 pfs_size = c->out_blocks * BS;
    /* entries (PkgBuilder.BuildPkg) */
    {
        sfo_t s;
        if (sfo_parse(&s, sfo, sfo_len)) { fail(c, "param.sfo is not valid", NULL); goto out; }
        char info[256];
        time_t tt = (time_t)c->t; struct tm tmv; gmtime_r(&tt, &tmv);
        snprintf(info, sizeof info, "c_date=%04d%02d%02d,img0_l0_size=%llu,img0_l1_size=0,img0_sc_ksize=512,img0_pc_ksize=832",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, (unsigned long long)((0x80000 + pfs_size + 0xFFFFF) / (1024 * 1024)));
        if (sfo_set_str(&s, "PUBTOOLINFO", info, 0x200) || sfo_set_int(&s, "PUBTOOLVER", 0x02890000)) { sfo_free(&s); fail(c, "out of memory", NULL); goto out; }
        sfo2 = sfo_serialize(&s, &sfo_len);
        sfo_free(&s);
        if (!sfo2) { fail(c, "out of memory", NULL); goto out; }
    }
    E[E_KEYS] = (entry_t){0x10, "", NULL, 2048, 0x60000000u, 0, 0, 0, 0};
    E[E_IMGKEY] = (entry_t){0x20, "", NULL, 256, 0xE0000000u, 3u << 12, 0, 0, 0};
    E[E_GDIG] = (entry_t){0x80, "", NULL, 0x180, 0x60000000u, 0, 0, 0, 0};
    E[E_METAS] = (entry_t){0x100, "", NULL, 0, 0x60000000u, 0, 0, 0, 0};
    E[E_DIGESTS] = (entry_t){0x1, "", NULL, 0, 0x40000000u, 0, 0, 0, 0};
    E[E_NAMES] = (entry_t){0x200, "", NULL, 0, 0x40000000u, 0, 0, 0, 0};
    E[E_CHUNKDAT] = (entry_t){0x1001, "playgo-chunk.dat", NULL, 416, 0, 0, 0, 0, 0};
    E[E_CHUNKSHA] = (entry_t){0x1002, "playgo-chunk.sha", NULL, 0, 0, 0, 0, 0, 0};
    E[E_CHUNKXML] = (entry_t){0x1003, "playgo-manifest.xml", NULL, (u32)(sizeof MANIFEST - 1), 0, 0, 0, 0, 0};
    E[E_LIC] = (entry_t){0x400, "", NULL, 0x400, 0x80000000u, 3u << 12, 0, 0, 0};
    E[E_LICINFO] = (entry_t){0x401, "", NULL, 0x200, 0x80000000u, 2u << 12, 0, 0, 0};
    E[E_SFO] = (entry_t){0x1000, "param.sfo", NULL, sfo_len, 0, 0, 0, 0, 0};
    E[E_PSRES] = (entry_t){0x409, "", NULL, 0x2000, 0, 0, 0, 0, 0};
    ne = E_FIRSTFILE;
    for (int i = 0; i < c->sce_sys->nsf && ne < 60; ++i) {   /* sce_sys files that are package entries */
        pnode *f = c->sce_sys->sf[i];
        if (!f->entry_id || entry_generated(f->entry_id)) continue;
        if (f->size > 64u << 20) { fail(c, "sce_sys file too large: %s", f->name); goto out; }
        E[ne] = (entry_t){f->entry_id, "", NULL, (u32)f->size, 0, 0, 0, 0, 0};
        snprintf(E[ne].name, sizeof E[ne].name, "%s", f->name);
        u32 l = 0;
        if (f->mem) { E[ne].data = malloc(f->size + 1); if (E[ne].data) memcpy(E[ne].data, f->mem, f->size); }
        else E[ne].data = f->size ? slurp(f->src, &l, 64u << 20) : calloc(1, 1);
        if (!E[ne].data) { fail(c, "cannot read %s", f->path); goto out; }
        ++ne;
    }
    E[E_METAS].len = E[E_DIGESTS].len = 32u * (u32)ne;
    {   /* name table: entries sorted by name, nulls first; "" at offset 0 */
        entry_t *bn[64];
        for (int i = 0; i < ne; ++i) bn[i] = &E[i];
        qsort(bn, (size_t)ne, sizeof *bn, ent_cmp_name);
        u32 nlen = 1;
        for (int i = 0; i < ne; ++i) if (bn[i]->name[0]) { bn[i]->noff = nlen; nlen += (u32)strlen(bn[i]->name) + 1; }
        E[E_NAMES].len = nlen;
        E[E_NAMES].data = calloc(1, nlen);
        if (!E[E_NAMES].data) { fail(c, "out of memory", NULL); goto out; }
        for (int i = 0; i < ne; ++i) if (bn[i]->name[0]) memcpy(E[E_NAMES].data + bn[i]->noff, bn[i]->name, strlen(bn[i]->name));
    }
    /* offsets (2nd pass); the ChunkSha size is estimated from the entries placed so far, as PkgBuilder does.
       b98: the estimate adds the table after the 512 KB rounding and counts the metas only up to the table, so with a
       big image (a 4 GB PS2 ISO: a 256 KB table) the real body crossed one more 512 KB boundary and the table needed
       more than its room ("PlayGo hash table too small"). The layout is now done again with a larger room until the
       table fits (one or two passes). */
    u64 off = 0x2000, body_size = 0, pfs_off = 0, chunk_min = 0;
    for (int pass = 0; ; ++pass) {
        off = 0x2000;
        for (int i = 0; i < ne; ++i) {
            entry_t *e = &E[i];
            e->off = (u32)off; e->size = e->len;
            if (i == E_CHUNKSHA) {
                u64 sum = 0;
                for (int k = 0; k < ne; ++k) sum += align_up(k == E_METAS ? 32u * (u32)(i + 1) : k == E_CHUNKSHA ? 0 : E[k].len, 16);
                u64 est = align_up(0x2000 + sum, 0x80000) + pfs_size;
                est += ((est + 16) / 0x10000) * 4;
                e->size = (u32)((est / 0x10000) * 4);
                if (e->size < chunk_min) e->size = (u32)chunk_min;
                c->chunk_sha_est = e->size;
            }
            off = align_up(off + e->size, 16);
        }
        body_size = align_up(off, 0x80000) - 0x2000;
        pfs_off = 0x2000 + body_size;
        c->chunk_sha_len = 4 * ((pfs_off + pfs_size) / 0x10000);
        if (c->chunk_sha_len <= c->chunk_sha_est) break;
        if (pass >= 6) { fail(c, "PlayGo hash table too small", NULL); goto out; }
        chunk_min = c->chunk_sha_len + 0x100;   /* a little more: the next pass may cross one more boundary */
    }
    E[E_CHUNKSHA].size = E[E_CHUNKSHA].len = (u32)c->chunk_sha_len;
    c->chunk_sha = calloc(1, (size_t)c->chunk_sha_len + 4);
    for (int i = 0; i < E_FIRSTFILE; ++i) if (!E[i].data && !(E[i].data = calloc(1, E[i].len + 16))) { fail(c, "out of memory", NULL); goto out; }
    if (!c->chunk_sha) { fail(c, "out of memory", NULL); goto out; }
    memcpy(E[E_SFO].data, sfo2, sfo_len);
    memcpy(E[E_CHUNKXML].data, MANIFEST, sizeof MANIFEST - 1);
    {   /* ENTRY_KEYS, IMAGE_KEY, license.dat, license.info */
        u8 *k = E[E_KEYS].data, c48[48] = {0};
        memcpy(c48, c->cid, 36);
        sha256(c48, 48, k);
        for (u32 i = 0; i < 7; ++i) {
            u8 pk[32], d[32];
            compute_keys(c->cid, c->pass, i, pk);
            sha256(pk, 32, d);
            for (int j = 0; j < 32; ++j) d[j] ^= pk[j];
            memcpy(k + 32 + 32 * i, d, 32);
            rsa_encrypt_key(PK_PKG_PUBLIC_KEYS + 256 * i, i ? pk : (const u8 *)c->pass, k + 256 + 256 * i);
        }
        rsa_encrypt_key(PK_FAKE_N, c->ekpfs, E[E_IMGKEY].data);
        if (license_dat(E[E_LIC].data, c->cid)) { fail(c, "license signature check failed", NULL); goto out; }
        u8 *li = E[E_LICINFO].data;
        memcpy(li, c->cid, 36); wbe32(li + 0x44, 0x1A); wbe32(li + 0x4C, 1);
    }
    /* write: outer PFS, then body + header */
    c->fd = open(c->part, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (c->fd < 0) { fail(c, "cannot create %s", c->part); goto out; }
    if (ftruncate(c->fd, (off_t)(pfs_off + pfs_size))) { fail(c, "not enough free space for %s", c->part); goto out; }
    if ((rc = stage_package_pfs(c, pfs_off)) != 0) goto out;
    rc = -1;
    if (stage_body(c, E, ne, sfo2, sfo_len, body_size, pfs_off, pfs_size)) goto out;
    if (fsync(c->fd) || close(c->fd)) { c->fd = -1; fail(c, "write error (disk full?)", NULL); goto out; }
    c->fd = -1;
    if (rename(c->part, o->out_pkg)) { fail(c, "cannot rename to %s", o->out_pkg); goto out; }
    if (res) {
        res->raw_bytes = c->raw_bytes; res->image_bytes = c->in_blocks * BS; res->stored_bytes = c->stored;
        res->pkg_bytes = pfs_off + pfs_size; snprintf(res->content_id, sizeof res->content_id, "%s", c->cid);
    }
    rc = 0;
out:
    if (c->fd >= 0) close(c->fd);
    if (rc) unlink(c->part);
    unlink(c->img_path);
    if (rc == 1) snprintf(err, cap, "cancelled");
    for (int i = 0; i < 64; ++i) free(E[i].data);
    free(sfo); free(sfo2);
    ctx_free(c);
    return rc;
}

/* ================================================================== self-test */
int pp_pkg_selftest(char *err, size_t cap)
{
    static const u8 abc_hash[32] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
                                    0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    static const u8 fips_key[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
    static const u8 fips_pt[16] = {0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d, 0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34};
    static const u8 fips_ct[16] = {0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb, 0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32};
    u8 h[32], b[16];
    sha256("abc", 3, h);
    if (memcmp(h, abc_hash, 32)) { snprintf(err, cap, "SHA-256 self-test failed"); return -1; }
    aes_t a;
    aes_key(&a, fips_key);
    memcpy(b, fips_pt, 16); aes_enc_sw(&a, b);
    if (memcmp(b, fips_ct, 16)) { snprintf(err, cap, "AES self-test failed"); return -1; }
    memcpy(b, fips_pt, 16); aes_enc(&a, b);
    if (memcmp(b, fips_ct, 16)) { snprintf(err, cap, "AES-NI self-test failed"); return -1; }
    /* SHA-NI vs portable over many lengths; XTS-NI vs portable */
    u8 *buf = malloc(8192), *x1 = malloc(4096), *x2 = malloc(4096);
    if (!buf || !x1 || !x2) { free(buf); free(x1); free(x2); snprintf(err, cap, "out of memory"); return -1; }
    for (int i = 0; i < 8192; ++i) buf[i] = (u8)(i * 131 + 7);
    int bad = 0;
    for (size_t n = 0; n < 8192 && !bad; n += 61) {
        u32 s1[8] = {1, 2, 3, 4, 5, 6, 7, 8}, s2[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        sha_sw(s1, buf, n / 64);
        sha_blocks(s2, buf, n / 64);
        bad = memcmp(s1, s2, sizeof s1) != 0;
    }
    aes_t t2;
    aes_key(&t2, fips_ct);
    memcpy(x1, buf, 4096); memcpy(x2, buf, 4096);
    xts_sw(&a, &t2, 0x123456789ull, x1, 4096);
    xts_enc(&a, &t2, 0x123456789ull, x2, 4096);
    bad |= memcmp(x1, x2, 4096) != 0;
    free(buf); free(x1); free(x2);
    if (bad) { snprintf(err, cap, "SHA-NI/AES-NI disagree with the portable code"); return -1; }
    return 0;
}
