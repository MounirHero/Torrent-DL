/* ppweb_image.c — decode PNG / JPEG / WebP bytes to RGBA for the ppweb container. Uses the libs already in the pacbrew
 * sysroot (libpng, libjpeg/turbojpeg, libwebp). *rgba is malloc'd (caller frees); returns 1 on success. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <turbojpeg.h>
#include <png.h>
#include <webp/decode.h>
#include <math.h>
#include <stdio.h>
/* b49: SVG (logos, icons, illustrations - most sites draw them as SVG) through nanosvg (zlib licence, tools/ppweb/src) */
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvg.h"
#include "nanosvgrast.h"

static int decode_jpeg(const unsigned char *d, int n, unsigned char **out, int *w, int *h) {
    tjhandle tj = tjInitDecompress();
    if (!tj) return 0;
    int jw = 0, jh = 0, sub = 0, cs = 0;
    if (tjDecompressHeader3(tj, d, n, &jw, &jh, &sub, &cs) != 0) { tjDestroy(tj); return 0; }
    unsigned char *rgba = (unsigned char *)malloc((size_t)jw * jh * 4);
    if (!rgba) { tjDestroy(tj); return 0; }
    if (tjDecompress2(tj, d, n, rgba, jw, 0, jh, TJPF_RGBA, TJFLAG_FASTDCT) != 0) { free(rgba); tjDestroy(tj); return 0; }
    tjDestroy(tj);
    *out = rgba; *w = jw; *h = jh; return 1;
}

