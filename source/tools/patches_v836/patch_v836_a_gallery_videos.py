# v8.36 (a): videos in the Gallery (idea 18)
#  - The Gallery also lists videos (mp4, mkv, mov, m4v, webm, avi): console clips in
#    /user/av_contents, phone videos copied with the Photos tab, anything on USB.
#  - Thumbnail = one frame at about 10% of the video, decoded by FFmpeg and scaled to the thumbnail
#    size, cached on disk like photo thumbnails (extracted once per file). A play badge marks videos.
#  - Cross on a video plays it in the video player; Left/Right in the photo viewer skip videos.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
f = load('src/psplay/image_ff.cpp')
f = rep(f, '''#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}''', '''#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}''')
f += r'''
namespace psplay
{
// v8.36: one frame of a video (about 10% in), scaled to fit max_side, as RGBA
bool video_thumb_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side)
{
    FfLock ff_lock;
    AVFormatContext *fc = nullptr;
    if (avformat_open_input(&fc, path.c_str(), nullptr, nullptr) < 0)
        return false;
    bool ok = false;
    AVCodecContext *ctx = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    do
    {
        if (avformat_find_stream_info(fc, nullptr) < 0 || !pkt || !frm) break;
        const int si = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (si < 0) break;
        const AVCodec *codec = avcodec_find_decoder(fc->streams[si]->codecpar->codec_id);
        if (!codec) break;
        ctx = avcodec_alloc_context3(codec);
        if (!ctx || avcodec_parameters_to_context(ctx, fc->streams[si]->codecpar) < 0) break;
        ctx->thread_count = 1;
        if (avcodec_open2(ctx, codec, nullptr) < 0) break;
        if (fc->duration > 0)
            av_seek_frame(fc, -1, fc->duration / 10, AVSEEK_FLAG_BACKWARD);
        bool got = false;
        for (int n = 0; n < 400 && !got && av_read_frame(fc, pkt) >= 0; ++n)
        {
            if (pkt->stream_index == si && avcodec_send_packet(ctx, pkt) == 0)
                got = avcodec_receive_frame(ctx, frm) == 0;
            av_packet_unref(pkt);
        }
        if (!got || frm->width <= 0 || frm->height <= 0) break;
        const int big = std::max(frm->width, frm->height);
        const double k = max_side > 0 && big > max_side ? static_cast<double>(max_side) / big : 1.0;
        const int ow = std::max(1, static_cast<int>(frm->width * k)), oh = std::max(1, static_cast<int>(frm->height * k));
        SwsContext *sws = sws_getContext(frm->width, frm->height, static_cast<AVPixelFormat>(frm->format), ow, oh,
                                         AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) break;
        // aligned rows with margin: sws_scale may write past the last pixel with SIMD (v8.04)
        const int stride = (ow * 4 + 63) & ~63;
        std::vector<std::uint8_t> tmp(static_cast<std::size_t>(stride) * (oh + 2) + 64);
        std::uint8_t *dst[4] = {tmp.data(), nullptr, nullptr, nullptr};
        int dls[4] = {stride, 0, 0, 0};
        sws_scale(sws, frm->data, frm->linesize, 0, frm->height, dst, dls);
        sws_freeContext(sws);
        rgba.resize(static_cast<std::size_t>(ow) * oh * 4);
        for (int y = 0; y < oh; ++y)
            std::memcpy(rgba.data() + static_cast<std::size_t>(y) * ow * 4, tmp.data() + static_cast<std::size_t>(y) * stride,
                        static_cast<std::size_t>(ow) * 4);
        for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        w = ow;
        h = oh;
        ok = true;
    } while (false);
    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fc);
    return ok;
}
} // namespace psplay
'''
save('src/psplay/image_ff.cpp', f)
h = load('src/psplay/image.hpp')
h = rep(h, '''// v8.33: max_side > 0 = the caller needs at most this size (JPEGs are decoded already reduced)''',
        '''// v8.36: one frame of a video as a thumbnail
bool video_thumb_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h, int max_side);
inline bool is_video_path(const std::string &p)
{
    const std::size_t d = p.rfind('.');
    if (d == std::string::npos) return false;
    std::string e = p.substr(d + 1);
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == "mp4" || e == "mkv" || e == "mov" || e == "m4v" || e == "webm" || e == "avi";
}
// v8.33: max_side > 0 = the caller needs at most this size (JPEGs are decoded already reduced)''')
save('src/psplay/image.hpp', h)
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''        bool ok = exif_thumb(path, out, w, h);''', '''        if (is_video_path(path)) // v8.36: a frame of the video
        {
            const bool vok = video_thumb_ffmpeg(path, out, w, h, kMaxSide);
            if (vok && !tp.empty()) thumb_save(tp, out, w, h);
            return vok;
        }
        bool ok = exif_thumb(path, out, w, h);''')
save('src/psplay/cover_cache.hpp', c)
s = load('src/concepts/psplay.cpp')
n = s.count('{"jpg", "jpeg", "png", "webp", "gif", "bmp"}')
n_scan = 0
for old in ['''            scan_media_into("/user/av_contents", {"jpg", "jpeg", "png", "webp", "gif", "bmp"},''',
            '''            scan_media_into(root, {"jpg", "jpeg", "png", "webp", "gif", "bmp"}, found, 3);''']:
    if old in s:
        s = s.replace(old, old.replace('"gif", "bmp"}', '"gif", "bmp", "mp4", "mkv", "mov", "m4v", "webm", "avi"}'), 1)
        n_scan += 1
assert n_scan == 2, n_scan
# tile: videos get a frame thumbnail and a play badge
s = rep(s, '''                const bool big = !has_ext(full.c_str(), {"jpg", "jpeg", "png"}) ||
                                 ::stat(full.c_str(), &st) != 0 || st.st_size > (8 << 20);''', '''                const bool vid = psplay::is_video_path(full); // v8.36
                const bool big = !vid && (!has_ext(full.c_str(), {"jpg", "jpeg", "png"}) ||
                                          ::stat(full.c_str(), &st) != 0 || st.st_size > (8 << 20));''')
s = rep(s, '''                else if (!big)
                    list.rounded_rect(r.inset(2), 12, kWhite.with_alpha(0.04f)); // in caricamento''', '''                else if (!big)
                    list.rounded_rect(r.inset(2), 12, kWhite.with_alpha(0.04f)); // in caricamento
                if (vid) // v8.36: play badge
                {
                    list.circle(r.cx(), r.cy() - 14, 30, Color::rgb(0x000000, 0.55f));
                    const float tri[6] = {r.cx() - 9, r.cy() - 28, r.cx() - 9, r.cy(), r.cx() + 15, r.cy() - 14};
                    list.polygon(tri, 3, kWhite);
                }''')
# open: video -> video player
s = rep(s, '''                        const std::string &path =
                            photos[static_cast<std::size_t>(grid_sel_)];
                        media_path_ = path;''', '''                        const std::string &path =
                            photos[static_cast<std::size_t>(grid_sel_)];
                        if (psplay::is_video_path(path) && context_.mixer) // v8.36: videos play
                        {
                            if (video_.open(path))
                            {
                                if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                                context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                                media_path_ = path;
                                media_name_ = path.substr(path.rfind('/') + 1);
                                play_time_ = 0.0f;
                                playing_ = true;
                                resume_checked_ = false;
                                record_history("video", media_name_, path);
                                page_accent_ = accent_or(Color::rgb(0x1abc9c));
                                apply_palette(false);
                                page_ = Page::video;
                                feedback.play(audio::Cue::open, 0.9f);
                            }
                            else
                                store_note_ = video_.error().empty() ? T("Cannot open this video", "Impossibile aprire il video") : video_.error();
                            break;
                        }
                        media_path_ = path;''')
# photo viewer: Left/Right skip videos
s = rep(s, '''        else if (photo_from_gallery_ && !albums_.empty() &&
            gallery_album_ < static_cast<int>(albums_.size()))
            list = albums_[static_cast<std::size_t>(gallery_album_)].second;''', '''        else if (photo_from_gallery_ && !albums_.empty() &&
            gallery_album_ < static_cast<int>(albums_.size()))
            for (const std::string &p : albums_[static_cast<std::size_t>(gallery_album_)].second)
                if (!psplay::is_video_path(p)) list.push_back(p); // v8.36: photos only''')
save('src/concepts/psplay.cpp', s)
print('patch_v836_a_gallery_videos: ok')
