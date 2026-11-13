# v7.28: copertine e poster mancanti - JPEG progressivi e WebP
# Il decodificatore dell'app conosceva solo PNG e JPEG baseline: i JPEG progressivi (comuni nei
# poster dei film) erano scartati apposta (nanojpeg andava in crash) e il WebP (es. copertine
# superpsx.com) non era riconosciuto. Il download riusciva, la decodifica falliva in silenzio.
#  - decodifica di riserva con FFmpeg (gia' nell'app per il video: decoder mjpeg, webp, png +
#    swscale) per JPEG progressivi/estesi, JPEG oltre 6 MB e WebP
#  - limite 8192x8192 e 24 MB di file
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

save('src/psplay/image_ff.cpp', r'''// PS Play Native GL v7.28 - decodifica immagini con FFmpeg (JPEG progressivi, WebP)
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "psplay/plog.hpp"
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

namespace psplay
{
bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 16 || sz > (24L << 20))
    {
        std::fclose(f);
        return false;
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz) + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    const std::size_t rd = std::fread(data.data(), 1, static_cast<std::size_t>(sz), f);
    std::fclose(f);
    if (rd != static_cast<std::size_t>(sz))
        return false;
    AVCodecID id = AV_CODEC_ID_NONE;
    if (data[0] == 0xff && data[1] == 0xd8)
        id = AV_CODEC_ID_MJPEG;
    else if (data[0] == 0x89 && data[1] == 'P')
        id = AV_CODEC_ID_PNG;
    else if (sz > 12 && !std::memcmp(data.data(), "RIFF", 4) && !std::memcmp(data.data() + 8, "WEBP", 4))
        id = AV_CODEC_ID_WEBP;
    if (id == AV_CODEC_ID_NONE)
        return false;
    const AVCodec *codec = avcodec_find_decoder(id);
    if (!codec)
        return false;
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    bool ok = false;
    if (ctx && pkt && frm)
    {
        ctx->thread_count = 1;
        if (avcodec_open2(ctx, codec, nullptr) == 0)
        {
            pkt->data = data.data();
            pkt->size = static_cast<int>(sz);
            if (avcodec_send_packet(ctx, pkt) == 0)
            {
                avcodec_send_packet(ctx, nullptr); // svuota (WebP animati: primo fotogramma)
                if (avcodec_receive_frame(ctx, frm) == 0 && frm->width > 0 && frm->height > 0 &&
                    frm->width <= 8192 && frm->height <= 8192)
                {
                    SwsContext *sws = sws_getContext(frm->width, frm->height, static_cast<AVPixelFormat>(frm->format),
                                                     frm->width, frm->height, AV_PIX_FMT_RGBA, SWS_BILINEAR,
                                                     nullptr, nullptr, nullptr);
                    if (sws)
                    {
                        w = frm->width;
                        h = frm->height;
                        rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
                        std::uint8_t *dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
                        int dst_ls[4] = {w * 4, 0, 0, 0};
                        ok = sws_scale(sws, frm->data, frm->linesize, 0, h, dst, dst_ls) == h;
                        sws_freeContext(sws);
                    }
                }
            }
        }
    }
    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    if (!ok)
        PPL_D("covers", "FFmpeg non decodifica %s", path.c_str());
    return ok;
}
} // namespace psplay
''')

im = load('src/psplay/image.hpp')
im = rep(im, '''inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h)
{''', '''// v7.28: JPEG progressivi/estesi e WebP (src/psplay/image_ff.cpp)
bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h);

inline bool image_decode(const std::string &path, std::vector<std::uint8_t> &rgba, int &w,
                         int &h)
{''')
im = rep(im, '''    unsigned char magic[3] = {0, 0, 0};
    std::fread(magic, 1, 3, f);
    std::fclose(f);
    if (magic[0] == 0x89 && magic[1] == 'P')
        return png_decode(path, rgba, w, h);''', '''    unsigned char magic[12] = {0};
    std::fread(magic, 1, sizeof(magic), f);
    std::fclose(f);
    if (magic[0] == 0x89 && magic[1] == 'P')
        return png_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    if (!std::memcmp(magic, "RIFF", 4) && !std::memcmp(magic + 8, "WEBP", 4))
        return image_decode_ffmpeg(path, rgba, w, h); // v7.28''')
im = rep(im, '''            return false; // troppo grande per nanojpeg su console -> icona''',
         '''            return image_decode_ffmpeg(path, rgba, w, h); // v7.28: FFmpeg''')
im = rep(im, '''                    return false; // progressivo/esteso/aritmetico -> icona''',
         '''                    return image_decode_ffmpeg(path, rgba, w, h); // v7.28: progressivo -> FFmpeg''')
im = rep(im, '''        return jpeg_decode(path, rgba, w, h);
    }
    return false;
}''', '''        return jpeg_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    return false;
}''')
if '#include <cstring>' not in im:
    im = im.replace('#include <string>', '#include <cstring>\n#include <string>', 1)
save('src/psplay/image.hpp', im)
print('patch_v728_e_images: ok')