struct png_src { const unsigned char *d; int n, pos; };
static void png_read(png_structp p, png_bytep out, png_size_t len) {
    struct png_src *s = (struct png_src *)png_get_io_ptr(p);
    if (s->pos + (int)len > s->n) len = s->n - s->pos;
    memcpy(out, s->d + s->pos, len); s->pos += len;
}
static int decode_png(const unsigned char *d, int n, unsigned char **out, int *w, int *h) {
    if (n < 8 || png_sig_cmp(d, 0, 8)) return 0;
    png_structp p = png_create_read_struct(PNG_LIBPNG_VER_STRING, 0, 0, 0);
    if (!p) return 0;
    png_infop info = png_create_info_struct(p);
    if (!info) { png_destroy_read_struct(&p, 0, 0); return 0; }
    if (setjmp(png_jmpbuf(p))) { png_destroy_read_struct(&p, &info, 0); return 0; }
    struct png_src s = { d, n, 0 };
    png_set_read_fn(p, &s, png_read);
    png_read_info(p, info);
    int pw = png_get_image_width(p, info), ph = png_get_image_height(p, info);
    int ct = png_get_color_type(p, info), bd = png_get_bit_depth(p, info);
    if (bd == 16) png_set_strip_16(p);
    if (ct == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(p);
    if (ct == PNG_COLOR_TYPE_GRAY && bd < 8) png_set_expand_gray_1_2_4_to_8(p);
    if (png_get_valid(p, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(p);
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(p);
    if (!(ct & PNG_COLOR_MASK_ALPHA)) png_set_filler(p, 0xFF, PNG_FILLER_AFTER);
    png_read_update_info(p, info);
    unsigned char *rgba = (unsigned char *)malloc((size_t)pw * ph * 4);
    if (!rgba) { png_destroy_read_struct(&p, &info, 0); return 0; }
    png_bytep *rows = (png_bytep *)malloc(sizeof(png_bytep) * ph);
    for (int y = 0; y < ph; y++) rows[y] = rgba + (size_t)y * pw * 4;
    png_read_image(p, rows);
    free(rows);
    png_destroy_read_struct(&p, &info, 0);
    *out = rgba; *w = pw; *h = ph; return 1;
}
static int decode_webp(const unsigned char *d, int n, unsigned char **out, int *w, int *h) {
    int ww = 0, hh = 0;
    if (!WebPGetInfo(d, n, &ww, &hh)) return 0;
    uint8_t *rgba = WebPDecodeRGBA(d, n, &ww, &hh);
    if (!rgba) return 0;
    unsigned char *m = (unsigned char *)malloc((size_t)ww * hh * 4);
    if (!m) { WebPFree(rgba); return 0; }
    memcpy(m, rgba, (size_t)ww * hh * 4);
    WebPFree(rgba);
    *out = m; *w = ww; *h = hh; return 1;
}
/* an SVG document -> RGBA. The size: width / height (or the viewBox), at least 64 px on the long side so a 16 px icon
   stays sharp when the page scales it, at most 1600 */
static __thread int g_nat_w = 0, g_nat_h = 0;   /* the natural size of the last decoded image (an SVG is rastered larger) - b51: per thread, pictures decode in parallel */
void ppweb_last_natural(int *w, int *h) { *w = g_nat_w; *h = g_nat_h; }
static int decode_svg(const unsigned char *d, int n, unsigned char **out, int *w, int *h) {
    char *txt = (char *)malloc((size_t)n + 1);
    if (!txt) return 0;
    memcpy(txt, d, (size_t)n); txt[n] = 0;
    NSVGimage *img = nsvgParse(txt, "px", 96.0f);   /* nsvgParse modifies the text */
    free(txt);
    if (!img) return 0;
    float iw = img->width > 0 ? img->width : 0, ih = img->height > 0 ? img->height : 0;
    if (iw <= 0 || ih <= 0) { nsvgDelete(img); return 0; }
    float scale = 1.0f;
    const float lng = iw > ih ? iw : ih;
    if (lng < 64.0f) scale = 64.0f / lng;
    if (lng * scale > 1600.0f) scale = 1600.0f / lng;
    const int W = (int)ceilf(iw * scale), H = (int)ceilf(ih * scale);
    unsigned char *px = (unsigned char *)calloc((size_t)W * H, 4);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    if (!px || !r) { free(px); if (r) nsvgDeleteRasterizer(r); nsvgDelete(img); return 0; }
    nsvgRasterize(r, img, 0, 0, scale, px, W, H, W * 4);
    nsvgDeleteRasterizer(r);
    nsvgDelete(img);
    *out = px; *w = W; *h = H;
    g_nat_w = (int)ceilf(iw); g_nat_h = (int)ceilf(ih);
    return 1;
}
static int looks_svg(const unsigned char *d, int n) {
    int i = 0;
    while (i < n && i < 512 && (d[i] == ' ' || d[i] == '\t' || d[i] == '\r' || d[i] == '\n' || d[i] == 0xEF || d[i] == 0xBB || d[i] == 0xBF)) i++;
    for (int k = i; k < n - 4 && k < 2048; k++) if (d[k] == '<' && (d[k + 1] == 's' || d[k + 1] == 'S') && (d[k + 2] == 'v' || d[k + 2] == 'V') && (d[k + 3] == 'g' || d[k + 3] == 'G')) return 1;
    return 0;
}
/* b51: GIF - the first frame (icons, logos, "loading" spinners): global / local colour table, LZW, interlace,
   transparency (graphic control extension), the frame placed on the logical screen */
static int decode_gif(const unsigned char *d, int n, unsigned char **out, int *w, int *h) {
    if (n < 13) return 0;
    const int W = d[6] | (d[7] << 8), H = d[8] | (d[9] << 8);
    if (W <= 0 || H <= 0 || W > 4096 || H > 4096) return 0;
    const unsigned char flags = d[10];
    int pos = 13;
    unsigned char gct[256 * 3]; int gct_n = 0;
    if (flags & 0x80) { gct_n = 1 << ((flags & 7) + 1); if (pos + gct_n * 3 > n) return 0; memcpy(gct, d + pos, (size_t)gct_n * 3); pos += gct_n * 3; }
    int transp = -1;
    unsigned char *px = (unsigned char *)calloc((size_t)W * H, 4);
    if (!px) return 0;
    while (pos < n) {
        const unsigned char b = d[pos++];
        if (b == 0x21) {   /* extension */
            if (pos >= n) break;
            const unsigned char label = d[pos++];
            if (label == 0xF9 && pos + 5 < n && d[pos] == 4) { if (d[pos + 1] & 1) transp = d[pos + 4]; }
            while (pos < n && d[pos]) pos += d[pos] + 1;
            pos++;
            continue;
        }
        if (b != 0x2C) break;   /* 0x3B trailer, or junk */
        if (pos + 9 > n) break;
        const int fx = d[pos] | (d[pos + 1] << 8), fy = d[pos + 2] | (d[pos + 3] << 8), fw = d[pos + 4] | (d[pos + 5] << 8), fh = d[pos + 6] | (d[pos + 7] << 8);
        const unsigned char lf = d[pos + 8];
        pos += 9;
        const unsigned char *ct = gct; int ct_n = gct_n;
        unsigned char lct[256 * 3];
        if (lf & 0x80) { ct_n = 1 << ((lf & 7) + 1); if (pos + ct_n * 3 > n) break; memcpy(lct, d + pos, (size_t)ct_n * 3); pos += ct_n * 3; ct = lct; }
        const int interlace = (lf & 0x40) != 0;
        if (pos >= n) break;
        const int min_code = d[pos++];
        if (min_code < 2 || min_code > 11) break;
        /* the data sub-blocks in one buffer */
        unsigned char *lz = (unsigned char *)malloc((size_t)n);
        int lzn = 0;
        while (pos < n && d[pos]) { const int k = d[pos++]; if (pos + k > n) break; memcpy(lz + lzn, d + pos, (size_t)k); lzn += k; pos += k; }
        pos++;
        /* LZW */
        const int clear = 1 << min_code, eoi = clear + 1;
        static unsigned short prefix[4096]; static unsigned char suffix[4096], stack[4097];
        int code_size = min_code + 1, next = clear + 2, old = -1, first = 0;
        unsigned int acc = 0; int bits = 0, bp = 0, out_i = 0;
        const int total = fw * fh;
        int row = 0, pass = 0, col = 0;
        static const int start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
        int ry = 0;
        while (out_i < total) {
            while (bits < code_size && bp < lzn) { acc |= (unsigned int)lz[bp++] << bits; bits += 8; }
            if (bits < code_size) break;
            int code = (int)(acc & ((1u << code_size) - 1)); acc >>= code_size; bits -= code_size;
            if (code == clear) { code_size = min_code + 1; next = clear + 2; old = -1; continue; }
            if (code == eoi) break;
            int sp = 0, c = code;
            if (old < 0) { stack[sp++] = (unsigned char)code; first = code; }
            else {
                if (code >= next) { stack[sp++] = (unsigned char)first; c = old; }
                while (c >= clear && sp < 4096) { stack[sp++] = suffix[c]; c = prefix[c]; }
                stack[sp++] = (unsigned char)c; first = c;
                if (next < 4096) { prefix[next] = (unsigned short)old; suffix[next] = (unsigned char)first; next++; if (next == (1 << code_size) && code_size < 12) code_size++; }
            }
            old = code;
            while (sp > 0 && out_i < total) {
                const int idx = stack[--sp];
                if (!interlace) { row = out_i / fw; col = out_i % fw; ry = row; }
                else { col = out_i % fw; if (col == 0 && out_i) { row += step[pass]; while (row >= fh && pass < 3) { pass++; row = start[pass]; } } ry = row; }
                const int X = fx + col, Y = fy + ry;
                if (X < W && Y < H && idx != transp && idx < ct_n) { unsigned char *q = px + ((size_t)Y * W + X) * 4; q[0] = ct[idx * 3]; q[1] = ct[idx * 3 + 1]; q[2] = ct[idx * 3 + 2]; q[3] = 255; }
                out_i++;
            }
        }
        free(lz);
        break;   /* the first frame only */
    }
    *out = px; *w = W; *h = H;
    return 1;
}
int ppweb_decode_image(const unsigned char *data, int len, unsigned char **rgba, int *w, int *h) {
    if (!data || len < 12) return 0;
    g_nat_w = g_nat_h = 0;
    if (looks_svg(data, len)) return decode_svg(data, len, rgba, w, h);   /* b49 */
    if (data[0] == 0x89 && data[1] == 'P') return decode_png(data, len, rgba, w, h);
    if (data[0] == 0xFF && data[1] == 0xD8) return decode_jpeg(data, len, rgba, w, h);
    if (!memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4)) return decode_webp(data, len, rgba, w, h);
    if (!memcmp(data, "GIF8", 4)) return decode_gif(data, len, rgba, w, h);   /* b51: the first frame */
    return 0;
}
