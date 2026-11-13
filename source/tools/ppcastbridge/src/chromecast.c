// chromecast.c (b51) - a Google Cast (Chromecast) receiver for PS Play, inside ppcast.elf (GPL-3.0, separate from the
// eboot). Chrome's "Cast tab / desktop" and Cast-enabled Android apps mirror to PS Play: the H.264 is forwarded raw to
// 127.0.0.1:2155 (PS Play reads it like AirPlay's), and the state to :2157.
//
// The pieces: mDNS advertises _googlecast._tcp; a TLS 1.2 server answers the CastV2 channel (4-byte length + CastMessage
// protobuf); the namespaces connection / heartbeat / deviceauth / receiver are handled; on the mirroring app LAUNCH we
// negotiate a Cast Streaming OFFER/ANSWER and depacketize the RTP into Annex-B H.264.
//
// DEVICE AUTH: a Cast sender authenticates the receiver - it wants a signature over our TLS certificate made by a
// "client auth certificate" that CHAINS TO GOOGLE'S CAST ROOT (only real manufacturers have one). This receiver does NOT
// ship such a certificate. It LOADS one the operator supplies in /data/ps_play/cast/ :
//     tls.crt / tls.key        - the TLS server certificate and key (any self-signed pair; generated here if absent)
//     auth.crt                 - the client-auth certificate (+ any intermediates appended, PEM), shipped by the operator
//     auth.key                 - its private key, for signing the challenge
// Without auth.crt / auth.key the receiver still advertises and completes TLS, but a real sender rejects the auth step.
// What the operator puts there, and their right to use it, is the operator's responsibility - this file sources nothing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/rand.h>
#include <errno.h>
#include <openssl/rsa.h>
// portable 2048-bit RSA key (EVP_RSA_gen is not exported by the PS5 libcrypto)
static EVP_PKEY *gen_rsa2048(void) {
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, NULL);
    EVP_PKEY *k = NULL;
    if (c && EVP_PKEY_keygen_init(c) == 1 && EVP_PKEY_CTX_set_rsa_keygen_bits(c, 2048) == 1) EVP_PKEY_keygen(c, &k);
    if (c) EVP_PKEY_CTX_free(c);
    return k;
}

#define CAST_TLS_PORT 8009
#define PP_CC_VIDEO 2155   /* raw Annex-B H.264 to PS Play */
#define PP_CC_STATE 2157   /* CONNECTED <name> / CODEC <c> / BYE */
#define CAST_DIR "/data/ps_play/cast"

static void clog(const char *fmt, ...) { va_list a; va_start(a, fmt); vfprintf(stderr, fmt, a); va_end(a); fputc('\n', stderr); }

// ---------------------------------------------------------------- protobuf (just what CastV2 needs: varint, len fields)
typedef struct { uint8_t *p; size_t n, cap; } buf_t;
static void bput(buf_t *b, const void *d, size_t n) {
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 64; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, d, n); b->n += n;
}
static void bvarint(buf_t *b, uint64_t v) { uint8_t t; do { t = v & 0x7f; v >>= 7; if (v) t |= 0x80; bput(b, &t, 1); } while (v); }
static void btag(buf_t *b, int field, int wire) { bvarint(b, ((uint64_t)field << 3) | wire); }
static void pb_varint(buf_t *b, int field, uint64_t v) { btag(b, field, 0); bvarint(b, v); }
static void pb_bytes(buf_t *b, int field, const void *d, size_t n) { btag(b, field, 2); bvarint(b, n); bput(b, d, n); }
static void pb_str(buf_t *b, int field, const char *s) { pb_bytes(b, field, s, strlen(s)); }
// decode: returns 0 at the end; sets *field,*wire and the value (varint in *vi, or bytes at *bp/*bl)
typedef struct { const uint8_t *p, *end; } rd_t;
static int pb_read(rd_t *r, int *field, int *wire, uint64_t *vi, const uint8_t **bp, size_t *bl) {
    if (r->p >= r->end) return 0;
    uint64_t key = 0; int sh = 0;
    while (r->p < r->end) { uint8_t c = *r->p++; key |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; }
    *field = key >> 3; *wire = key & 7;
    if (*wire == 0) { uint64_t v = 0; sh = 0; while (r->p < r->end) { uint8_t c = *r->p++; v |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; } *vi = v; }
    else if (*wire == 2) { uint64_t len = 0; sh = 0; while (r->p < r->end) { uint8_t c = *r->p++; len |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; } *bp = r->p; *bl = len; r->p += len; }
    else if (*wire == 5) { r->p += 4; } else if (*wire == 1) { r->p += 8; }
    return 1;
}

