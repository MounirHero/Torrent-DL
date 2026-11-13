// ppweb_canvas.cpp (b51) - <canvas> 2D drawing for the JS runtime, on Cairo (already linked by the app). The JS side
// (CanvasRenderingContext2D in runtime.js) keeps the style state and sends resolved operations here; after a change the
// pixels are published to the container as the picture "ppweb-canvas:<id>", which the <canvas> box draws.
#include <cairo/cairo.h>
#include <cairo/cairo-ft.h>   // the DejaVu faces through FreeType (no fontconfig on the console)
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" void ppweb_canvas_publish(int id, const unsigned char *rgba, int w, int h);           // container
extern "C" int ppweb_image_rgba(const char *url, const unsigned char **rgba, int *w, int *h);     // container: a loaded picture

namespace {
FT_Library g_ft = nullptr;
std::string g_font_dir;
cairo_font_face_t *g_faces[3][4] = {};   // sans / serif / mono x regular / bold / italic / bold italic
cairo_font_face_t *face_for(int kind, bool bold, bool italic) {
    static const char *names[3][4] = {{"DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "DejaVuSans-Oblique.ttf", "DejaVuSans-BoldOblique.ttf"},
                                      {"DejaVuSerif.ttf", "DejaVuSerif-Bold.ttf", "DejaVuSerif.ttf", "DejaVuSerif-Bold.ttf"},
                                      {"DejaVuSansMono.ttf", "DejaVuSansMono-Bold.ttf", "DejaVuSansMono.ttf", "DejaVuSansMono-Bold.ttf"}};
    const int st = (bold ? 1 : 0) | (italic ? 2 : 0);
    if (g_faces[kind][st]) return g_faces[kind][st];
    if (!g_ft && FT_Init_FreeType(&g_ft) != 0) return nullptr;
    FT_Face f = nullptr;
    if (FT_New_Face(g_ft, (g_font_dir + "/" + names[kind][st]).c_str(), 0, &f) != 0) return nullptr;
    g_faces[kind][st] = cairo_ft_font_face_create_for_ft_face(f, 0);
    return g_faces[kind][st];
}
struct Cv { cairo_surface_t *s = nullptr; cairo_t *c = nullptr; int w = 0, h = 0; bool dirty = false; std::vector<unsigned char> out; };
std::map<int, Cv> g_cv;
Cv *get(int id) { auto it = g_cv.find(id); return it == g_cv.end() ? nullptr : &it->second; }
void make(Cv &v, int w, int h) {
    if (v.c) cairo_destroy(v.c);
    if (v.s) cairo_surface_destroy(v.s);
    v.w = std::max(1, std::min(w, 4096)); v.h = std::max(1, std::min(h, 4096));
    v.s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, v.w, v.h);
    v.c = cairo_create(v.s);
    v.dirty = true;
}
// a fill / stroke source: "c r g b a" or a gradient "l x0 y0 x1 y1 | o r g b a | ..." / "r x0 y0 r0 x1 y1 r1 | ..."
void source(cairo_t *c, const char *spec) {
    if (!spec || !spec[0]) { cairo_set_source_rgba(c, 0, 0, 0, 1); return; }
    if (spec[0] == 'c') { double r = 0, g = 0, b = 0, a = 1; std::sscanf(spec + 1, "%lf %lf %lf %lf", &r, &g, &b, &a); cairo_set_source_rgba(c, r, g, b, a); return; }
    cairo_pattern_t *p = nullptr;
    const char *bar = std::strchr(spec, '|');
    if (spec[0] == 'l') { double x0, y0, x1, y1; if (std::sscanf(spec + 1, "%lf %lf %lf %lf", &x0, &y0, &x1, &y1) == 4) p = cairo_pattern_create_linear(x0, y0, x1, y1); }
    else if (spec[0] == 'r') { double x0, y0, r0, x1, y1, r1; if (std::sscanf(spec + 1, "%lf %lf %lf %lf %lf %lf", &x0, &y0, &r0, &x1, &y1, &r1) == 6) p = cairo_pattern_create_radial(x0, y0, r0, x1, y1, r1); }
    if (!p) { cairo_set_source_rgba(c, 0, 0, 0, 1); return; }
    while (bar) { double o, r, g, b, a; if (std::sscanf(bar + 1, "%lf %lf %lf %lf %lf", &o, &r, &g, &b, &a) == 5) cairo_pattern_add_color_stop_rgba(p, o, r, g, b, a); bar = std::strchr(bar + 1, '|'); }
    cairo_set_source(c, p);
    cairo_pattern_destroy(p);
}
}

