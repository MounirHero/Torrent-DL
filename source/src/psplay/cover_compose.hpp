// cover_compose.hpp — PS Play v1.005 PKG Matrix: art for PS Classics apps, pure image work (no I/O but the PNG bytes).
//   icon0 512x512: the whole cover centred on a blurred, darkened fill of itself (portrait PS2 covers keep their art)
//   pic0 1920x1080: the cover filling the screen, blurred and darkened (a background, like Sony's Classics)
//   generated (no cover anywhere): platform-coloured gradient + platform badge + the title in the app's own font
// Text uses the app's baked SDF fonts (gfx::Font) with the same coverage formula as the GL text shader:
//   alpha = clamp((sdf - 0.5) * 2 * sdf_range(size) + 0.5, 0, 1)
// PNG output: RGB, zlib (the app links the static libz), filter 0. Sony wants a 24-bit 512x512 icon0.png.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <zlib.h>

#include "gfx/font.hpp"

namespace psplay::cover {
namespace gfx = ::hui::gfx;

struct Img { int w = 0, h = 0; std::vector<std::uint8_t> px; }; // RGBA

inline Img make(int w, int h, std::uint32_t rgb)
{
    Img m; m.w = w; m.h = h; m.px.resize(static_cast<std::size_t>(w) * h * 4);
    for (std::size_t i = 0; i < m.px.size(); i += 4) { m.px[i] = rgb >> 16 & 255; m.px[i + 1] = rgb >> 8 & 255; m.px[i + 2] = rgb & 255; m.px[i + 3] = 255; }
    return m;
}
// bilinear resize (downscaling by more than 2x first halves with a box filter, so it does not alias)
inline Img resize(const Img &s, int w, int h)
{
    Img src = s;
    while (src.w >= w * 2 && src.h >= h * 2 && src.w >= 2 && src.h >= 2)
    {
        Img d; d.w = src.w / 2; d.h = src.h / 2; d.px.resize(static_cast<std::size_t>(d.w) * d.h * 4);
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x)
                for (int c = 0; c < 4; ++c)
                {
                    const auto at = [&](int xx, int yy) { return src.px[(static_cast<std::size_t>(yy) * src.w + xx) * 4 + c]; };
                    d.px[(static_cast<std::size_t>(y) * d.w + x) * 4 + c] = static_cast<std::uint8_t>((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
                }
        src = std::move(d);
    }
    Img d; d.w = w; d.h = h; d.px.resize(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
    {
        const float fy = std::clamp((y + 0.5f) * src.h / h - 0.5f, 0.0f, static_cast<float>(src.h - 1));
        const int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, src.h - 1); const float ty = fy - y0;
        for (int x = 0; x < w; ++x)
        {
            const float fx = std::clamp((x + 0.5f) * src.w / w - 0.5f, 0.0f, static_cast<float>(src.w - 1));
            const int x0 = static_cast<int>(fx), x1 = std::min(x0 + 1, src.w - 1); const float tx = fx - x0;
            for (int c = 0; c < 4; ++c)
            {
                const auto at = [&](int xx, int yy) { return static_cast<float>(src.px[(static_cast<std::size_t>(yy) * src.w + xx) * 4 + c]); };
                const float v = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                d.px[(static_cast<std::size_t>(y) * w + x) * 4 + c] = static_cast<std::uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    return d;
}
// cheap strong blur: shrink a lot, grow back (bilinear)
inline Img blur(const Img &s, int factor) { return resize(resize(s, std::max(1, s.w / factor), std::max(1, s.h / factor)), s.w, s.h); }
inline void darken(Img &m, float k) { for (std::size_t i = 0; i < m.px.size(); i += 4) for (int c = 0; c < 3; ++c) m.px[i + c] = static_cast<std::uint8_t>(m.px[i + c] * k); }
inline void blit(Img &dst, const Img &src, int ox, int oy)
{
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x)
        {
            const int dx = ox + x, dy = oy + y;
            if (dx < 0 || dy < 0 || dx >= dst.w || dy >= dst.h) continue;
            const std::uint8_t *s = &src.px[(static_cast<std::size_t>(y) * src.w + x) * 4];
            std::uint8_t *d = &dst.px[(static_cast<std::size_t>(dy) * dst.w + dx) * 4];
            const int a = s[3];
            for (int c = 0; c < 3; ++c) d[c] = static_cast<std::uint8_t>((s[c] * a + d[c] * (255 - a) + 127) / 255);
        }
}
// cover scaled to FILL w x h (cropped), or to FIT inside it (whole)
inline Img fill(const Img &s, int w, int h)
{
    const float k = std::max(static_cast<float>(w) / s.w, static_cast<float>(h) / s.h);
    const int sw = std::max(1, static_cast<int>(std::lround(s.w * k))), sh = std::max(1, static_cast<int>(std::lround(s.h * k)));
    Img r = resize(s, sw, sh), out = make(w, h, 0);
    blit(out, r, (w - sw) / 2, (h - sh) / 2);
    return out;
}
inline Img fit(const Img &s, int w, int h)
{
    const float k = std::min(static_cast<float>(w) / s.w, static_cast<float>(h) / s.h);
    return resize(s, std::max(1, static_cast<int>(std::lround(s.w * k))), std::max(1, static_cast<int>(std::lround(s.h * k))));
}
inline Img icon_from_cover(const Img &cover)
{
    Img bg = fill(cover, 512, 512);
    bg = blur(bg, 16); darken(bg, 0.45f);
    const Img fg = fit(cover, 472, 472);
    blit(bg, fg, (512 - fg.w) / 2, (512 - fg.h) / 2);
    return bg;
}
inline Img background_from(const Img &art)
{
    Img bg = fill(art, 1920, 1080);
    bg = blur(bg, 24); darken(bg, 0.5f);
    return bg;
}
// ---- text through the app's SDF font, same coverage as the GL text shader ----
inline void text(Img &dst, const gfx::Font &f, const std::string &s, float x, float y, float size, std::uint32_t rgb, gfx::Align al)
{
    std::vector<gfx::GlyphQuad> q;
    f.layout(s, x, y, size, al, q);
    const auto &atlas = f.atlas(); const int aw = f.atlas_width(), ah = f.atlas_height();
    const float range = f.sdf_range(size);
    for (const gfx::GlyphQuad &g : q)
    {
        const int x0 = static_cast<int>(std::floor(g.x0)), x1 = static_cast<int>(std::ceil(g.x1)), y0 = static_cast<int>(std::floor(g.y0)), y1 = static_cast<int>(std::ceil(g.y1));
        for (int py = std::max(0, y0); py < std::min(dst.h, y1); ++py)
            for (int px = std::max(0, x0); px < std::min(dst.w, x1); ++px)
            {
                const float tx = (px + 0.5f - g.x0) / (g.x1 - g.x0), ty = (py + 0.5f - g.y0) / (g.y1 - g.y0);
                if (tx < 0 || tx > 1 || ty < 0 || ty > 1) continue;
                const float u = (g.u0 + (g.u1 - g.u0) * tx) * aw - 0.5f, v = (g.v0 + (g.v1 - g.v0) * ty) * ah - 0.5f;
                const int ux = std::clamp(static_cast<int>(std::floor(u)), 0, aw - 1), vy = std::clamp(static_cast<int>(std::floor(v)), 0, ah - 1);
                const int ux1 = std::min(ux + 1, aw - 1), vy1 = std::min(vy + 1, ah - 1);
                const float fu = std::clamp(u - ux, 0.0f, 1.0f), fv = std::clamp(v - vy, 0.0f, 1.0f);
                const auto at = [&](int xx, int yy) { return atlas[static_cast<std::size_t>(yy) * aw + xx] / 255.0f; };
                const float sdf = (at(ux, vy) * (1 - fu) + at(ux1, vy) * fu) * (1 - fv) + (at(ux, vy1) * (1 - fu) + at(ux1, vy1) * fu) * fv;
                const float a = std::clamp((sdf - 0.5f) * 2.0f * range + 0.5f, 0.0f, 1.0f);
                if (a <= 0) continue;
                std::uint8_t *d = &dst.px[(static_cast<std::size_t>(py) * dst.w + px) * 4];
                const std::uint8_t c[3] = {static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8), static_cast<std::uint8_t>(rgb)};
                for (int k = 0; k < 3; ++k) d[k] = static_cast<std::uint8_t>(c[k] * a + d[k] * (1 - a) + 0.5f);
            }
    }
}
// platform colours (PS1 grey-blue, PS2 deep blue, PSP graphite)
inline void palette(int platform, std::uint32_t &top, std::uint32_t &bottom, std::uint32_t &accent)
{
    if (platform == 1) { top = 0x3a4a63; bottom = 0x121820; accent = 0xd9dde4; }
    else if (platform == 2) { top = 0x1d3f9e; bottom = 0x060d26; accent = 0x9ec3ff; }
    else { top = 0x3b3f46; bottom = 0x0c0d10; accent = 0xe6e6e6; }
}
inline Img gradient(int w, int h, std::uint32_t top, std::uint32_t bottom)
{
    Img m = make(w, h, 0);
    for (int y = 0; y < h; ++y)
    {
        const float t = static_cast<float>(y) / std::max(1, h - 1);
        for (int x = 0; x < w; ++x)
        {
            const float g = t * 0.85f + 0.15f * static_cast<float>(x) / std::max(1, w - 1);   // a slight diagonal
            std::uint8_t *d = &m.px[(static_cast<std::size_t>(y) * w + x) * 4];
            for (int c = 0; c < 3; ++c)
            {
                const float a = static_cast<float>(top >> (16 - 8 * c) & 255), b = static_cast<float>(bottom >> (16 - 8 * c) & 255);
                d[c] = static_cast<std::uint8_t>(a + (b - a) * g + 0.5f);
            }
        }
    }
    return m;
}
inline Img generated_icon(int platform, const std::string &title, const std::string &serial, const gfx::Font *title_font, const gfx::Font *badge_font)
{
    std::uint32_t top, bottom, acc; palette(platform, top, bottom, acc);
    Img m = gradient(512, 512, top, bottom);
    const char *badge = platform == 1 ? "PS1" : platform == 2 ? "PS2" : "PSP";
    if (badge_font) text(m, *badge_font, badge, 40, 120, 104, acc, gfx::Align::left);
    if (title_font)
    {
        std::vector<std::string> lines = title_font->wrap(title, 54, 440);
        if (lines.size() > 4) { lines.resize(4); lines[3] = title_font->fit(lines[3] + " ...", 54, 440); }
        float y = 470 - 62.0f * static_cast<float>(lines.size() - 1) - 48;
        for (const std::string &l : lines) { text(m, *title_font, l, 40, y, 54, 0xffffff, gfx::Align::left); y += 62; }
        text(m, *title_font, serial, 40, 488, 26, acc, gfx::Align::left);
    }
    return m;
}
inline Img generated_background(int platform)
{
    std::uint32_t top, bottom, acc; palette(platform, top, bottom, acc);
    return gradient(1920, 1080, top, bottom);
}
// ---- PNG (RGB, filter 0) ----
inline std::string png(const Img &m)
{
    std::string raw; raw.reserve(static_cast<std::size_t>(m.h) * (m.w * 3 + 1));
    for (int y = 0; y < m.h; ++y)
    {
        raw.push_back(0);
        for (int x = 0; x < m.w; ++x) { const std::uint8_t *p = &m.px[(static_cast<std::size_t>(y) * m.w + x) * 4]; raw.append(reinterpret_cast<const char *>(p), 3); }
    }
    uLongf zn = compressBound(static_cast<uLong>(raw.size()));
    std::string z(zn, '\0');
    if (compress2(reinterpret_cast<Bytef *>(&z[0]), &zn, reinterpret_cast<const Bytef *>(raw.data()), static_cast<uLong>(raw.size()), 6) != Z_OK) return {};
    z.resize(zn);
    std::string out("\x89PNG\r\n\x1a\n", 8);
    const auto chunk = [&](const char *type, const std::string &data) {
        const std::uint32_t n = static_cast<std::uint32_t>(data.size());
        const char len[4] = {static_cast<char>(n >> 24), static_cast<char>(n >> 16), static_cast<char>(n >> 8), static_cast<char>(n)};
        out.append(len, 4);
        std::string body = std::string(type, 4) + data;
        out += body;
        const std::uint32_t crc = static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size())));
        const char c[4] = {static_cast<char>(crc >> 24), static_cast<char>(crc >> 16), static_cast<char>(crc >> 8), static_cast<char>(crc)};
        out.append(c, 4);
    };
    std::string ihdr(13, '\0');
    ihdr[0] = static_cast<char>(m.w >> 24); ihdr[1] = static_cast<char>(m.w >> 16); ihdr[2] = static_cast<char>(m.w >> 8); ihdr[3] = static_cast<char>(m.w);
    ihdr[4] = static_cast<char>(m.h >> 24); ihdr[5] = static_cast<char>(m.h >> 16); ihdr[6] = static_cast<char>(m.h >> 8); ihdr[7] = static_cast<char>(m.h);
    ihdr[8] = 8; ihdr[9] = 2;   // 8-bit RGB
    chunk("IHDR", ihdr); chunk("IDAT", z); chunk("IEND", std::string());
    return out;
}

} // namespace psplay::cover