// a CastMessage: protocol_version=0, source, destination, namespace, payload_type, payload_utf8 | payload_binary
static void cast_encode(buf_t *b, const char *src, const char *dst, const char *ns, int binary, const void *pl, size_t pl_len) {
    pb_varint(b, 1, 0);           // protocol_version = CASTV2_1_0
    pb_str(b, 2, src);
    pb_str(b, 3, dst);
    pb_str(b, 4, ns);
    pb_varint(b, 5, binary ? 1 : 0);
    if (binary) pb_bytes(b, 7, pl, pl_len); else pb_bytes(b, 6, pl, pl_len);
}
typedef struct { char src[64], dst[64], ns[128]; int binary; const uint8_t *pl; size_t pl_len; } cast_msg_t;
static int cast_decode(const uint8_t *p, size_t n, cast_msg_t *m) {
    memset(m, 0, sizeof *m);
    rd_t r = {p, p + n}; int f, w; uint64_t vi; const uint8_t *bp; size_t bl;
    while (pb_read(&r, &f, &w, &vi, &bp, &bl)) {
        if (w == 2) {
            if (f == 2 && bl < sizeof m->src) { memcpy(m->src, bp, bl); m->src[bl] = 0; }
            else if (f == 3 && bl < sizeof m->dst) { memcpy(m->dst, bp, bl); m->dst[bl] = 0; }
            else if (f == 4 && bl < sizeof m->ns) { memcpy(m->ns, bp, bl); m->ns[bl] = 0; }
            else if (f == 6) { m->pl = bp; m->pl_len = bl; }
            else if (f == 7) { m->pl = bp; m->pl_len = bl; m->binary = 1; }
        } else if (w == 0 && f == 5) m->binary = (int)vi;
    }
    return 1;
}

// ---------------------------------------------------------------- device auth (the Shanocast approach)
// The sender sends DeviceAuthMessage{ challenge }. We answer DeviceAuthMessage{ response } where:
//   signature = sign_RSA_PKCS1(auth_key, HASH(tls_peer_cert_der))     HASH = SHA1 (hash_algorithm 0) or SHA256 (1)
//   client_auth_certificate = auth.crt (DER of the leaf), intermediate_certificate[] = the rest of auth.crt's chain
// A sender with enforce_nonce_checking=false verifies the signature under auth.crt's key and that auth.crt chains to
// Google's cast root. Our TLS cert can be self-signed - only the auth chain must be Google-rooted.
static EVP_PKEY *g_auth_key = NULL;       // auth.key
static STACK_OF(X509) *g_auth_chain = NULL;   // auth.crt: leaf first, then intermediates
static int g_auth_loaded = 0;

static STACK_OF(X509) *load_cert_chain(const char *path, EVP_PKEY **key_out, const char *key_path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    STACK_OF(X509) *st = sk_X509_new_null();
    X509 *c;
    while ((c = PEM_read_X509(f, NULL, NULL, NULL)) != NULL) sk_X509_push(st, c);
    fclose(f);
    if (sk_X509_num(st) <= 0) { sk_X509_pop_free(st, X509_free); return NULL; }
    if (key_out && key_path) { FILE *k = fopen(key_path, "r"); if (k) { *key_out = PEM_read_PrivateKey(k, NULL, NULL, NULL); fclose(k); } }
    return st;
}
static void auth_load(void) {
    if (g_auth_loaded) return;
    g_auth_loaded = 1;
    g_auth_chain = load_cert_chain(CAST_DIR "/auth.crt", &g_auth_key, CAST_DIR "/auth.key");
    if (g_auth_chain && g_auth_key) clog("cast: device-auth certificate loaded (%d cert(s) in the chain)", sk_X509_num(g_auth_chain));
    else clog("cast: no device-auth certificate in %s - senders that enforce auth will refuse (put auth.crt / auth.key there)", CAST_DIR);
}
// DER of an X509
static int cert_der(X509 *c, uint8_t **out) { *out = NULL; return i2d_X509(c, out); }
// build the AuthResponse payload for a peer-cert DER and a chosen hash
static int build_auth_response(const uint8_t *peer_der, int peer_len, int sha256, buf_t *out) {
    if (!g_auth_key || !g_auth_chain || sk_X509_num(g_auth_chain) < 1) return 0;
    const EVP_MD *md = sha256 ? EVP_sha256() : EVP_sha1();
    uint8_t sig[1024]; size_t sig_len = sizeof sig;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    int ok = EVP_DigestSignInit(ctx, NULL, md, NULL, g_auth_key) == 1 &&
             EVP_DigestSign(ctx, sig, &sig_len, peer_der, peer_len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) { clog("cast: signing failed"); return 0; }
    // AuthResponse: signature(1), client_auth_certificate(2 = leaf DER), intermediate_certificate(3, repeated),
    //               hash_algorithm(6) = 1 for SHA256 (0 default SHA1)
    buf_t resp = {0};
    pb_bytes(&resp, 1, sig, sig_len);
    uint8_t *der; int dl;
    dl = cert_der(sk_X509_value(g_auth_chain, 0), &der); pb_bytes(&resp, 2, der, dl); OPENSSL_free(der);
    for (int i = 1; i < sk_X509_num(g_auth_chain); i++) { dl = cert_der(sk_X509_value(g_auth_chain, i), &der); pb_bytes(&resp, 3, der, dl); OPENSSL_free(der); }
    if (sha256) pb_varint(&resp, 6, 1);
    // DeviceAuthMessage{ response = 2 }
    pb_bytes(out, 2, resp.p, resp.n);
    free(resp.p);
    return 1;
}
// read the challenge's chosen hash (AuthChallenge.hash_algorithm, field 3; default SHA1)
static int challenge_wants_sha256(const uint8_t *pl, size_t n) {
    rd_t r = {pl, pl + n}; int f, w; uint64_t vi; const uint8_t *bp; size_t bl;
    while (pb_read(&r, &f, &w, &vi, &bp, &bl))
        if (f == 1 && w == 2) {   // challenge sub-message
            rd_t r2 = {bp, bp + bl}; int f2, w2; uint64_t vi2; const uint8_t *bp2; size_t bl2;
            while (pb_read(&r2, &f2, &w2, &vi2, &bp2, &bl2)) if (f2 == 3 && w2 == 0) return vi2 == 1;
        }
    return 0;
}

