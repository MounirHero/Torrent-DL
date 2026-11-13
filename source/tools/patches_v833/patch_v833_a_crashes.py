# v8.33 (a): the three crashes of v8.32
#  1. Shop title page / Shop Settings: the session ended at once, with no crash report, right after
#     Cross in the Shop or R1 to the Settings tab - both ask for the free disk space. The statfs
#     call looked up in v8.32 is most likely not allowed to apps: the system ends the process with
#     a signal the crash handler cannot catch. Free space is no longer asked at all: pp_disk_space
#     always answers "unknown" (no "not enough space" warning, no space lines in Shop Settings and
#     Storage). This removes the whole class of crash (statvfs v8.27-v8.31, statfs v8.32).
#  2. Gallery, moving fast: big photos (20-24 MP) were decoded at full size (about 96 MB each plus
#     the decoder's buffers) just to make a thumbnail: memory ran out ("allocazioni fallite") and a
#     decoding thread crashed. The SIGILL at 0x4001b9 seen since v7.80 in the cover threads is this
#     same crash. image_decode() takes the size actually needed; JPEGs are then decoded by FFmpeg
#     already reduced (lowres 1/2, 1/4, 1/8), and anything still over 64 MB is refused.
#  3. A phone looking for somewhere to cast: the SSDP responder thread (unnamed, "?" in the crash
#     reports) called getifaddrs() at every request. It now uses the address computed on the main
#     thread, has a name and flight-recorder points, so if it still fails the report says where.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# ---- 1. no free-space query ----
d = load('src/ppcore/pp_disk.c')
d = rep(d, '''int pp_disk_space(const char *path, unsigned long long *free_bytes, unsigned long long *total_bytes)
{
    pthread_once(&g_once, resolve);''', '''int pp_disk_space(const char *path, unsigned long long *free_bytes, unsigned long long *total_bytes)
{
    /* v8.33: not asked at all. statfs looked up at runtime (v8.32) ended the app without a crash
     * report in the Shop, like statvfs before it: free space stays "unknown". */
    (void)path; (void)free_bytes; (void)total_bytes; (void)resolve; (void)g_once;
    return -1;
    pthread_once(&g_once, resolve);''')
save('src/ppcore/pp_disk.c', d)

# ---- 2. decode at the size needed ----
f = load('src/psplay/image_ff.cpp')
f = rep(f, '''bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{''', '''// v8.33: width/height of a JPEG from its SOF marker (0 when not found)
static void jpeg_dims(const std::vector<std::uint8_t> &d, std::size_t n, int &w, int &h)
{
    w = h = 0;
    std::size_t i = 2;
    while (i + 9 < n)
    {
        if (d[i] != 0xff) { ++i; continue; }
        const int m = d[i + 1];
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) { i += 2; continue; }
        const int len = (d[i + 2] << 8) | d[i + 3];
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc)
        {
            h = (d[i + 5] << 8) | d[i + 6];
            w = (d[i + 7] << 8) | d[i + 8];
            return;
        }
        if (len < 2) return;
        i += 2 + static_cast<std::size_t>(len);
    }
}
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);
bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{
    return image_decode_ffmpeg_max(path, rgba, w, h, 0);
}
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side)
{''')
f = rep(f, '''        ctx->thread_count = 1;
        if (avcodec_open2(ctx, codec, nullptr) == 0)''', '''        ctx->thread_count = 1;
        if (id == AV_CODEC_ID_MJPEG) // v8.33: decode already reduced (memory: 24 MP = 96 MB at full size)
        {
            int jw = 0, jh = 0;
            jpeg_dims(data, static_cast<std::size_t>(sz), jw, jh);
            const int big = std::max(jw, jh);
            int lr = 0;
            if (big > 0)
            {
                while (lr < 3 && max_side > 0 && (big >> (lr + 1)) >= max_side) ++lr;
                while (lr < 3 && static_cast<long long>(jw >> lr) * (jh >> lr) * 4 > (64LL << 20)) ++lr;
                if (static_cast<long long>(jw >> lr) * (jh >> lr) * 4 > (64LL << 20))
                {
                    av_frame_free(&frm); av_packet_free(&pkt); avcodec_free_context(&ctx);
                    return false; // still too big even at 1/8
                }
            }
            ctx->lowres = lr;
        }
        if (avcodec_open2(ctx, codec, nullptr) == 0)''')
