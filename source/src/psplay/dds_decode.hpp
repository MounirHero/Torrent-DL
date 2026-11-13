// b49: PS5 key art (sce_sys/pic0.dds, pic1.dds) to RGBA - DX10 header with BC7 (the usual one), BC1, BC3, or plain
// 32-bit RGBA / BGRA; legacy DXT1 / DXT5 FourCC too. Decoded with bcdec (MIT / Unlicense, src/psplay/bcdec.h) and halved
// while the picture is wider than max_w (a 3840x2160 BC7 becomes 1920x1080, 8 MB instead of 33).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define BCDEC_IMPLEMENTATION
#include "psplay/bcdec.h"

namespace psplay
{
inline bool dds_decode_file(const std::string &path, std::vector<unsigned char> &rgba, int &w, int &h, int max_w = 1920)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 148 || n > (96L << 20)) { std::fclose(f); return false; }
    std::vector<unsigned char> d(static_cast<std::size_t>(n));
    const bool ok = std::fread(d.data(), 1, d.size(), f) == d.size();
    std::fclose(f);
    if (!ok || std::memcmp(d.data(), "DDS ", 4) != 0) return false;
    auto u32 = [&](std::size_t o) { std::uint32_t v; std::memcpy(&v, d.data() + o, 4); return v; };
    const int H = static_cast<int>(u32(12)), W = static_cast<int>(u32(16));
    const std::uint32_t fourcc = u32(84);
    std::size_t off = 128;
    int fmt = 0;   // 1 BC1, 3 BC3, 7 BC7, 32 RGBA, 33 BGRA
    if (fourcc == 0x30315844u) { const std::uint32_t dx = u32(128); off = 148;   // "DX10"
        fmt = (dx == 98 || dx == 99) ? 7 : (dx == 71 || dx == 72) ? 1 : (dx == 77 || dx == 78) ? 3 : (dx == 28 || dx == 29) ? 32 : (dx == 87 || dx == 91) ? 33 : 0; }
    else if (fourcc == 0x31545844u) fmt = 1;   // "DXT1"
    else if (fourcc == 0x35545844u) fmt = 3;   // "DXT5"
    else if (u32(88) == 32) fmt = (u32(92) == 0x00FF0000u) ? 33 : 32;   // uncompressed 32 bpp
    if (!fmt || W <= 0 || H <= 0 || W > 8192 || H > 8192) return false;
    std::vector<unsigned char> full(static_cast<std::size_t>(W) * H * 4);
    if (fmt == 32 || fmt == 33)
    {
        if (d.size() < off + full.size()) return false;
        std::memcpy(full.data(), d.data() + off, full.size());
        if (fmt == 33) for (std::size_t i = 0; i < full.size(); i += 4) std::swap(full[i], full[i + 2]);
    }
    else
    {
        const std::size_t block = fmt == 1 ? 8 : 16;
        const int bw = (W + 3) / 4, bh = (H + 3) / 4;
        if (d.size() < off + static_cast<std::size_t>(bw) * bh * block) return false;
        const unsigned char *src = d.data() + off;
        unsigned char tile[4 * 4 * 4];
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx, src += block)
            {
                if (fmt == 7) bcdec_bc7(src, tile, 16);
                else if (fmt == 3) bcdec_bc3(src, tile, 16);
                else bcdec_bc1(src, tile, 16);
                for (int y = 0; y < 4; ++y)
                {
                    const int py = by * 4 + y;
                    if (py >= H) break;
                    const int cols = std::min(4, W - bx * 4);
                    std::memcpy(&full[(static_cast<std::size_t>(py) * W + bx * 4) * 4], tile + y * 16, static_cast<std::size_t>(cols) * 4);
                }
            }
    }
    w = W; h = H;
    while (w > max_w && w >= 2 && h >= 2)
    {   // halve (2x2 average)
        const int nw = w / 2, nh = h / 2;
        std::vector<unsigned char> half(static_cast<std::size_t>(nw) * nh * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int k = 0; k < 4; ++k)
                {
                    const std::size_t a = (static_cast<std::size_t>(2 * y) * w + 2 * x) * 4 + k, b = a + static_cast<std::size_t>(w) * 4;
                    half[(static_cast<std::size_t>(y) * nw + x) * 4 + k] = static_cast<unsigned char>((full[a] + full[a + 4] + full[b] + full[b + 4] + 2) / 4);
                }
        full.swap(half);
        w = nw; h = nh;
    }
    for (std::size_t i = 3; i < full.size(); i += 4) full[i] = 255;   // key art is opaque
    rgba.swap(full);
    return true;
}
} // namespace psplay