// ---------------------------------------------------------------- link to PS Play (listen; PS Play's ffmpeg connects)
static int g_vsrv = -1, g_vfd = -1, g_sfd = -1;
static pthread_mutex_t g_lmx = PTHREAD_MUTEX_INITIALIZER;
static int listen_lo(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0); if (s < 0) return -1;
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 1) != 0) { close(s); return -1; }
    return s;
}
static void pp_video(const uint8_t *d, int n) {
    pthread_mutex_lock(&g_lmx);
    if (g_vsrv < 0) g_vsrv = listen_lo(PP_CC_VIDEO);
    if (g_vfd < 0 && g_vsrv >= 0) { fd_set s; FD_ZERO(&s); FD_SET(g_vsrv, &s); struct timeval tv = {2, 0}; if (select(g_vsrv + 1, &s, NULL, NULL, &tv) > 0) g_vfd = accept(g_vsrv, NULL, NULL); }
    if (g_vfd >= 0 && send(g_vfd, d, n, MSG_NOSIGNAL) != n) { close(g_vfd); g_vfd = -1; }
    pthread_mutex_unlock(&g_lmx);
}
// the state line: PS Play LISTENS on 2157 (like AirPlay's 2152), so we CONNECT to it
static int dial_lo(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0); if (s < 0) return -1;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) { close(s); return -1; }
    return s;
}
static void pp_state(const char *line) {
    pthread_mutex_lock(&g_lmx);
    if (g_sfd < 0) g_sfd = dial_lo(PP_CC_STATE);
    if (g_sfd >= 0) { char b[256]; int n = snprintf(b, sizeof b, "%s\n", line); if (send(g_sfd, b, n, MSG_NOSIGNAL) != n) { close(g_sfd); g_sfd = -1; } }
    pthread_mutex_unlock(&g_lmx);
}

// ---------------------------------------------------------------- tiny JSON helpers (the receiver namespace is JSON)
static int js_str(const char *js, const char *key, char *out, int cap) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat); if (!p) return 0;
    p = strchr(p + strlen(pat), ':'); if (!p) return 0; p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0; p++;
    int i = 0; while (*p && *p != '"' && i < cap - 1) { if (*p == '\\' && p[1]) p++; out[i++] = *p++; }
    out[i] = 0; return 1;
}
static long js_int(const char *js, const char *key, long dflt) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat); if (!p) return dflt;
    p = strchr(p + strlen(pat), ':'); if (!p) return dflt;
    return strtol(p + 1, NULL, 10);
}

// ---------------------------------------------------------------- Cast Streaming: OFFER/ANSWER + RTP depacketize
// Chrome's tab/desktop mirror sends a webrtc-namespace OFFER (a JSON with a list of streams: an H.264 video stream and
// an Opus/AAC audio stream, each with an RTP ssrc, payload type and a 16-byte aes_key / aes_iv_mask). We ANSWER with the
// UDP ports we will receive on and which streams we take. Then RTP comes on those UDP ports: Cast's own packetization
// (RTP header, then frame fragments) with the payload AES-128-CTR encrypted (key = aes_key, iv = aes_iv_mask XOR frame_id).
// We decrypt, reassemble the frames in order, and write Annex-B H.264 to PS Play. (Audio is left to PS Play's mixer path
// later; video is what the TV shows.)
static uint8_t g_vkey[16], g_viv[16];
static int g_have_vkey = 0, g_vpt = 96;
static int g_vrtp_fd = -1;