save('src/psplay/image_ff.cpp', f)
h = load('src/psplay/image.hpp')
h = rep(h, '''bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h);''',
        '''bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h);
// v8.33: max_side > 0 = the caller needs at most this size (JPEGs are decoded already reduced)
bool image_decode_ffmpeg_max(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);''')
h = rep(h, '''inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h)
{''', '''inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h, int max_side = 0)
{''')
h = rep(h, '''    if (magic[0] == 0xff && magic[1] == 0xd8)
    {''', '''    if (magic[0] == 0xff && magic[1] == 0xd8 && max_side > 0) // v8.33: reduced decode, any size
        return image_decode_ffmpeg_max(path, rgba, w, h, max_side);
    if (magic[0] == 0xff && magic[1] == 0xd8)
    {''')
save('src/psplay/image.hpp', h)
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''        if (!image_decode(path, src, sw, sh) || sw <= 0 || sh <= 0)
            return false;
        const int big = std::max(sw, sh);''', '''        if (!image_decode(path, src, sw, sh, max_side) || sw <= 0 || sh <= 0) // v8.33: decode at the needed size
            return false;
        const int big = std::max(sw, sh);''')
save('src/psplay/cover_cache.hpp', c)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                    const bool ok = psplay::image_decode(path, px, pw, ph) && pw > 0 && ph > 0;''',
        '''                    const bool ok = psplay::image_decode(path, px, pw, ph, 1920) && pw > 0 && ph > 0; // v8.33''')
save('src/concepts/psplay.cpp', s)

# ---- 3. SSDP responder ----
w = load('src/psplay/webpanel.cpp')
w = rep(w, '''void *ssdp_thread_main(void *arg)
{
    static_cast<WebPanel *>(arg)->ssdp_responder();''', '''void *ssdp_thread_main(void *arg)
{
    psplay::log::thread_enter("ssdp"); // v8.33: a name in crash reports (was "?")
    static_cast<WebPanel *>(arg)->ssdp_responder();''')
w = rep(w, '''        if (!std::strstr(buf, "M-SEARCH"))
            continue;
        const std::string ip = local_ip();
        if (ip.empty())
            continue;''', '''        if (!std::strstr(buf, "M-SEARCH"))
            continue;
        PP_TRACE("ssdp::answer"); // v8.33
        // v8.33: the address computed on the main thread, no getifaddrs() in this thread
        char ipb[64];
        {
            std::lock_guard<std::mutex> lk(g_ssdp_ip_mx);
            std::snprintf(ipb, sizeof(ipb), "%s", g_ssdp_ip.c_str());
        }
        const std::string ip = ipb;
        if (ip.empty() || sl > sizeof(src))
            continue;''')
w = rep(w, '''std::string WebPanel::url() const
{
    const std::string ip = local_ip();''', '''std::string WebPanel::url() const
{
    const std::string ip = local_ip();
    { // v8.33: shared with the SSDP responder
        std::lock_guard<std::mutex> lk(g_ssdp_ip_mx);
        g_ssdp_ip = ip;
    }''')
w = rep(w, '''void *ssdp_thread_main(void *arg)''', '''static std::mutex g_ssdp_ip_mx; // v8.33
static std::string g_ssdp_ip;
void *ssdp_thread_main(void *arg)''')
if '#include <mutex>' not in w:
    w = w.replace('#include', '#include <mutex>\n#include', 1)
if 'plog.hpp' not in w:
    w = w.replace('#include', '#include "psplay/plog.hpp"\n#include', 1)
save('src/psplay/webpanel.cpp', w)
print('patch_v833_a_crashes: ok')
