/* pp_fpkg.c - PS Play v1.005: see pp_fpkg.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "psplay/zlib/zlib.h"
#include "pp_fpkg.h"

/* ---------- SHA-256 / HMAC-SHA256 ---------- */
typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; } sha256_t;
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(sha256_t *s, const unsigned char *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i)
    {
        const uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; ++i)
    {
        const uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        const uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha_init(sha256_t *s)
{
    static const uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(s->h, iv, sizeof iv); s->len = 0; s->n = 0;
}
static void sha_update(sha256_t *s, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    s->len += len;
    while (len)
    {
        const size_t k = 64 - s->n < len ? 64 - s->n : len;
        memcpy(s->buf + s->n, p, k); s->n += k; p += k; len -= k;
        if (s->n == 64) { sha_block(s, s->buf); s->n = 0; }
    }
}
static void sha_final(sha256_t *s, unsigned char out[32])
{
    const uint64_t bits = s->len * 8;
    unsigned char pad = 0x80, z = 0, lb[8];
    sha_update(s, &pad, 1);
    while (s->n != 56) sha_update(s, &z, 1);
    for (int i = 0; i < 8; ++i) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha_update(s, lb, 8);
    for (int i = 0; i < 8; ++i) { out[4 * i] = (unsigned char)(s->h[i] >> 24); out[4 * i + 1] = (unsigned char)(s->h[i] >> 16); out[4 * i + 2] = (unsigned char)(s->h[i] >> 8); out[4 * i + 3] = (unsigned char)s->h[i]; }
}
static void sha256(const void *d, size_t n, unsigned char out[32]) { sha256_t s; sha_init(&s); sha_update(&s, d, n); sha_final(&s, out); }
static void hmac_sha256(const unsigned char *key, size_t kl, const void *msg, size_t ml, unsigned char out[32])
{
    unsigned char k[64] = {0}, ipad[64], opad[64], inner[32];
    if (kl > 64) sha256(key, kl, k); else memcpy(k, key, kl);
    for (int i = 0; i < 64; ++i) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    sha256_t s; sha_init(&s); sha_update(&s, ipad, 64); sha_update(&s, msg, ml); sha_final(&s, inner);
    sha_init(&s); sha_update(&s, opad, 64); sha_update(&s, inner, 32); sha_final(&s, out);
}

/* ---------- AES-128 (tables generated at first use) + XTS ---------- */
static unsigned char SB[256], ISB[256];
static int sb_ready;
static unsigned char xt(unsigned char x) { return (unsigned char)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }
static unsigned char gmul(unsigned char a, unsigned char b) { unsigned char r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
static void sbox_init(void)
{
    if (sb_ready) return;
    for (int i = 0; i < 256; ++i)
    {
        unsigned char inv = 0;
        if (i) for (int j = 1; j < 256; ++j) if (gmul((unsigned char)i, (unsigned char)j) == 1) { inv = (unsigned char)j; break; }
        unsigned char s = inv, x = inv;
        for (int r = 0; r < 4; ++r) { x = (unsigned char)((x << 1) | (x >> 7)); s ^= x; }
        s ^= 0x63;
        SB[i] = s; ISB[s] = (unsigned char)i;
    }
    sb_ready = 1;
}
typedef struct { unsigned char rk[176]; } aes128_t;
static void aes_key(aes128_t *a, const unsigned char key[16])
{
    sbox_init();
    memcpy(a->rk, key, 16);
    unsigned char rcon = 1;
    for (int i = 16; i < 176; i += 4)
    {
        unsigned char t[4] = {a->rk[i - 4], a->rk[i - 3], a->rk[i - 2], a->rk[i - 1]};
        if (i % 16 == 0) { const unsigned char u = t[0]; t[0] = SB[t[1]] ^ rcon; t[1] = SB[t[2]]; t[2] = SB[t[3]]; t[3] = SB[u]; rcon = xt(rcon); }
        for (int k = 0; k < 4; ++k) a->rk[i + k] = a->rk[i - 16 + k] ^ t[k];
    }
}
static void aes_enc(const aes128_t *a, unsigned char b[16])
{
    for (int i = 0; i < 16; ++i) b[i] ^= a->rk[i];
    for (int r = 1; r <= 10; ++r)
    {
        unsigned char t[16];
        for (int i = 0; i < 16; ++i) t[i] = SB[b[(i + 4 * (i % 4)) % 16]];   /* SubBytes + ShiftRows */
        if (r < 10)
            for (int c = 0; c < 4; ++c)
            {
                unsigned char *s = t + 4 * c; const unsigned char a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
                s[0] = (unsigned char)(xt(a0) ^ xt(a1) ^ a1 ^ a2 ^ a3); s[1] = (unsigned char)(a0 ^ xt(a1) ^ xt(a2) ^ a2 ^ a3);
                s[2] = (unsigned char)(a0 ^ a1 ^ xt(a2) ^ xt(a3) ^ a3); s[3] = (unsigned char)(xt(a0) ^ a0 ^ a1 ^ a2 ^ xt(a3));
            }
        for (int i = 0; i < 16; ++i) b[i] = t[i] ^ a->rk[16 * r + i];
    }
}
static void aes_dec(const aes128_t *a, unsigned char b[16])
{
    for (int i = 0; i < 16; ++i) b[i] ^= a->rk[160 + i];
    for (int r = 9; r >= 0; --r)
    {
        unsigned char t[16];
        for (int i = 0; i < 16; ++i) t[(i + 4 * (i % 4)) % 16] = ISB[b[i]];   /* InvShiftRows + InvSubBytes */
        for (int i = 0; i < 16; ++i) t[i] ^= a->rk[16 * r + i];
        if (r > 0)
            for (int c = 0; c < 4; ++c)
            {
                unsigned char *s = t + 4 * c; const unsigned char a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
                s[0] = (unsigned char)(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
                s[1] = (unsigned char)(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
                s[2] = (unsigned char)(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
                s[3] = (unsigned char)(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
            }
        memcpy(b, t, 16);
    }
}
static void xts_dec_sector(const aes128_t *data, const aes128_t *tweak, uint64_t sector, unsigned char *p, size_t len)
{
    unsigned char T[16] = {0};
    for (int i = 0; i < 8; ++i) T[i] = (unsigned char)(sector >> (8 * i));
    aes_enc(tweak, T);
    for (size_t o = 0; o + 16 <= len; o += 16)
    {
        for (int i = 0; i < 16; ++i) p[o + i] ^= T[i];
        aes_dec(data, p + o);
        for (int i = 0; i < 16; ++i) p[o + i] ^= T[i];
        unsigned char carry = 0;
        for (int i = 0; i < 16; ++i) { const unsigned char nc = (unsigned char)(T[i] >> 7); T[i] = (unsigned char)((T[i] << 1) | carry); carry = nc; }
        if (carry) T[0] ^= 0x87;
    }
}

/* ---------- the package ---------- */
static uint64_t be64(const unsigned char *p) { uint64_t v = 0; for (int i = 0; i < 8; ++i) v = v << 8 | p[i]; return v; }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const unsigned char *p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }
int pp_fpkg_is_pkg(const char *path)
{
    unsigned char h[0x420];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const int ok = fread(h, 1, sizeof h, f) == sizeof h && h[0] == 0x7F && h[1] == 'C' && h[2] == 'N' && h[3] == 'T' && be64(h + 0x410) && be64(h + 0x418);
    fclose(f);
    return ok;
}
typedef struct { FILE *f; uint64_t pfs_off; uint32_t bs; int enc; aes128_t dk, tk; unsigned char sec[0x1000]; uint64_t sec_no; } pfsr_t;
static int pfs_read(pfsr_t *r, uint64_t pos, unsigned char *out, size_t len)
{   /* any range of the PFS image, decrypted sector by sector (one sector cached) */
    while (len)
    {
        const uint64_t s = pos / 0x1000;
        if (s != r->sec_no)
        {
            if (fseeko(r->f, (off_t)(r->pfs_off + s * 0x1000), SEEK_SET) || fread(r->sec, 1, 0x1000, r->f) != 0x1000) return -1;
            if (r->enc && s >= r->bs / 0x1000) xts_dec_sector(&r->dk, &r->tk, s, r->sec, 0x1000);
            r->sec_no = s;
        }
        const size_t o = (size_t)(pos % 0x1000), k = 0x1000 - o < len ? 0x1000 - o : len;
        memcpy(out, r->sec + o, k); out += k; pos += k; len -= k;
    }
    return 0;
}
int pp_fpkg_inner_image(const char *pkg, const char *out_path, const char *passcode,
                        void (*progress)(void *, uint64_t, uint64_t), void *ctx, volatile int *cancel, char *err, size_t cap)
{
    pfsr_t r; memset(&r, 0, sizeof r); r.sec_no = ~0ull;
    unsigned char h[0x420], sb[0x400], k[32], ekpfs[32];
    FILE *out = NULL; unsigned char *ib = NULL, *cb = NULL, *ub = NULL; uint64_t *offs = NULL;
    int rc = -1;
    r.f = fopen(pkg, "rb");
    if (!r.f) { snprintf(err, cap, "cannot open %s", pkg); return -1; }
    if (fread(h, 1, sizeof h, r.f) != sizeof h || h[0] != 0x7F || h[1] != 'C' || h[2] != 'N' || h[3] != 'T') { snprintf(err, cap, "not a PS4 package"); goto done; }
    r.pfs_off = be64(h + 0x410);
    if (!r.pfs_off || !be64(h + 0x418)) { snprintf(err, cap, "the package has no PFS image"); goto done; }
    {   /* EKPFS from the passcode */
        const char *pc = passcode && strlen(passcode) == 32 ? passcode : "00000000000000000000000000000000";
        unsigned char idx[4] = {0, 0, 0, 1}, cid[48] = {0}, buf[96];
        memcpy(cid, h + 0x40, 36);
        sha256(idx, 4, buf); sha256(cid, 48, buf + 32); memcpy(buf + 64, pc, 32);
        sha256(buf, 96, ekpfs);
    }
    if (fseeko(r.f, (off_t)r.pfs_off, SEEK_SET) || fread(sb, 1, sizeof sb, r.f) != sizeof sb || le64(sb + 8) != 20130315)
    { snprintf(err, cap, "no PFS image at 0x%llx", (unsigned long long)r.pfs_off); goto done; }
    const unsigned mode = sb[0x1C] | (unsigned)sb[0x1D] << 8;
    r.bs = le32(sb + 0x20);
    r.enc = (mode & 0x4) != 0;
    if (r.bs < 0x1000 || r.bs % 0x1000) { snprintf(err, cap, "unexpected PFS block size 0x%x", r.bs); goto done; }
    if (r.enc)
    {
        unsigned char m[20] = {1, 0, 0, 0};
        memcpy(m + 4, sb + 0x370, 16);
        hmac_sha256(ekpfs, 32, m, 20, k);
        aes_key(&r.tk, k);
        aes_key(&r.dk, k + 16);
    }
    {   /* the inode table (block 1): the one regular, non-internal file is pfs_image.dat */
        const int signed_ = mode & 0x1, wide = (mode & 0x2) != 0;
        const size_t isz = signed_ ? (wide ? 0x310 : 0x2C8) : (wide ? 0xC8 : 0xA8);
        const uint64_t ninode = le64(sb + 0x30);
        ib = malloc(r.bs);
        if (!ib || pfs_read(&r, r.bs, ib, r.bs)) { snprintf(err, cap, "cannot read the inode table"); goto done; }
        const unsigned m0 = ib[0] | (unsigned)ib[1] << 8;
        if ((m0 & 0xF000) != 0x4000) { snprintf(err, cap, "wrong key: the inode table does not decrypt (passcode?)"); goto done; }
        long best = -1; uint64_t best_size = 0;
        for (uint64_t i = 0; i < ninode && (i + 1) * isz <= r.bs; ++i)
        {
            const unsigned char *n = ib + i * isz;
            const unsigned im = n[0] | (unsigned)n[1] << 8; const uint32_t fl = le32(n + 4); const uint64_t sz = le64(n + 8);
            if ((im & 0xF000) == 0x8000 && !(fl & 0x20000) && sz > best_size) { best = (long)i; best_size = sz; }
        }
        if (best < 0) { snprintf(err, cap, "no file in the package's PFS"); goto done; }
        const unsigned char *n = ib + (size_t)best * isz;
        const uint32_t fl = le32(n + 4);
        const uint64_t stored = le64(n + 8), raw = le64(n + 16);
        const uint64_t db0 = signed_ ? (wide ? le64(n + 0x64 + 32) : le32(n + 0x64 + 32)) : (wide ? le64(n + 0x64) : le32(n + 0x64));
        const uint64_t base = db0 * r.bs;
        out = fopen(out_path, "wb");
        if (!out) { snprintf(err, cap, "cannot create %s", out_path); goto done; }
        if (!(fl & 0x1))
        {   /* stored as is: copy */
            cb = malloc(1 << 20);
            if (!cb) { snprintf(err, cap, "out of memory"); goto done; }
            for (uint64_t p = 0; p < stored;)
            {
                if (cancel && *cancel) { snprintf(err, cap, "cancelled"); goto done; }
                const size_t want = stored - p > (1u << 20) ? (1u << 20) : (size_t)(stored - p);
                if (pfs_read(&r, base + p, cb, want) || fwrite(cb, 1, want, out) != want) { snprintf(err, cap, "read/write failed"); goto done; }
                p += want;
                if (progress) progress(ctx, p, stored);
            }
        }
        else
        {   /* PFSC: header, block offsets, zlib blocks (a block that does not shrink is stored raw) */
            unsigned char ph[48];
            if (pfs_read(&r, base, ph, sizeof ph) || le32(ph) != 0x43534650) { snprintf(err, cap, "the compressed file has no PFSC header"); goto done; }
            const uint64_t lbs = le64(ph + 16), boff = le64(ph + 24);
            if (!lbs || lbs > (16u << 20)) { snprintf(err, cap, "bad PFSC block size"); goto done; }
            const uint64_t nb = (raw + lbs - 1) / lbs;
            offs = malloc((size_t)(nb + 1) * 8);
            cb = malloc((size_t)lbs + 64); ub = malloc((size_t)lbs);
            if (!offs || !cb || !ub) { snprintf(err, cap, "out of memory"); goto done; }
            unsigned char *ob = (unsigned char *)offs;
            if (pfs_read(&r, base + boff, ob, (size_t)(nb + 1) * 8)) { snprintf(err, cap, "cannot read the PFSC offsets"); goto done; }
            for (uint64_t i = 0; i <= nb; ++i) offs[i] = le64(ob + 8 * i);
            uint64_t written = 0;
            for (uint64_t i = 0; i < nb; ++i)
            {
                if (cancel && *cancel) { snprintf(err, cap, "cancelled"); goto done; }
                const uint64_t cl = offs[i + 1] - offs[i];
                if (offs[i + 1] < offs[i] || cl > lbs || offs[i + 1] > stored) { snprintf(err, cap, "bad PFSC block %llu", (unsigned long long)i); goto done; }
                const size_t want = raw - written < lbs ? (size_t)(raw - written) : (size_t)lbs;
                if (pfs_read(&r, base + offs[i], cb, (size_t)cl)) { snprintf(err, cap, "read failed"); goto done; }
                const unsigned char *src = cb;
                if (cl < lbs)
                {
                    uLongf ul = (uLongf)lbs;
                    if (uncompress(ub, &ul, cb, (uLong)cl) != Z_OK) { snprintf(err, cap, "zlib failed at block %llu", (unsigned long long)i); goto done; }
                    src = ub;
                }
                if (fwrite(src, 1, want, out) != want) { snprintf(err, cap, "write failed"); goto done; }
                written += want;
                if (progress) progress(ctx, written, raw);
            }
        }
    }
    rc = 0;
done:
    free(ib); free(cb); free(ub); free(offs);
    if (out && fclose(out)) { rc = -1; snprintf(err, cap, "write failed"); }
    if (rc && out_path) unlink(out_path);
    fclose(r.f);
    return rc;
}