static int hex16(const char *s, uint8_t *out) {   // 32 hex chars -> 16 bytes
    if (!s || strlen(s) < 32) return 0;
    for (int i = 0; i < 16; i++) { unsigned v; if (sscanf(s + i * 2, "%2x", &v) != 1) return 0; out[i] = (uint8_t)v; }
    return 1;
}
// AES-128-CTR decrypt in place: counter = iv_mask with the low 4 bytes XOR frame_id (big-endian), as Cast does
static void cast_ctr(const uint8_t *key, const uint8_t *iv_mask, uint32_t frame_id, uint8_t *data, int len) {
    uint8_t iv[16]; memcpy(iv, iv_mask, 16);
    iv[11] ^= (frame_id >> 24) & 0xff; iv[12] ^= (frame_id >> 16) & 0xff; iv[13] ^= (frame_id >> 8) & 0xff; iv[14] ^= frame_id & 0xff;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new(); int ol = 0;
    EVP_DecryptInit_ex(c, EVP_aes_128_ctr(), NULL, key, iv);
    EVP_DecryptUpdate(c, data, &ol, data, len);
    EVP_CIPHER_CTX_free(c);
}
// a reassembled frame -> Annex-B. Cast carries H.264 as length-prefixed NAL units (AVC) OR Annex-B depending on the
// sender; we detect a 4-byte start code and, if absent, treat it as 4-byte-length-prefixed and insert start codes.
static void frame_to_annexb(const uint8_t *f, int n) {
    static const uint8_t sc[4] = {0, 0, 0, 1};
    if (n >= 4 && f[0] == 0 && f[1] == 0 && ((f[2] == 0 && f[3] == 1) || f[2] == 1)) { pp_video(f, n); return; }   // already Annex-B
    int i = 0; buf_t out = {0};
    while (i + 4 <= n) {
        uint32_t l = (f[i] << 24) | (f[i + 1] << 16) | (f[i + 2] << 8) | f[i + 3]; i += 4;
        if (l == 0 || i + (int)l > n) break;
        bput(&out, sc, 4); bput(&out, f + i, l); i += l;
    }
    if (out.n) pp_video(out.p, out.n);
    free(out.p);
}

// Cast RTP (RFC 3550 header + Cast's own payload header). Payload: [u8 flags][u8 frame_id][u16 packet_id][u16 max_packet_id]
// [ (if flags&0x40: reference frame_id u8) ][ payload ]. frame_id/packet_id are relative; we track the 32-bit frame id by
// detecting wraps. Packets of one frame are gathered by (frame_id, packet_id) until packet_id == max_packet_id, then the
// frame is decrypted and emitted in order. Keeps it simple: a small ring of frames being assembled.
#define CAST_MAXPKT 512
typedef struct { uint32_t fid; int max_pkt, have; int size; uint8_t *parts[CAST_MAXPKT]; int part_len[CAST_MAXPKT]; int used; } asm_t;
#define CAST_RING 8
static asm_t g_asm[CAST_RING];
static uint32_t g_next_emit = 0; static int g_emit_init = 0;
static uint16_t g_last_fid16 = 0; static uint32_t g_fid_hi = 0;

static asm_t *asm_for(uint32_t fid) {
    for (int i = 0; i < CAST_RING; i++) if (g_asm[i].used && g_asm[i].fid == fid) return &g_asm[i];
    for (int i = 0; i < CAST_RING; i++) if (!g_asm[i].used) { memset(&g_asm[i], 0, sizeof g_asm[i]); g_asm[i].used = 1; g_asm[i].fid = fid; g_asm[i].max_pkt = -1; return &g_asm[i]; }
    // ring full: drop the oldest (lowest fid)
    int lo = 0; for (int i = 1; i < CAST_RING; i++) if (g_asm[i].fid < g_asm[lo].fid) lo = i;
    for (int k = 0; k < CAST_MAXPKT; k++) free(g_asm[lo].parts[k]);
    memset(&g_asm[lo], 0, sizeof g_asm[lo]); g_asm[lo].used = 1; g_asm[lo].fid = fid; g_asm[lo].max_pkt = -1; return &g_asm[lo];
}
static void asm_emit(asm_t *a) {
    buf_t frame = {0};
    for (int i = 0; i <= a->max_pkt; i++) if (a->parts[i]) bput(&frame, a->parts[i], a->part_len[i]);
    if (frame.n && g_have_vkey) { cast_ctr(g_vkey, g_viv, a->fid, frame.p, frame.n); frame_to_annexb(frame.p, frame.n); }
    free(frame.p);
    for (int k = 0; k < CAST_MAXPKT; k++) { free(a->parts[k]); a->parts[k] = NULL; }
    a->used = 0;
}
static void rtp_packet(const uint8_t *p, int n) {
    if (n < 12) return;
    int cc = p[0] & 0x0f; int hdr = 12 + cc * 4;
    if ((p[0] >> 6) != 2 || n < hdr + 4) return;
    int pt = p[1] & 0x7f;
    if (pt != g_vpt) return;   // audio / other: ignored here (PS Play plays the video)
    const uint8_t *cp = p + hdr; int cn = n - hdr;
    uint8_t flags = cp[0];
    uint8_t fid8 = cp[1];
    uint16_t pkt = (cp[2] << 8) | cp[3];
    uint16_t maxpkt = (cp[4] << 8) | cp[5];
    int off = 6;
    if (flags & 0x40) off += 1;   // a reference frame id byte (key frames reference themselves)
    if (off > cn) return;
    // rebuild the 32-bit frame id from the 8-bit wire id
    if (!g_emit_init) { g_last_fid16 = fid8; g_fid_hi = 0; g_emit_init = 1; g_next_emit = fid8; }
    if ((uint8_t)fid8 < (uint8_t)g_last_fid16 && (g_last_fid16 - fid8) > 128) g_fid_hi += 256;   // wrap
    g_last_fid16 = fid8;
    uint32_t fid = g_fid_hi + fid8;
    asm_t *a = asm_for(fid);
    a->max_pkt = maxpkt;
    if (pkt < CAST_MAXPKT && !a->parts[pkt]) {
        int len = cn - off;
        a->parts[pkt] = malloc(len); memcpy(a->parts[pkt], cp + off, len); a->part_len[pkt] = len; a->have++;
    }
    if (a->have == a->max_pkt + 1) asm_emit(a);   // the whole frame is here
}

