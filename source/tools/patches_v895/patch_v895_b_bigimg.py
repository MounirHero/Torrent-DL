# v8.95 (b): the SIGILL crashes of v8.93 (6 in the user's log, all "rip 0x4001b9", mostly on the home).
#  Diagnosis: the console loads the eboot at 0x400000, so the crash is at code offset 0x1b9 = the ud2 inside
#  operator new(unsigned long) (call malloc; test rax; ... ud2): malloc returned NULL. Each failure in the log comes with
#  "MEMORIA: allocazioni fallite (in uso 73-100 MB)" while game art was decoded ("FFmpeg non decodifica .../pic0.png").
#  Cause: PS5 pic0/pic1 are 3840x2160 PNGs. image_decode_ffmpeg_max held three full-size copies at once - the decoded
#  frame, the swscale buffer and the result (~100 MB for one 4K image) - and max_side only reduced JPEGs (lowres), so
#  the v8.75 "big PNGs go to the reduced decoder" fix never reduced anything for PNGs.
#  Now: swscale scales straight to the asked size (max_side; 2048 when the result would exceed 16 MB and nothing was
#  asked) and writes into the result itself (64-byte aligned, the v8.04 row padding kept), then the rows are packed in
#  place. A 4K PNG shown at 1920: ~41 MB peak instead of ~100 MB. PNGs over 4 MP always take this path (also with
#  max_side 0, where png_decode used to decode them at full size).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
f = load('src/psplay/image_ff.cpp')
a = f.index('                    SwsContext *sws = sws_getContext(frm->width, frm->height, static_cast<AVPixelFormat>(frm->format),')
b = f.index('                        sws_freeContext(sws);', a)
new = '''                    // v8.95: scale while converting (max_side, or 2048 for results over 16 MB) and write straight into
                    // the result - one full-size copy fewer, and PNGs are finally reduced too (4K game art ran out of memory)
                    const int sw0 = frm->width, sh0 = frm->height;
                    int cap_side = max_side > 0 ? max_side : 0;
                    if (cap_side == 0 && static_cast<long long>(sw0) * sh0 * 4 > (16LL << 20)) cap_side = 2048;
                    int dw = sw0, dh = sh0;
                    if (cap_side > 0 && std::max(sw0, sh0) > cap_side)
                    {
                        if (sw0 >= sh0) { dw = cap_side; dh = std::max(1, static_cast<int>(static_cast<long long>(sh0) * cap_side / sw0)); }
                        else { dh = cap_side; dw = std::max(1, static_cast<int>(static_cast<long long>(sw0) * cap_side / sh0)); }
                    }
                    SwsContext *sws = sws_getContext(sw0, sh0, static_cast<AVPixelFormat>(frm->format),
                                                     dw, dh, AV_PIX_FMT_RGBA, (dw != sw0 ? SWS_AREA : SWS_BILINEAR),
                                                     nullptr, nullptr, nullptr);
                    if (sws)
                    {
                        w = dw;
                        h = dh;
                        // v8.04: rows rounded to 64 with a margin (swscale SIMD writes past the row ends)
                        const int ls = ((w * 4) + 63) & ~63;
                        const std::size_t cap = static_cast<std::size_t>(ls) * static_cast<std::size_t>(h + 2) + 256 + 64;
                        rgba.resize(cap);
                        std::uint8_t *base = rgba.data();
                        const std::size_t off = (64 - (reinterpret_cast<std::uintptr_t>(base) & 63)) & 63; // aligned like av_malloc
                        std::uint8_t *dst[4] = {base + off, nullptr, nullptr, nullptr};
                        int dst_ls[4] = {ls, 0, 0, 0};
                        ok = sws_scale(sws, frm->data, frm->linesize, 0, sh0, dst, dst_ls) == h;
                        if (ok)
                        {
                            for (int y = 0; y < h; ++y) // pack the rows in place (the destination is never after the source)
                                std::memmove(base + static_cast<std::size_t>(y) * w * 4u, base + off + static_cast<std::size_t>(y) * ls, static_cast<std::size_t>(w) * 4u);
                            rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
                        }
                        else
                            rgba.clear();
'''
f = f[:a] + new + f[b:]
if '#include <algorithm>' not in f: f = '#include <algorithm>\n' + f
save('src/psplay/image_ff.cpp', f)
h = load('src/psplay/image.hpp')
h = rep(h, '''        if (max_side > 0 && (pw * ph > 16000000ULL || pw > static_cast<unsigned long long>(max_side) * 2 || ph > static_cast<unsigned long long>(max_side) * 2))
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side);''', '''        if (max_side > 0 && (pw * ph > 16000000ULL || pw > static_cast<unsigned long long>(max_side) * 2 || ph > static_cast<unsigned long long>(max_side) * 2))
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side);
        if (pw * ph > 4000000ULL) // v8.95: 4K game art (pic0/pic1) - reduced decode even when no size was asked
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side > 0 ? max_side : 2048);''')
save('src/psplay/image.hpp', h)
print('patch_v895_b_bigimg: ok')
