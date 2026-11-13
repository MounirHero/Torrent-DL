#include "resources.hpp"
#include <png.h>
#include <jpeglib.h>
#include <webp/decode.h>
#include <gif_lib.h>
#include <csetjmp>
#include <cstring>
#include <cstdlib>
#include <cmath>

namespace ppe {

// ---------------------------------------------------------------- URLs
static std::string remove_dots(const std::string &path) {
    std::vector<std::string> out; size_t i = 0;
    const bool abs = !path.empty() && path[0] == '/';
    std::string seg;
    while (i <= path.size()) {
        if (i == path.size() || path[i] == '/') {
            if (seg == "..") { if (!out.empty()) out.pop_back(); }
            else if (seg != "." && !(seg.empty() && i < path.size())) out.push_back(seg);
            else if (seg.empty() && i == path.size()) out.push_back("");
            seg.clear();
        } else seg += path[i];
        ++i;
    }
    std::string r = abs ? "/" : "";
    for (size_t k = 0; k < out.size(); ++k) { r += out[k]; if (k + 1 < out.size()) r += "/"; }
    if ((seg == "." || seg == "..") && !r.empty() && r.back() != '/') r += "/";
    return r;
}
std::string resolve_url(const std::string &base, const std::string &ref0) {
    std::string ref = ref0;
    while (!ref.empty() && (ref[0] == ' ' || ref[0] == '\t' || ref[0] == '\n')) ref.erase(0, 1);
    while (!ref.empty() && (ref.back() == ' ' || ref.back() == '\t' || ref.back() == '\n')) ref.pop_back();
    // an absolute reference (scheme:)
    size_t c = ref.find(':');
    if (c != std::string::npos && c > 0) { bool scheme = true; for (size_t k = 0; k < c; ++k) if (!(isalnum(static_cast<unsigned char>(ref[k])) || ref[k] == '+' || ref[k] == '-' || ref[k] == '.')) scheme = false; if (scheme) return ref; }
    if (base.empty()) return ref;
    const size_t bc = base.find(':');
    const std::string scheme = bc == std::string::npos ? "" : base.substr(0, bc);
    std::string rest = bc == std::string::npos ? base : base.substr(bc + 1);
    std::string authority, path = rest, query;
    if (rest.rfind("//", 0) == 0) { size_t sl = rest.find('/', 2); authority = rest.substr(2, sl == std::string::npos ? std::string::npos : sl - 2); path = sl == std::string::npos ? "/" : rest.substr(sl); }
    { size_t q = path.find_first_of("?#"); if (q != std::string::npos) path = path.substr(0, q); }
    if (ref.empty()) return base.substr(0, base.find('#'));
    if (ref.rfind("//", 0) == 0) return scheme + ":" + ref;
    if (ref[0] == '#' || ref[0] == '?') { std::string b = base; size_t h = b.find(ref[0] == '#' ? '#' : '?'); if (h != std::string::npos) b = b.substr(0, h); if (ref[0] == '?') { size_t hh = b.find('#'); if (hh != std::string::npos) b = b.substr(0, hh); } return b + ref; }
    std::string rq; { size_t q = ref.find_first_of("?#"); if (q != std::string::npos) { rq = ref.substr(q); ref = ref.substr(0, q); } }
    std::string np;
    if (ref[0] == '/') np = remove_dots(ref);
    else { size_t sl = path.rfind('/'); np = remove_dots((sl == std::string::npos ? std::string("/") : path.substr(0, sl + 1)) + ref); }
    return scheme + ":" + (authority.empty() && scheme != "file" ? "" : "//" + authority) + np + rq;
}

// ---------------------------------------------------------------- decoding
static uint32_t premul(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 255) return 0xff000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | b;
    return (uint32_t(a) << 24) | (uint32_t(r * a / 255) << 16) | (uint32_t(g * a / 255) << 8) | uint32_t(b * a / 255);
}
static bool from_rgba(const uint8_t *rgba, int w, int h, Image &out) {
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
    out.w = w; out.h = h; out.px.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.px.size(); ++i) out.px[i] = premul(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]);
    return true;
}
static bool png(const std::string &b, Image &out) {
    png_image img; memset(&img, 0, sizeof img); img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, b.data(), b.size())) return false;
    img.format = PNG_FORMAT_RGBA;
    std::vector<uint8_t> buf(PNG_IMAGE_SIZE(img));
    if (!png_image_finish_read(&img, nullptr, buf.data(), 0, nullptr)) { png_image_free(&img); return false; }
    return from_rgba(buf.data(), static_cast<int>(img.width), static_cast<int>(img.height), out);
}
struct JErr { jpeg_error_mgr mgr; jmp_buf jb; };
static void jexit(j_common_ptr c) { longjmp(reinterpret_cast<JErr *>(c->err)->jb, 1); }
static bool jpeg(const std::string &b, Image &out) {
    jpeg_decompress_struct c; JErr e; c.err = jpeg_std_error(&e.mgr); e.mgr.error_exit = jexit;
    if (setjmp(e.jb)) { jpeg_destroy_decompress(&c); return false; }
    jpeg_create_decompress(&c);
    jpeg_mem_src(&c, reinterpret_cast<const unsigned char *>(b.data()), static_cast<unsigned long>(b.size()));
    if (jpeg_read_header(&c, TRUE) != JPEG_HEADER_OK) { jpeg_destroy_decompress(&c); return false; }
    c.out_color_space = JCS_EXT_RGBA;
    jpeg_start_decompress(&c);
    const int w = static_cast<int>(c.output_width), h = static_cast<int>(c.output_height);
    std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
    while (c.output_scanline < c.output_height) { unsigned char *row = &buf[static_cast<size_t>(c.output_scanline) * w * 4]; jpeg_read_scanlines(&c, &row, 1); }
    jpeg_finish_decompress(&c); jpeg_destroy_decompress(&c);
    return from_rgba(buf.data(), w, h, out);
}
static bool webp(const std::string &b, Image &out) {
    int w = 0, h = 0;
    uint8_t *p = WebPDecodeRGBA(reinterpret_cast<const uint8_t *>(b.data()), b.size(), &w, &h);
    if (!p) return false;
    const bool ok = from_rgba(p, w, h, out); WebPFree(p); return ok;
}
struct GifMem { const std::string *b; size_t pos; };
static int gif_read(GifFileType *g, GifByteType *buf, int n) { GifMem *m = static_cast<GifMem *>(g->UserData); const size_t k = std::min(static_cast<size_t>(n), m->b->size() - m->pos); memcpy(buf, m->b->data() + m->pos, k); m->pos += k; return static_cast<int>(k); }
static bool gif(const std::string &b, Image &out) {
    GifMem m{&b, 0}; int err = 0;
    GifFileType *g = DGifOpen(&m, gif_read, &err);
    if (!g) return false;
    if (DGifSlurp(g) != GIF_OK || g->ImageCount < 1) { DGifCloseFile(g, &err); return false; }
    const int w = g->SWidth, h = g->SHeight;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4, 0);
    SavedImage &si = g->SavedImages[0];
    ColorMapObject *cm = si.ImageDesc.ColorMap ? si.ImageDesc.ColorMap : g->SColorMap;
    int transp = -1;
    for (int k = 0; k < si.ExtensionBlockCount; ++k) { GraphicsControlBlock gcb; if (si.ExtensionBlocks[k].Function == GRAPHICS_EXT_FUNC_CODE && DGifExtensionToGCB(si.ExtensionBlocks[k].ByteCount, si.ExtensionBlocks[k].Bytes, &gcb) == GIF_OK) transp = gcb.TransparentColor; }
    for (int y = 0; y < si.ImageDesc.Height; ++y) for (int x = 0; x < si.ImageDesc.Width; ++x) {
        const int X = x + si.ImageDesc.Left, Y = y + si.ImageDesc.Top; if (X >= w || Y >= h || !cm) continue;
        const int idx = si.RasterBits[y * si.ImageDesc.Width + x]; if (idx == transp || idx >= cm->ColorCount) continue;
        uint8_t *p = &rgba[(static_cast<size_t>(Y) * w + X) * 4]; p[0] = cm->Colors[idx].Red; p[1] = cm->Colors[idx].Green; p[2] = cm->Colors[idx].Blue; p[3] = 255;
    }
    DGifCloseFile(g, &err);
    return from_rgba(rgba.data(), w, h, out);
}
static bool svg_file(const std::string &b, Image &out) {
    size_t s = b.find("<svg"); if (s == std::string::npos) return false;
    out.vector_svg = true; out.svg_source = b.substr(s);
    // the intrinsic size: width / height attributes, else the viewBox, else 300 x 150
    const size_t e = out.svg_source.find('>');
    const std::string tag = out.svg_source.substr(0, e);
    auto attr = [&](const char *n) -> double { std::string k = std::string(" ") + n + "=\""; size_t p = tag.find(k); if (p == std::string::npos) { k[k.size() - 1] = '\''; p = tag.find(k); } if (p == std::string::npos) return -1; char *en = nullptr; const double v = strtod(tag.c_str() + p + k.size(), &en); if (en && *en == '%') return -1; return v; };
    double w = attr("width"), h = attr("height");
    size_t vb = tag.find("viewBox=\""); double bw = 0, bh = 0;
    if (vb != std::string::npos) { double x, y; sscanf(tag.c_str() + vb + 9, "%lf%*[ ,]%lf%*[ ,]%lf%*[ ,]%lf", &x, &y, &bw, &bh); }
    if (w < 0 && h < 0) { if (bw > 0) { w = bw; h = bh; } else { w = 300; h = 150; } }
    else if (w < 0) w = bh > 0 ? h * bw / bh : h; else if (h < 0) h = bw > 0 ? w * bh / bw : w;
    out.svg_w = w; out.svg_h = h; out.w = static_cast<int>(std::ceil(w)); out.h = static_cast<int>(std::ceil(h));
    return true;
}
bool decode_image(const std::string &b, Image &out) {
    if (b.size() < 8) return false;
    const unsigned char *u = reinterpret_cast<const unsigned char *>(b.data());
    if (u[0] == 0x89 && u[1] == 'P') return png(b, out);
    if (u[0] == 0xFF && u[1] == 0xD8) return jpeg(b, out);
    if (b.compare(0, 4, "RIFF") == 0 && b.size() > 12 && b.compare(8, 4, "WEBP") == 0) return webp(b, out);
    if (b.compare(0, 3, "GIF") == 0) return gif(b, out);
    if (b.find("<svg") != std::string::npos) return svg_file(b, out);
    return false;   // AVIF and others: not yet
}
ImagePtr Resources::image(const std::string &url) {
    auto it = images_.find(url);
    if (it != images_.end()) return it->second;
    ImagePtr r;
    std::string bytes;
    if (fetch && fetch(url, bytes)) { auto im = std::make_shared<Image>(); if (decode_image(bytes, *im)) r = im; }
    images_[url] = r;
    return r;
}

} // namespace ppe