// ---------------------------------------------------------------- the CastV2 TLS channel
static SSL_CTX *make_tls_ctx(void) {
    SSL_CTX *c = SSL_CTX_new(TLS_server_method());
    SSL_CTX_set_min_proto_version(c, TLS1_2_VERSION);
    mkdir(CAST_DIR, 0777);
    if (SSL_CTX_use_certificate_file(c, CAST_DIR "/tls.crt", SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(c, CAST_DIR "/tls.key", SSL_FILETYPE_PEM) != 1) {
        // make a self-signed TLS pair once (the auth chain is what a sender checks, not this)
        clog("cast: no tls.crt/tls.key - generating a self-signed pair");
        EVP_PKEY *k = gen_rsa2048();
        X509 *x = X509_new();
        X509_set_version(x, 2);
        ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
        X509_gmtime_adj(X509_get_notBefore(x), 0);
        X509_gmtime_adj(X509_get_notAfter(x), 3650L * 24 * 3600);
        X509_set_pubkey(x, k);
        X509_NAME *nm = X509_get_subject_name(x);
        X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC, (const unsigned char *)"PS5 PS Play", -1, -1, 0);
        X509_set_issuer_name(x, nm);
        X509_sign(x, k, EVP_sha256());
        FILE *f = fopen(CAST_DIR "/tls.crt", "w"); if (f) { PEM_write_X509(f, x); fclose(f); }
        f = fopen(CAST_DIR "/tls.key", "w"); if (f) { PEM_write_PrivateKey(f, k, NULL, NULL, 0, NULL, NULL); fclose(f); }
        SSL_CTX_use_certificate(c, x); SSL_CTX_use_PrivateKey(c, k);
        X509_free(x); EVP_PKEY_free(k);
    }
    return c;
}
static int ssl_write_msg(SSL *ssl, const char *src, const char *dst, const char *ns, int binary, const void *pl, size_t pl_len) {
    buf_t m = {0};
    cast_encode(&m, src, dst, ns, binary, pl, pl_len);
    uint8_t len[4] = { (m.n >> 24) & 0xff, (m.n >> 16) & 0xff, (m.n >> 8) & 0xff, m.n & 0xff };
    int ok = SSL_write(ssl, len, 4) == 4 && SSL_write(ssl, m.p, m.n) == (int)m.n;
    free(m.p);
    return ok;
}
static int ssl_read_n(SSL *ssl, uint8_t *b, int n) { int got = 0; while (got < n) { int r = SSL_read(ssl, b + got, n - got); if (r <= 0) return 0; got += r; } return 1; }

#define NS_CONN "urn:x-cast:com.google.cast.tp.connection"
#define NS_BEAT "urn:x-cast:com.google.cast.tp.heartbeat"
#define NS_AUTH "urn:x-cast:com.google.cast.tp.deviceauth"
#define NS_RECV "urn:x-cast:com.google.cast.receiver"
#define NS_MIRROR "urn:x-cast:com.google.cast.webrtc"
#define MIRROR_APP "0F5096E8"   /* Chrome Mirroring receiver app id */

static volatile int *g_run_ptr = NULL;
static char g_session[48] = "";
static int g_launched = 0;

// the answer to an OFFER: take stream 0 (video), announce our UDP receive port, echo its ssrc
static void handle_offer(SSL *ssl, const char *sender, const char *pl, long request_id) {
    // find the video stream's rtpPayloadType, ssrc, aesKey, aesIvMask, and index
    char key[64] = "", ivm[64] = "";
    const char *vid = strstr(pl, "\"H264\"");
    if (!vid) vid = strstr(pl, "\"h264\"");
    long vindex = 0, vssrc = 0, vpt = 96;
    if (vid) {
        // search backwards-ish: scan from the stream object around vid for index/ssrc/payloadType and keys
        const char *obj = vid; while (obj > pl && *obj != '{') obj--;
        char tmp[8192]; int tl = 0; const char *e = vid; while (*e && *e != '}' && tl < (int)sizeof tmp - 1) tmp[tl++] = *e++; tmp[tl] = 0;
        const char *obj2 = obj; tl = 0; while (*obj2 && *obj2 != '}' && tl < (int)sizeof tmp - 1) tmp[tl++] = *obj2++; tmp[tl] = 0;
        vindex = js_int(tmp, "index", 0);
        vssrc = js_int(tmp, "ssrc", 0);
        vpt = js_int(tmp, "rtpPayloadType", 96);
        js_str(tmp, "aesKey", key, sizeof key);
        js_str(tmp, "aesIvMask", ivm, sizeof ivm);
    }
    if (hex16(key, g_vkey) && hex16(ivm, g_viv)) { g_have_vkey = 1; g_vpt = (int)vpt; clog("cast: video stream pt=%ld ssrc=%ld, keys set", vpt, vssrc); }
    else clog("cast: OFFER without usable video keys");
    // open our UDP receive socket (ephemeral port) and tell the sender
    if (g_vrtp_fd < 0) {
        g_vrtp_fd = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = 0;
        bind(g_vrtp_fd, (struct sockaddr *)&a, sizeof a);
    }
    socklen_t sl = sizeof(struct sockaddr_in); struct sockaddr_in me; getsockname(g_vrtp_fd, (struct sockaddr *)&me, &sl);
    int uport = ntohs(me.sin_port);
    char ans[512];
    snprintf(ans, sizeof ans,
        "{\"type\":\"ANSWER\",\"seqNum\":%ld,\"result\":\"ok\",\"answer\":{\"udpPort\":%d,\"sendIndexes\":[%ld],\"ssrcs\":[%ld]}}",
        request_id, uport, vindex, vssrc ? vssrc + 1 : 2);
    ssl_write_msg(ssl, "receiver-0", sender, NS_MIRROR, 0, ans, strlen(ans));
    clog("cast: ANSWER udpPort %d, waiting for RTP", uport);
}