extern "C" {
void ppcv_set_font_dir(const char *dir) { g_font_dir = dir ? dir : ""; }
// one drawing operation; returns a number for queries (measureText) or 0
double ppcv_op(int id, const char *op, const double *a, int na, const char *s1, const char *s2) {
    Cv *v = get(id);
    if (!std::strcmp(op, "size")) { Cv &n = g_cv[id]; make(n, (int)a[0], (int)a[1]); return 0; }
    if (!std::strcmp(op, "free")) { if (v) { cairo_destroy(v->c); cairo_surface_destroy(v->s); g_cv.erase(id); } return 0; }
    if (!v) return 0;
    cairo_t *c = v->c;
    const auto A = [&](int i) { return i < na ? a[i] : 0.0; };
    struct Keep { cairo_t *c; cairo_path_t *p; explicit Keep(cairo_t *cc) : c(cc), p(cairo_copy_path(cc)) {} ~Keep() { cairo_new_path(c); if (p) { if (p->status == CAIRO_STATUS_SUCCESS) cairo_append_path(c, p); cairo_path_destroy(p); } } };
    if (!std::strcmp(op, "save")) cairo_save(c);
    else if (!std::strcmp(op, "restore")) cairo_restore(c);
    else if (!std::strcmp(op, "matrix")) { cairo_matrix_t m; cairo_matrix_init(&m, A(0), A(1), A(2), A(3), A(4), A(5)); cairo_set_matrix(c, &m); }
    else if (!std::strcmp(op, "begin")) cairo_new_path(c);
    else if (!std::strcmp(op, "move")) cairo_move_to(c, A(0), A(1));
    else if (!std::strcmp(op, "line")) { if (!cairo_has_current_point(c)) cairo_move_to(c, A(0), A(1)); else cairo_line_to(c, A(0), A(1)); }
    else if (!std::strcmp(op, "bezier")) { if (!cairo_has_current_point(c)) cairo_move_to(c, A(0), A(1)); cairo_curve_to(c, A(0), A(1), A(2), A(3), A(4), A(5)); }
    else if (!std::strcmp(op, "quad")) {
        double x0 = A(0), y0 = A(1);
        if (cairo_has_current_point(c)) cairo_get_current_point(c, &x0, &y0); else cairo_move_to(c, x0, y0);
        cairo_curve_to(c, x0 + 2.0 / 3 * (A(0) - x0), y0 + 2.0 / 3 * (A(1) - y0), A(2) + 2.0 / 3 * (A(0) - A(2)), A(3) + 2.0 / 3 * (A(1) - A(3)), A(2), A(3));
    }
    else if (!std::strcmp(op, "arc")) { if (A(5) != 0) cairo_arc_negative(c, A(0), A(1), A(2), A(3), A(4)); else cairo_arc(c, A(0), A(1), A(2), A(3), A(4)); }
    else if (!std::strcmp(op, "ellipse")) {   // x y rx ry rotation a0 a1 ccw
        cairo_save(c); cairo_translate(c, A(0), A(1)); cairo_rotate(c, A(4)); cairo_scale(c, A(2) > 0 ? A(2) : 1e-6, A(3) > 0 ? A(3) : 1e-6);
        if (A(7) != 0) cairo_arc_negative(c, 0, 0, 1, A(5), A(6)); else cairo_arc(c, 0, 0, 1, A(5), A(6));
        cairo_restore(c);
    }
    else if (!std::strcmp(op, "rect")) cairo_rectangle(c, A(0), A(1), A(2), A(3));
    else if (!std::strcmp(op, "close")) cairo_close_path(c);
    else if (!std::strcmp(op, "fill")) { cairo_set_fill_rule(c, A(0) != 0 ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING); source(c, s1); cairo_fill_preserve(c); v->dirty = true; }
    else if (!std::strcmp(op, "stroke")) {   // lineWidth cap join miter dash...
        cairo_set_line_width(c, A(0) > 0 ? A(0) : 1);
        cairo_set_line_cap(c, A(1) == 1 ? CAIRO_LINE_CAP_ROUND : A(1) == 2 ? CAIRO_LINE_CAP_SQUARE : CAIRO_LINE_CAP_BUTT);
        cairo_set_line_join(c, A(2) == 1 ? CAIRO_LINE_JOIN_ROUND : A(2) == 2 ? CAIRO_LINE_JOIN_BEVEL : CAIRO_LINE_JOIN_MITER);
        cairo_set_miter_limit(c, A(3) > 0 ? A(3) : 10);
        if (na > 5) cairo_set_dash(c, a + 5, na - 5, A(4)); else cairo_set_dash(c, nullptr, 0, 0);
        source(c, s1); cairo_stroke_preserve(c); v->dirty = true;
    }
    else if (!std::strcmp(op, "clip")) { cairo_set_fill_rule(c, A(0) != 0 ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING); cairo_clip_preserve(c); }
    else if (!std::strcmp(op, "fillRect")) { Keep k(c); cairo_save(c); cairo_new_path(c); cairo_rectangle(c, A(0), A(1), A(2), A(3)); source(c, s1); cairo_fill(c); cairo_restore(c); v->dirty = true; }
    else if (!std::strcmp(op, "strokeRect")) { Keep k(c); cairo_save(c); cairo_new_path(c); cairo_rectangle(c, A(0), A(1), A(2), A(3)); cairo_set_line_width(c, A(4) > 0 ? A(4) : 1); source(c, s1); cairo_stroke(c); cairo_restore(c); v->dirty = true; }
    else if (!std::strcmp(op, "clearRect")) { Keep k(c); cairo_save(c); cairo_new_path(c); cairo_rectangle(c, A(0), A(1), A(2), A(3)); cairo_set_operator(c, CAIRO_OPERATOR_CLEAR); cairo_fill(c); cairo_restore(c); v->dirty = true; }
    else if (!std::strcmp(op, "text") || !std::strcmp(op, "measure")) {
        // a: x y px bold italic align(0 start/left,1 center,2 right/end) baseline(0 alphabetic,1 top,2 middle,3 bottom) stroke lineWidth; s1 source; s2 "family\ttext"
        const std::string fs = s2 ? s2 : "";
        const std::size_t tab = fs.find('\t');
        const std::string fam = tab == std::string::npos ? std::string("sans-serif") : fs.substr(0, tab), txt = tab == std::string::npos ? fs : fs.substr(tab + 1);
        const int kind = fam.find("mono") != std::string::npos ? 2 : fam.find("serif") != std::string::npos && fam.find("sans") == std::string::npos ? 1 : 0;
        Keep keep(c);
        cairo_save(c);
        if (cairo_font_face_t *ff = face_for(kind, A(3) != 0, A(4) != 0)) cairo_set_font_face(c, ff);
        cairo_set_font_size(c, A(2) > 0 ? A(2) : 10);
        cairo_text_extents_t te; cairo_text_extents(c, txt.c_str(), &te);
        if (op[0] == 'm') { cairo_restore(c); return te.x_advance; }
        cairo_font_extents_t fe; cairo_font_extents(c, &fe);
        double x = A(0), y = A(1);
        if (A(5) == 1) x -= te.x_advance / 2; else if (A(5) == 2) x -= te.x_advance;
        if (A(6) == 1) y += fe.ascent; else if (A(6) == 2) y += (fe.ascent - fe.descent) / 2; else if (A(6) == 3) y -= fe.descent;
        cairo_new_path(c); cairo_move_to(c, x, y);
        source(c, s1);
        if (A(7) != 0) { cairo_text_path(c, txt.c_str()); cairo_set_line_width(c, A(8) > 0 ? A(8) : 1); cairo_stroke(c); }
        else cairo_show_text(c, txt.c_str());
        cairo_restore(c);
        v->dirty = true;
    }
    else if (!std::strcmp(op, "image")) {   // sx sy sw sh dx dy dw dh alpha; s1 = the picture's url (or "ppweb-canvas:<id>")
        const unsigned char *px = nullptr; int iw = 0, ih = 0;
        std::vector<unsigned char> tmp;
        int other = 0;
        if (s1 && std::sscanf(s1, "ppweb-canvas:%d", &other) == 1) { Cv *o = get(other); if (!o) return 0; cairo_surface_flush(o->s);
            cairo_save(c); cairo_rectangle(c, A(4), A(5), A(6), A(7)); cairo_clip(c);
            cairo_translate(c, A(4), A(5)); cairo_scale(c, A(6) / (A(2) > 0 ? A(2) : 1), A(7) / (A(3) > 0 ? A(3) : 1)); cairo_set_source_surface(c, o->s, -A(0), -A(1));
            cairo_paint_with_alpha(c, na > 8 ? A(8) : 1); cairo_restore(c); v->dirty = true; return 0; }
        if (!s1 || !ppweb_image_rgba(s1, &px, &iw, &ih) || !px) return 0;
        // RGBA -> premultiplied ARGB32 for Cairo
        const int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, iw);
        tmp.resize((std::size_t)stride * ih);
        for (int y = 0; y < ih; y++) for (int x = 0; x < iw; x++) {
            const unsigned char *s = px + ((std::size_t)y * iw + x) * 4; unsigned char *d = &tmp[(std::size_t)y * stride + x * 4];
            const unsigned al = s[3]; d[0] = (unsigned char)(s[2] * al / 255); d[1] = (unsigned char)(s[1] * al / 255); d[2] = (unsigned char)(s[0] * al / 255); d[3] = (unsigned char)al;
        }
        cairo_surface_t *is = cairo_image_surface_create_for_data(tmp.data(), CAIRO_FORMAT_ARGB32, iw, ih, stride);
        const double sw = A(2) > 0 ? A(2) : iw, sh = A(3) > 0 ? A(3) : ih;
        cairo_save(c); cairo_rectangle(c, A(4), A(5), A(6), A(7)); cairo_clip(c);
        cairo_translate(c, A(4), A(5)); cairo_scale(c, A(6) / sw, A(7) / sh); cairo_set_source_surface(c, is, -A(0), -A(1));
        cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_GOOD);
        cairo_paint_with_alpha(c, na > 8 ? A(8) : 1);
        cairo_restore(c);
        cairo_surface_destroy(is);
        v->dirty = true;
    }
    else if (!std::strcmp(op, "alpha_op")) { cairo_set_operator(c, A(0) == 1 ? CAIRO_OPERATOR_DEST_OVER : A(0) == 2 ? CAIRO_OPERATOR_MULTIPLY : A(0) == 3 ? CAIRO_OPERATOR_SCREEN : A(0) == 4 ? CAIRO_OPERATOR_DEST_OUT : A(0) == 5 ? CAIRO_OPERATOR_LIGHTEN : A(0) == 6 ? CAIRO_OPERATOR_ATOP : A(0) == 7 ? CAIRO_OPERATOR_DEST_IN : A(0) == 8 ? CAIRO_OPERATOR_XOR : CAIRO_OPERATOR_OVER); }
    else if (!std::strcmp(op, "inpath")) { return cairo_in_fill(c, A(0), A(1)) ? 1 : 0; }
    return 0;
}
// the pixels of every changed canvas to the container (engine thread, before a layout / paint)
int ppcv_publish(void) {
    int n = 0;
    for (auto &e : g_cv) {
        Cv &v = e.second;
        if (!v.dirty) continue;
        v.dirty = false;
        cairo_surface_flush(v.s);
        const unsigned char *d = cairo_image_surface_get_data(v.s);
        const int stride = cairo_image_surface_get_stride(v.s);
        v.out.resize((std::size_t)v.w * v.h * 4);
        for (int y = 0; y < v.h; y++) for (int x = 0; x < v.w; x++) {   // premultiplied BGRA -> RGBA
            const unsigned char *s = d + (std::size_t)y * stride + x * 4; unsigned char *o = &v.out[((std::size_t)y * v.w + x) * 4];
            const unsigned al = s[3];
            if (al) { o[0] = (unsigned char)std::min(255u, s[2] * 255u / al); o[1] = (unsigned char)std::min(255u, s[1] * 255u / al); o[2] = (unsigned char)std::min(255u, s[0] * 255u / al); }
            else { o[0] = o[1] = o[2] = 0; }
            o[3] = (unsigned char)al;
        }
        ppweb_canvas_publish(e.first, v.out.data(), v.w, v.h);
        n++;
    }
    return n;
}
// getImageData: RGBA of a region (malloc'd, w*h*4)
unsigned char *ppcv_get_pixels(int id, int x0, int y0, int w, int h) {
    Cv *v = get(id);
    if (!v || w <= 0 || h <= 0) return nullptr;
    cairo_surface_flush(v->s);
    const unsigned char *d = cairo_image_surface_get_data(v->s); const int stride = cairo_image_surface_get_stride(v->s);
    unsigned char *o = static_cast<unsigned char *>(std::calloc((std::size_t)w * h, 4));
    if (!o) return nullptr;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int sx = x0 + x, sy = y0 + y; if (sx < 0 || sy < 0 || sx >= v->w || sy >= v->h) continue;
        const unsigned char *s = d + (std::size_t)sy * stride + sx * 4; unsigned char *p = o + ((std::size_t)y * w + x) * 4; const unsigned al = s[3];
        if (al) { p[0] = (unsigned char)std::min(255u, s[2] * 255u / al); p[1] = (unsigned char)std::min(255u, s[1] * 255u / al); p[2] = (unsigned char)std::min(255u, s[0] * 255u / al); } p[3] = (unsigned char)al;
    }
    return o;
}
void ppcv_put_pixels(int id, int x0, int y0, int w, int h, const unsigned char *rgba) {
    Cv *v = get(id);
    if (!v || !rgba) return;
    cairo_surface_flush(v->s);
    unsigned char *d = cairo_image_surface_get_data(v->s); const int stride = cairo_image_surface_get_stride(v->s);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int sx = x0 + x, sy = y0 + y; if (sx < 0 || sy < 0 || sx >= v->w || sy >= v->h) continue;
        const unsigned char *s = rgba + ((std::size_t)y * w + x) * 4; unsigned char *p = d + (std::size_t)sy * stride + sx * 4; const unsigned al = s[3];
        p[0] = (unsigned char)(s[2] * al / 255); p[1] = (unsigned char)(s[1] * al / 255); p[2] = (unsigned char)(s[0] * al / 255); p[3] = (unsigned char)al;
    }
    cairo_surface_mark_dirty(v->s);
    v->dirty = true;
}
}
