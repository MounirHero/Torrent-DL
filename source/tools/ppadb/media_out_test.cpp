// Host test of ppadb.cpp media_out (extracted by a script into this file in b46): session / config / key frames, chunked input, audio.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <sys/socket.h>
#include <unistd.h>
#include <cstdarg>
static int g_mw = 0, g_mh = 0;
static void plog(const char *f, ...) { va_list ap; va_start(ap, f); vprintf(f, ap); va_end(ap); printf("\n"); }
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
struct MStream { uint32_t local = 0, remote = 0; bool open = false, closed = false, can_write = true; std::string in; size_t skip = 0; int client = -1, listen = -1; int kind = 0; };
static void send_all_fd(int fd, const char *p, size_t n) { while (fd >= 0 && n) { const ssize_t w = write(fd, p, n); if (w <= 0) return; p += w; n -= static_cast<size_t>(w); } }
static uint32_t be32(const char *p) { const unsigned char *u = reinterpret_cast<const unsigned char *>(p); return (u[0] << 24) | (u[1] << 16) | (u[2] << 8) | u[3]; }
// b46: the probe - what each stream carried (logged every 5 s, sent with MSTATE)
static unsigned long long g_vframes = 0, g_vkeys = 0, g_vcfgs = 0, g_vbytes = 0, g_abytes = 0, g_cbytes = 0;
static std::string g_vcfg;   // the last SPS/PPS: every new video client gets it first
static std::string g_vgop;   // from the last key frame on, while PS Play has not joined yet: its decoder starts at once
static bool start_code(const char *p, size_t n) { return n >= 4 && p[0] == 0 && p[1] == 0 && (p[2] == 1 || (p[2] == 0 && p[3] == 1)); }
static bool nal_key(const char *p, size_t n)   // the first NAL unit is an IDR (5) or an SPS (7)
{
    for (size_t i = 0; i + 4 < n && i < 64; ++i)
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) { const int t = p[i + 3] & 0x1f; return t == 5 || t == 7; }
    return false;
}
static std::string hex16(const std::string &v)
{
    char b[64] = {0};
    for (size_t i = 0; i < v.size() && i < 16; ++i) snprintf(b + i * 3, 4, "%02x ", static_cast<unsigned char>(v[i]));
    return b;
}
// strips scrcpy's 12-byte headers: only the media payloads reach PS Play. A header with the top bit set is either a
// CONFIG packet (pts|1<<63, size, then SPS/PPS: a start code follows) or, on video, a SESSION (flags, width, height,
// nothing follows): told apart by what comes after it. b46: before b46 every top-bit header was taken for a session,
// so the SPS/PPS were thrown away (and their bytes read as the next header): no picture.
static void media_out(MStream &st)
{
    if (st.skip) { const size_t k = std::min(st.skip, st.in.size()); st.in.erase(0, k); st.skip -= k; }
    while (st.in.size() >= 12)
    {
        const unsigned char h0 = static_cast<unsigned char>(st.in[0]);
        const uint32_t n = be32(st.in.data() + 8);
        if (h0 & 0x80)
        {
            if (st.kind == 1)
            {
                if (st.in.size() < 16) break;   // the first payload bytes tell a config packet from a session
                const bool cfg = n > 0 && n < (1u << 20) && start_code(st.in.data() + 12, 4);
                if (!cfg)
                {
                    const uint32_t w = be32(st.in.data() + 4);
                    if (w >= 16 && w <= 16384 && n >= 16 && n <= 16384) { g_mw = static_cast<int>(w); g_mh = static_cast<int>(n); plog("mirror: video session %ux%u", w, n); }
                    else plog("mirror: unknown video header: %s", hex16(st.in).c_str());
                    st.in.erase(0, 12);
                    continue;
                }
            }
            if (n > (16u << 20)) { plog("mirror: bad %s header %s - resync", st.kind == 1 ? "video" : "audio", hex16(st.in).c_str()); st.in.clear(); break; }
            if (st.in.size() < 12 + static_cast<size_t>(n)) break;
            if (st.kind == 1)
            {
                g_vcfg.assign(st.in.data() + 12, n);
                ++g_vcfgs;
                if (st.client >= 0) send_all_fd(st.client, g_vcfg.data(), g_vcfg.size());
            }
            st.in.erase(0, 12 + n);   // an audio config (Opus/AAC) is not used: the audio is raw PCM
            continue;
        }
        if (n > (16u << 20)) { plog("mirror: bad %s header %s - resync", st.kind == 1 ? "video" : "audio", hex16(st.in).c_str()); st.in.clear(); break; }
        if (st.in.size() < 12 + static_cast<size_t>(n)) break;
        const char *pl = st.in.data() + 12;
        if (st.kind == 1)
        {
            const bool key = (h0 & 0x40) || nal_key(pl, n);
            ++g_vframes;
            if (key) ++g_vkeys;
            g_vbytes += n;
            if (st.client >= 0) send_all_fd(st.client, pl, n);
            else
            {
                if (key) g_vgop.clear();
                if (key || !g_vgop.empty()) { if (g_vgop.size() + n < (12u << 20)) g_vgop.append(pl, n); else g_vgop.clear(); }
            }
        }
        else
        {
            g_abytes += n;
            if (st.client >= 0) send_all_fd(st.client, pl, n);
        }
        st.in.erase(0, 12 + n);
    }
}