// the UDP RTP reader thread: runs while a mirror session is up
static volatile int g_rtp_run = 0;
static void *rtp_thread(void *a) {
    (void)a;
    uint8_t pkt[2048];
    while (g_rtp_run && g_run_ptr && *g_run_ptr) {
        fd_set s; FD_ZERO(&s); FD_SET(g_vrtp_fd, &s); struct timeval tv = {0, 200000};
        if (select(g_vrtp_fd + 1, &s, NULL, NULL, &tv) <= 0) continue;
        int n = recv(g_vrtp_fd, pkt, sizeof pkt, 0);
        if (n > 0) rtp_packet(pkt, n);
    }
    return NULL;
}

// one connected sender: the CastV2 message loop
static void serve_channel(SSL *ssl, const char *peer_ip) {
    char sender_recv[64] = "sender-0";   // the virtual-connection sender id for the receiver namespace
    pthread_t rtp_th = 0;
    for (;;) {
        if (g_run_ptr && !*g_run_ptr) break;
        uint8_t len[4]; if (!ssl_read_n(ssl, len, 4)) break;
        uint32_t mlen = (len[0] << 24) | (len[1] << 16) | (len[2] << 8) | len[3];
        if (mlen == 0 || mlen > (4u << 20)) break;
        uint8_t *mb = malloc(mlen);
        if (!ssl_read_n(ssl, mb, mlen)) { free(mb); break; }
        cast_msg_t m; cast_decode(mb, mlen, &m);
        if (strcmp(m.ns, NS_AUTH) == 0 && m.binary) {   // device auth challenge -> signed response
            auth_load();
            int sha256 = challenge_wants_sha256(m.pl, m.pl_len);
            // our TLS cert DER (what the sender hashes)
            X509 *cert = SSL_get_certificate(ssl);
            uint8_t *der = NULL; int dl = i2d_X509(cert, &der);
            buf_t resp = {0};
            if (build_auth_response(der, dl, sha256, &resp)) {
                ssl_write_msg(ssl, "receiver-0", m.src, NS_AUTH, 1, resp.p, resp.n);
                clog("cast: device-auth answered (%s)", sha256 ? "sha256" : "sha1");
            } else clog("cast: device-auth asked but no certificate - the sender will drop");
            free(resp.p); OPENSSL_free(der);
        }
        else if (strcmp(m.ns, NS_CONN) == 0) {
            if (m.pl && strstr((const char *)m.pl, "CONNECT")) { strncpy(sender_recv, m.src, sizeof sender_recv - 1); clog("cast: sender connected (%s)", m.src); }
            else if (m.pl && strstr((const char *)m.pl, "CLOSE")) { clog("cast: sender closed the connection"); free(mb); break; }
        }
        else if (strcmp(m.ns, NS_BEAT) == 0) {
            const char *pong = "{\"type\":\"PONG\"}";
            ssl_write_msg(ssl, "receiver-0", m.src, NS_BEAT, 0, pong, strlen(pong));
        }
        else if (strcmp(m.ns, NS_RECV) == 0 && m.pl) {
            long rid = js_int((const char *)m.pl, "requestId", 0);
            char type[32] = ""; js_str((const char *)m.pl, "type", type, sizeof type);
            if (strcmp(type, "GET_STATUS") == 0 || strcmp(type, "LAUNCH") == 0) {
                if (strcmp(type, "LAUNCH") == 0) {
                    g_launched = 1;
                    snprintf(g_session, sizeof g_session, "pssess-%u", (unsigned)time(NULL));
                    char nm[64] = "a device"; js_str(peer_ip, "x", nm, 0);   // best-effort name
                    pp_state("CONNECTED Chromecast");
                    pp_state("CODEC h264");
                }
                // a RECEIVER_STATUS describing the running mirroring app (so the sender opens its webrtc channel to us)
                char st[768];
                snprintf(st, sizeof st,
                    "{\"requestId\":%ld,\"type\":\"RECEIVER_STATUS\",\"status\":{\"applications\":[{"
                    "\"appId\":\"%s\",\"displayName\":\"PS Play\",\"sessionId\":\"%s\",\"statusText\":\"Mirroring\","
                    "\"transportId\":\"receiver-0\",\"isIdleScreen\":false,"
                    "\"namespaces\":[{\"name\":\"%s\"},{\"name\":\"%s\"},{\"name\":\"%s\"}]}],"
                    "\"volume\":{\"level\":1.0,\"muted\":false}}}",
                    rid, g_launched ? MIRROR_APP : "", g_session, NS_MIRROR, NS_CONN, NS_BEAT);
                ssl_write_msg(ssl, "receiver-0", m.src, NS_RECV, 0, st, strlen(st));
            }
        }
        else if (strcmp(m.ns, NS_MIRROR) == 0 && m.pl) {
            char type[32] = ""; js_str((const char *)m.pl, "type", type, sizeof type);
            long rid = js_int((const char *)m.pl, "seqNum", js_int((const char *)m.pl, "requestId", 0));
            if (strcmp(type, "OFFER") == 0) {
                handle_offer(ssl, m.src, (const char *)m.pl, rid);
                if (!rtp_th) { g_rtp_run = 1; pthread_create(&rtp_th, NULL, rtp_thread, NULL); }
            } else if (strcmp(type, "GET_CAPABILITIES") == 0) {
                char cap[256]; snprintf(cap, sizeof cap, "{\"type\":\"CAPABILITIES_RESPONSE\",\"seqNum\":%ld,\"capabilities\":{\"mediaCaps\":[\"video\",\"h264\",\"audio\",\"opus\"]}}", rid);
                ssl_write_msg(ssl, "receiver-0", m.src, NS_MIRROR, 0, cap, strlen(cap));
            }
        }
        free(mb);
    }
    g_rtp_run = 0;
    if (rtp_th) pthread_join(rtp_th, NULL);
    pp_state("BYE");
    g_launched = 0; g_have_vkey = 0;
}

// ---------------------------------------------------------------- mDNS: advertise _googlecast._tcp on 224.0.0.251:5353
// A small responder: it answers PTR for _googlecast._tcp.local and, for our instance, SRV + TXT + A. Enough for Chrome
// and Android to list "PS Play" as a cast target. (UxPlay's mdnsd is wired for _airplay/_raop; this stays self-contained.)
static uint32_t g_my_ip = 0;
static int g_mdns_shared = 1;   // b51: did we get a listener on 5353?
static void dns_name(buf_t *b, const char *name) {   // "a.b.local" -> [1]a[1]b[5]local[0]
    const char *p = name;
    while (*p) { const char *d = strchr(p, '.'); int l = d ? (int)(d - p) : (int)strlen(p); uint8_t n = l; bput(b, &n, 1); bput(b, p, l); if (!d) break; p = d + 1; }
    uint8_t z = 0; bput(b, &z, 1);
}
static void be16(buf_t *b, uint16_t v) { uint8_t t[2] = { v >> 8, v & 0xff }; bput(b, t, 2); }
static void be32b(buf_t *b, uint32_t v) { uint8_t t[4] = { v >> 24, v >> 16, v >> 8, v }; bput(b, t, 4); }
static char g_inst[64];   // "PS Play-<hex>"
static char g_hostn[80];  // "<hex>.local"
static void mdns_build_reply(buf_t *b) {
    be16(b, 0); be16(b, 0x8400);          // id 0, response + AA
    be16(b, 0); be16(b, 4); be16(b, 0); be16(b, 0);   // 0 Q, 4 AN
    char svc[] = "_googlecast._tcp.local";
    char full[160]; snprintf(full, sizeof full, "%s._googlecast._tcp.local", g_inst);
    // PTR: _googlecast._tcp.local -> instance
    dns_name(b, svc); be16(b, 12); be16(b, 1); be32b(b, 120); { buf_t t = {0}; dns_name(&t, full); be16(b, t.n); bput(b, t.p, t.n); free(t.p); }
    // SRV: instance -> host:8009
    dns_name(b, full); be16(b, 33); be16(b, 0x8001); be32b(b, 120);
    { buf_t t = {0}; be16(&t, 0); be16(&t, 0); be16(&t, CAST_TLS_PORT); dns_name(&t, g_hostn); be16(b, t.n); bput(b, t.p, t.n); free(t.p); }
    // TXT: id=, ve=05, md=PS Play, fn=PS Play, ca=5, st=0, rs=
    dns_name(b, full); be16(b, 16); be16(b, 0x8001); be32b(b, 120);
    { buf_t t = {0};
      const char *kv[] = { "id=ps5psplay0000000000000000cast", "ve=05", "md=PS Play", "ic=/setup/icon.png", "fn=PS Play", "ca=5", "st=0", "rs=", "nf=1", "bs=FA8FCA000000" };
      for (int i = 0; i < (int)(sizeof kv / sizeof *kv); i++) { uint8_t l = strlen(kv[i]); bput(&t, &l, 1); bput(&t, kv[i], l); }
      be16(b, t.n); bput(b, t.p, t.n); free(t.p); }
    // A: host -> our IP
    dns_name(b, g_hostn); be16(b, 1); be16(b, 0x8001); be32b(b, 120); be16(b, 4); be32b(b, ntohl(g_my_ip));
}
static int local_ip(uint32_t *ip) {
    int s = socket(AF_INET, SOCK_DGRAM, 0); if (s < 0) return 0;
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = inet_addr("8.8.8.8"); a.sin_port = htons(53);
    connect(s, (struct sockaddr *)&a, sizeof a);
    socklen_t sl = sizeof a; getsockname(s, (struct sockaddr *)&a, &sl); close(s);
    *ip = a.sin_addr.s_addr; return *ip != 0;
}
static void *mdns_thread(void *a) {
    (void)a;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);   // b51: share 5353 with ppcast's own AirPlay mDNS (both set it)