static std::string be(uint32_t v) { std::string s(4, 0); s[0] = v >> 24; s[1] = v >> 16; s[2] = v >> 8; s[3] = v; return s; }
static std::string pkt(uint64_t ptsf, const std::string &pl) { return be(ptsf >> 32) + be(uint32_t(ptsf)) + be(pl.size()) + pl; }
static std::string readall(int fd) { std::string o; char b[4096]; ssize_t r; while ((r = read(fd, b, sizeof b)) > 0) o.append(b, r); return o; }
int main()
{
    const std::string sps = std::string("\0\0\0\1\x67\x42\xc0\x28\xda", 9) + std::string("\0\0\0\1\x68\xce\x3c\x80", 8);
    const std::string idr = std::string("\0\0\0\1\x65\x88\x84\x00\x33", 9), p1 = std::string("\0\0\0\1\x41\x9a\x24", 7);
    for (int variant = 0; variant < 3; ++variant)
    {
        std::string stream;
        if (variant == 0) stream += be(0x80000000u) + be(1920) + be(1080);                 // a session header first
        stream += pkt(1ull << 63, sps);                                                     // config packet
        stream += pkt((variant == 2 ? 0ull : (1ull << 62)) | 1000, idr);                    // key frame (variant 2: no flag, NAL 5)
        stream += pkt(2000, p1);                                                            // a P frame
        MStream st; st.kind = 1; st.client = -1;
        g_vcfg.clear(); g_vgop.clear(); g_vframes = g_vkeys = g_vcfgs = 0;
        // fed in random-sized chunks, PS Play NOT connected yet
        size_t at = 0, k = 1;
        while (at < stream.size()) { const size_t c = std::min(stream.size() - at, (k * 7) % 13 + 1); st.in.append(stream, at, c); at += c; ++k; media_out(st); }
        int fds[2]; pipe(fds);
        // what accept_client sends first: config + the frames from the last key frame
        send_all_fd(fds[1], g_vcfg.data(), g_vcfg.size()); send_all_fd(fds[1], g_vgop.data(), g_vgop.size()); close(fds[1]);
        const std::string got = readall(fds[0]);
        printf("variant %d: frames %llu key %llu cfg %llu, left %zu B, size %dx%d -> PS Play gets %s\n", variant, g_vframes, g_vkeys, g_vcfgs, st.in.size(), g_mw, g_mh,
               got == sps + idr + p1 ? "SPS/PPS + IDR + P (OK)" : "WRONG");
        g_mw = g_mh = 0;
    }
    // audio: raw PCM frames
    MStream a; a.kind = 2; int af[2]; pipe(af); a.client = af[1];
    a.in = pkt(100, std::string(3840, 'x')) + pkt(200, std::string(3840, 'y'));
    media_out(a); close(af[1]);
    printf("audio: %zu B out (expect 7680), %llu B counted\n", readall(af[0]).size(), g_abytes);
}