#endif
    struct sockaddr_in la; memset(&la, 0, sizeof la); la.sin_family = AF_INET; la.sin_port = htons(5353); la.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&la, sizeof la) != 0) { clog("cast: mDNS bind 5353 failed (errno %d) - will still answer queries unicast", errno); /* keep going: AirPlay owns the socket but we can send announces from an ephemeral port */
        close(s); s = socket(AF_INET, SOCK_DGRAM, 0); setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); struct sockaddr_in e; memset(&e, 0, sizeof e); e.sin_family = AF_INET; e.sin_addr.s_addr = htonl(INADDR_ANY); e.sin_port = 0; bind(s, (struct sockaddr *)&e, sizeof e); g_mdns_shared = 0; }
    else g_mdns_shared = 1;
    struct ip_mreq mr; mr.imr_multiaddr.s_addr = inet_addr("224.0.0.251"); mr.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof mr);
    struct sockaddr_in mc; memset(&mc, 0, sizeof mc); mc.sin_family = AF_INET; mc.sin_port = htons(5353); mc.sin_addr.s_addr = inet_addr("224.0.0.251");
    buf_t reply = {0}; mdns_build_reply(&reply);
    // announce a few times, then answer queries that mention _googlecast
    for (int i = 0; i < 3 && g_run_ptr && *g_run_ptr; i++) { sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc); usleep(250000); }
    uint8_t q[2048];
    time_t last_ann = time(NULL);
    while (g_run_ptr && *g_run_ptr) {
        fd_set set; FD_ZERO(&set); FD_SET(s, &set); struct timeval tv = {1, 0};
        const int r = select(s + 1, &set, NULL, NULL, &tv);
        if (r > 0) {
            int n = recv(s, q, sizeof q, 0);
            if (n > 12 && memmem(q, n, "_googlecast", 11)) sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc);
        }
        // b51: a periodic unsolicited announce (every 20 s) - a Cast sender lists us from these even when the shared
        // 5353 socket hands incoming queries to ppcast's AirPlay responder instead of us
        if (time(NULL) - last_ann >= 20) { sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc); last_ann = time(NULL); }
    }
    free(reply.p); close(s);
    return NULL;
}

// ---------------------------------------------------------------- entry point (main.c starts this thread)
int chromecast_run(volatile int *run) {
    g_run_ptr = run;
    SSL_library_init(); SSL_load_error_strings(); OpenSSL_add_all_algorithms();
    if (!local_ip(&g_my_ip)) { clog("cast: no LAN IP - Chromecast off"); return 0; }
    unsigned r = (unsigned)time(NULL);
    snprintf(g_inst, sizeof g_inst, "PS Play-%08x", r);
    snprintf(g_hostn, sizeof g_hostn, "psplay-%08x.local", r);
    auth_load();
    pthread_t md; pthread_create(&md, NULL, mdns_thread, NULL);
    SSL_CTX *ctx = make_tls_ctx();
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(CAST_TLS_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 4) != 0) { clog("cast: bind %d failed", CAST_TLS_PORT); close(ls); return 0; }
    clog("cast: receiver up - advertising '%s' on :%d", g_inst, CAST_TLS_PORT);
    while (*run) {
        fd_set set; FD_ZERO(&set); FD_SET(ls, &set); struct timeval tv = {1, 0};
        if (select(ls + 1, &set, NULL, NULL, &tv) <= 0) continue;
        struct sockaddr_in ca; socklen_t cl = sizeof ca;
        int c = accept(ls, (struct sockaddr *)&ca, &cl);
        if (c < 0) continue;
        int yes = 1; setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
        SSL *ssl = SSL_new(ctx); SSL_set_fd(ssl, c);
        if (SSL_accept(ssl) == 1) {
            char ip[32]; inet_ntop(AF_INET, &ca.sin_addr, ip, sizeof ip);
            clog("cast: TLS from %s", ip);
            serve_channel(ssl, ip);
        } else clog("cast: TLS handshake failed");
        SSL_shutdown(ssl); SSL_free(ssl); close(c);
    }
    SSL_CTX_free(ctx);
    pthread_join(md, NULL);
    return 0;
}
