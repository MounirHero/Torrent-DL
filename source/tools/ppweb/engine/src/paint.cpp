#include "paint.hpp"
#include "svg_paint.hpp"
#include "html_parser.hpp"
#include <cairo.h>
#include <cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <functional>

namespace ppe { namespace paint {
using namespace layout; using namespace css;

namespace {
const CValue &V(const Box *b, const char *name) { static std::map<std::string, int> ids; auto it = ids.find(name); int id = it == ids.end() ? (ids[name] = prop_id(name)) : it->second; return b->style->v[static_cast<size_t>(id)]; }
std::string kw(const Box *b, const char *n) { const CValue &v = V(b, n); return v.type == CValue::Keyword ? v.kw : v.type == CValue::Raw ? v.raw : std::string(); }
bool rgba(const Box *b, const CValue &c, double out[4]) {
    if (c.type != CValue::ColorV) return false;
    double cur[4]; const CValue &col = V(b, "color"); color_to_srgba(col.color, cur);
    color_to_srgba(c.color, out, cur);
    return out[3] > 0;
}
void set(cairo_t *cr, const double c[4]) { cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3]); }
double radius_of(const Box *b, const char *corner, const Rect &r) {
    const CValue &v = V(b, corner);
    if (v.type != CValue::Raw) return 0;
    const std::string &s = v.raw;
    char *end = nullptr; const double x = strtod(s.c_str(), &end);
    if (end && *end == '%') return std::min(r.w, r.h) * x / 100;
    return std::max(0.0, x);
}
void rounded(cairo_t *cr, double x, double y, double w, double h, double r[4]) {   // tl tr br bl
    const double m = std::min(w, h) / 2;
    for (int k = 0; k < 4; ++k) r[k] = std::min(r[k], m);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r[1], y + r[1], r[1], -M_PI / 2, 0);
    cairo_arc(cr, x + w - r[2], y + h - r[2], r[2], 0, M_PI / 2);
    cairo_arc(cr, x + r[3], y + h - r[3], r[3], M_PI / 2, M_PI);
    cairo_arc(cr, x + r[0], y + r[0], r[0], M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}
void radii(const Box *b, const Rect &r, double out[4]) {
    out[0] = radius_of(b, "border-top-left-radius", r); out[1] = radius_of(b, "border-top-right-radius", r);
    out[2] = radius_of(b, "border-bottom-right-radius", r); out[3] = radius_of(b, "border-bottom-left-radius", r);
}
const LayoutTree *g_tree = nullptr;
void background_layers(cairo_t *cr, const Box *b, const Rect &r, const double bw[4], const double rad[4], bool round);
void background_and_border(cairo_t *cr, const Box *b, const Rect &r, const double bw0[4]) {
    // collapsed table borders: a cell draws each of its lines whole, centred on its edge (the table draws none)
    double bwv[4] = {bw0[0], bw0[1], bw0[2], bw0[3]};
    const double *bw = bwv;
    Rect rr0 = r;
    if (b->bover && b->table) { for (int k = 0; k < 4; ++k) bwv[k] = 0; }
    else if (b->bover) { for (int k = 0; k < 4; ++k) bwv[k] = 2 * b->bo[k]; rr0 = Rect{r.x - b->bo[3], r.y - b->bo[0], r.w + b->bo[1] + b->bo[3], r.h + b->bo[0] + b->bo[2]}; }
    const Rect &rb = rr0;
    double rad[4]; radii(b, r, rad);
    const bool round = rad[0] > 0 || rad[1] > 0 || rad[2] > 0 || rad[3] > 0;
    double bg[4];
    if (rgba(b, V(b, "background-color"), bg)) {
        set(cr, bg);
        if (round) { double rr[4] = {rad[0], rad[1], rad[2], rad[3]}; rounded(cr, r.x, r.y, r.w, r.h, rr); cairo_fill(cr); }
        else { cairo_rectangle(cr, r.x, r.y, r.w, r.h); cairo_fill(cr); }
    }
    background_layers(cr, b, r, bw0, rad, round);
    static const char *const sides[4] = {"top", "right", "bottom", "left"};
    double col[4][4]; std::string st[4]; bool any = false;
    for (int k = 0; k < 4; ++k) {
        st[k] = kw(b, (std::string("border-") + sides[k] + "-style").c_str());
        if (bw[k] <= 0 || st[k] == "none" || st[k] == "hidden" || !rgba(b, V(b, (std::string("border-") + sides[k] + "-color").c_str()), col[k])) { st[k] = "none"; continue; }
        any = true;
        // inset / outset / groove / ridge: the classic two-tone shading
        double shade = 1;
        if (st[k] == "inset" || st[k] == "groove") shade = (k == 0 || k == 3) ? 0.6 : 1.0;
        if (st[k] == "outset" || st[k] == "ridge") shade = (k == 0 || k == 3) ? 1.0 : 0.6;
        for (int q = 0; q < 3; ++q) col[k][q] *= shade;
    }
    if (!any) return;
    // a uniform solid border with rounded corners: one stroked path
    bool uniform = true;
    for (int k = 1; k < 4; ++k) if (st[k] != st[0] || bw[k] != bw[0] || col[k][0] != col[0][0] || col[k][1] != col[0][1] || col[k][2] != col[0][2] || col[k][3] != col[0][3]) uniform = false;
    if (round && uniform && st[0] != "none") {
        set(cr, col[0]); cairo_set_line_width(cr, bw[0]);
        double rr[4]; for (int k = 0; k < 4; ++k) rr[k] = std::max(0.0, rad[k] - bw[0] / 2);
        rounded(cr, r.x + bw[0] / 2, r.y + bw[0] / 2, r.w - bw[0], r.h - bw[0], rr); cairo_stroke(cr);
        return;
    }
    const double x0 = rb.x, y0 = rb.y, x1 = rb.x + rb.w, y1 = rb.y + rb.h;
    for (int k = 0; k < 4; ++k) {
        if (st[k] == "none") continue;
        set(cr, col[k]);
        if (st[k] == "dashed" || st[k] == "dotted") {
            const double w = bw[k];
            cairo_set_line_width(cr, w);
            double d[2] = {st[k] == "dotted" ? w : 3 * w, st[k] == "dotted" ? w : 3 * w};
            cairo_set_dash(cr, d, 2, 0);
            if (k == 0) { cairo_move_to(cr, x0, y0 + w / 2); cairo_line_to(cr, x1, y0 + w / 2); }
            if (k == 1) { cairo_move_to(cr, x1 - w / 2, y0); cairo_line_to(cr, x1 - w / 2, y1); }
            if (k == 2) { cairo_move_to(cr, x0, y1 - w / 2); cairo_line_to(cr, x1, y1 - w / 2); }
            if (k == 3) { cairo_move_to(cr, x0 + w / 2, y0); cairo_line_to(cr, x0 + w / 2, y1); }
            cairo_stroke(cr); cairo_set_dash(cr, nullptr, 0, 0);
            continue;
        }
        // a trapezoid per side (the corners meet on the diagonal)
        auto quad = [&](double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy) { cairo_move_to(cr, ax, ay); cairo_line_to(cr, bx, by); cairo_line_to(cr, cx, cy); cairo_line_to(cr, dx, dy); cairo_close_path(cr); cairo_fill(cr); };
        const double t = bw[0], rgt = bw[1], btm = bw[2], lft = bw[3];
        if (st[k] == "double" && bw[k] >= 3) {
            const double third = bw[k] / 3;
            double nbw[4] = {0, 0, 0, 0}; (void)nbw;
            if (k == 0) { cairo_rectangle(cr, x0, y0, rb.w, third); cairo_rectangle(cr, x0 + lft * 2 / 3, y0 + 2 * third, r.w - (lft + rgt) * 2 / 3, third); }
            if (k == 2) { cairo_rectangle(cr, x0, y1 - third, r.w, third); cairo_rectangle(cr, x0 + lft * 2 / 3, y1 - 3 * third, r.w - (lft + rgt) * 2 / 3, third); }
            if (k == 3) { cairo_rectangle(cr, x0, y0, third, r.h); cairo_rectangle(cr, x0 + 2 * third, y0 + t * 2 / 3, third, r.h - (t + btm) * 2 / 3); }
            if (k == 1) { cairo_rectangle(cr, x1 - third, y0, third, r.h); cairo_rectangle(cr, x1 - 3 * third, y0 + t * 2 / 3, third, r.h - (t + btm) * 2 / 3); }
            cairo_fill(cr);
            continue;
        }
        if (k == 0) quad(x0, y0, x1, y0, x1 - rgt, y0 + t, x0 + lft, y0 + t);
        if (k == 1) quad(x1, y0, x1, y1, x1 - rgt, y1 - btm, x1 - rgt, y0 + t);
        if (k == 2) quad(x1, y1, x0, y1, x0 + lft, y1 - btm, x1 - rgt, y1 - btm);
        if (k == 3) quad(x0, y1, x0, y0, x0 + lft, y0 + t, x0 + lft, y1 - btm);
    }
}

// ---------------------------------------------------------------- images and backgrounds
std::map<const Image *, cairo_surface_t *> g_surfaces;
std::map<const Image *, Document *> g_svgdocs;
cairo_surface_t *surface_of(const Image &im) {
    auto it = g_surfaces.find(&im); if (it != g_surfaces.end()) return it->second;
    cairo_surface_t *s = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char *>(const_cast<uint32_t *>(im.px.data())), CAIRO_FORMAT_ARGB32, im.w, im.h, im.w * 4);
    g_surfaces[&im] = s; return s;
}
const Element *svg_root(const Image &im) {
    Document *d = nullptr;
    auto it = g_svgdocs.find(&im);
    if (it != g_svgdocs.end()) d = it->second;
    else { d = new Document(); d->ref(); TreeBuilder tb(d, true); tb.parse("<!DOCTYPE html><body>" + im.svg_source); g_svgdocs[&im] = d; }
    std::function<const Element *(const Node *)> find = [&](const Node *n) -> const Element * { for (const Node *c = n->first_child; c; c = c->next) { if (!c->is_element()) continue; const Element *e = c->as_element(); if (e->ns == NS::SVG && e->local_name == "svg") return e; if (const Element *r = find(c)) return r; } return nullptr; };
    return find(d);
}
// draws the whole image scaled into (x, y, w, h)
void draw_image(cairo_t *cr, const Image &im, double x, double y, double w, double h) {
    if (w <= 0 || h <= 0) return;
    if (im.vector_svg) { if (const Element *e = svg_root(im)) { const double black[4] = {0, 0, 0, 1}; paint_svg(cr, e, x, y, w, h, black); } return; }
    if (im.w <= 0 || im.h <= 0) return;
    cairo_save(cr);
    cairo_translate(cr, x, y); cairo_scale(cr, w / im.w, h / im.h);
    cairo_set_source_surface(cr, surface_of(im), 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_rectangle(cr, 0, 0, im.w, im.h); cairo_fill(cr);
    cairo_restore(cr);
}
std::vector<std::string> split_top(const std::string &s, char sep) {
    std::vector<std::string> out; std::string cur; int depth = 0; bool q = false; char qc = 0;
    for (char c : s) {
        if (q) { cur += c; if (c == qc) q = false; continue; }
        if (c == '"' || c == '\'') { q = true; qc = c; cur += c; continue; }
        if (c == '(') ++depth; else if (c == ')') --depth;
        if (c == sep && depth == 0) { out.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    out.push_back(cur);
    for (auto &x : out) { size_t a = x.find_first_not_of(" \t\n"), b = x.find_last_not_of(" \t\n"); x = a == std::string::npos ? "" : x.substr(a, b - a + 1); }
    return out;
}
// a length or percentage of a basis; keywords for positions
double lenpct(const std::string &v, double basis, double fs, bool *ok = nullptr) {
    char *e = nullptr; const double x = strtod(v.c_str(), &e);
    if (ok) *ok = e != v.c_str();
    if (e == v.c_str()) return 0;
    std::string u(e);
    if (u == "%") return basis * x / 100;
    if (u == "em") return x * fs; if (u == "rem") return x * 16;
    return x;
}
double pos_value(const std::string &v, double room, double fs) {
    if (v == "left" || v == "top") return 0; if (v == "right" || v == "bottom") return room; if (v == "center") return room / 2;
    // "right 10px" style offsets
    auto parts = split_top(v, ' ');
    if (parts.size() == 2) { const double off = lenpct(parts[1], room, fs); if (parts[0] == "right" || parts[0] == "bottom") return room - off; return off; }
    return lenpct(v, room, fs);
}
bool gradient(cairo_t *cr, const Box *b, const std::string &g, double x, double y, double w, double h) {
    const size_t op = g.find('('); if (op == std::string::npos || g.back() != ')') return false;
    std::string fn = g.substr(0, op); for (auto &c : fn) c = static_cast<char>(tolower(c));
    if (fn.rfind("-webkit-", 0) == 0) fn = fn.substr(8);
    const bool linear = fn == "linear-gradient" || fn == "repeating-linear-gradient";
    const bool radial = fn == "radial-gradient" || fn == "repeating-radial-gradient";
    if (!linear && !radial) return false;
    auto args = split_top(g.substr(op + 1, g.size() - op - 2), ',');
    if (args.empty()) return false;
    double angle = 180; size_t first = 0;
    cairo_pattern_t *pat = nullptr;
    if (linear) {
        const std::string a0 = args[0];
        if (a0.rfind("to ", 0) == 0) {
            const bool t = a0.find("top") != std::string::npos, bt = a0.find("bottom") != std::string::npos, l = a0.find("left") != std::string::npos, r = a0.find("right") != std::string::npos;
            if (t && !l && !r) angle = 0; else if (bt && !l && !r) angle = 180; else if (r && !t && !bt) angle = 90; else if (l && !t && !bt) angle = 270;
            else { const double d = std::atan2(w, h) * 180 / M_PI; angle = t ? (r ? d : 360 - d) : (r ? 180 - d : 180 + d); }
            first = 1;
        } else { char *e = nullptr; const double v = strtod(a0.c_str(), &e); std::string u(e); if (e != a0.c_str() && (u == "deg" || u == "turn" || u == "rad" || u == "grad")) { angle = u == "turn" ? v * 360 : u == "rad" ? v * 180 / M_PI : u == "grad" ? v * 0.9 : v; first = 1; } }
        const double ar = angle * M_PI / 180, len = std::fabs(w * std::sin(ar)) + std::fabs(h * std::cos(ar));
        const double cx = x + w / 2, cy = y + h / 2, dx = std::sin(ar) * len / 2, dy = -std::cos(ar) * len / 2;
        pat = cairo_pattern_create_linear(cx - dx, cy - dy, cx + dx, cy + dy);
    } else {
        // radial: the shape / size / position prelude is approximated by a farthest-corner ellipse at the center
        const std::string a0 = args[0];
        if (a0.find("circle") != std::string::npos || a0.find("ellipse") != std::string::npos || a0.find(" at ") != std::string::npos || a0.rfind("at ", 0) == 0 || a0.find("closest") != std::string::npos || a0.find("farthest") != std::string::npos) first = 1;
        pat = cairo_pattern_create_radial(0, 0, 0, 0, 0, 1);
        cairo_matrix_t m; const double rx = w / 2 * std::sqrt(2.0), ry = h / 2 * std::sqrt(2.0);
        cairo_matrix_init_scale(&m, 1 / std::max(rx, 0.01), 1 / std::max(ry, 0.01)); cairo_matrix_translate(&m, -(x + w / 2), -(y + h / 2));
        cairo_pattern_set_matrix(pat, &m);
    }
    // color stops: positions default evenly between their neighbours (CSS Images 3 3.4.3)
    struct Stop { double c[4]; double pos; bool has; };
    std::vector<Stop> st;
    const double fs = V(b, "font-size").len.px, line = linear ? (std::fabs(w * std::sin(angle * M_PI / 180)) + std::fabs(h * std::cos(angle * M_PI / 180))) : std::max(w, h);
    for (size_t k = first; k < args.size(); ++k) {
        auto toks = split_top(args[k], ' ');
        if (toks.empty() || toks[0].empty()) continue;
        Color col; if (!parse_color(toks[0], col)) continue;
        double cur[4]; color_to_srgba(V(b, "color").color, cur);
        Stop s1; color_to_srgba(col, s1.c, cur); s1.has = false; s1.pos = 0;
        if (toks.size() > 1) { bool ok; const double p = lenpct(toks[1], line, fs, &ok); if (ok) { s1.pos = p / std::max(line, 0.01); s1.has = true; } }
        st.push_back(s1);
        if (toks.size() > 2) { bool ok; const double p2 = lenpct(toks[2], line, fs, &ok); if (ok) { Stop s2 = s1; s2.pos = p2 / std::max(line, 0.01); s2.has = true; st.push_back(s2); } }
    }
    if (st.empty()) { cairo_pattern_destroy(pat); return false; }
    if (!st.front().has) { st.front().pos = 0; st.front().has = true; }
    if (!st.back().has) { st.back().pos = 1; st.back().has = true; }
    for (size_t k = 1; k < st.size(); ++k) if (st[k].has && st[k].pos < st[k - 1].pos) st[k].pos = st[k - 1].pos;
    for (size_t k = 1; k + 1 < st.size(); ++k) if (!st[k].has) { size_t j = k; while (!st[j].has) ++j; const double a = st[k - 1].pos, bpos = st[j].pos; for (size_t q = k; q < j; ++q) { st[q].pos = a + (bpos - a) * static_cast<double>(q - k + 1) / static_cast<double>(j - k + 1); st[q].has = true; } }
    for (auto &x : st) cairo_pattern_add_color_stop_rgba(pat, x.pos, x.c[0], x.c[1], x.c[2], x.c[3]);
    cairo_set_source(cr, pat); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr);
    cairo_pattern_destroy(pat);
    return true;
}

void background_layers(cairo_t *cr, const Box *b, const Rect &r, const double bw[4], const double rad[4], bool round) {
    const CValue &bi = V(b, "background-image");
    if (bi.type != CValue::Raw || bi.raw == "none" || bi.raw.empty()) return;
    auto layers = split_top(bi.raw, ',');
    auto list = [&](const char *prop) { const CValue &v = V(b, prop); return split_top(v.type == CValue::Raw ? v.raw : v.kw, ','); };
    auto sizes = list("background-size"), px = list("background-position-x"), py = list("background-position-y"), reps = list("background-repeat"), clips = list("background-clip"), origins = list("background-origin");
    auto at = [](const std::vector<std::string> &l, size_t i, const char *d) { return l.empty() ? std::string(d) : l[i % l.size()]; };
    const double fs = V(b, "font-size").len.px;
    for (size_t li = layers.size(); li-- > 0;) {
        const std::string &L = layers[li];
        if (L == "none" || L.empty()) continue;
        // the painting area (background-clip) and the positioning area (background-origin)
        const std::string clip = at(clips, li, "border-box"), origin = at(origins, li, "padding-box");
        auto inset = [&](const std::string &box) { Rect q = r; if (box == "padding-box" || box == "content-box") { q.x += bw[3]; q.y += bw[0]; q.w -= bw[1] + bw[3]; q.h -= bw[0] + bw[2]; }
            if (box == "content-box") { q.x += b->p[3]; q.y += b->p[0]; q.w -= b->p[1] + b->p[3]; q.h -= b->p[0] + b->p[2]; } return q; };
        const Rect pa = inset(clip), oa = inset(origin);
        cairo_save(cr);
        if (round && clip == "border-box") { double rr[4] = {rad[0], rad[1], rad[2], rad[3]}; rounded(cr, pa.x, pa.y, pa.w, pa.h, rr); }
        else cairo_rectangle(cr, pa.x, pa.y, pa.w, pa.h);
        cairo_clip(cr);
        if (L.rfind("url(", 0) != 0) { gradient(cr, b, L, oa.x, oa.y, oa.w, oa.h); cairo_restore(cr); continue; }
        std::string url = L.substr(4, L.size() - 5);
        if (!url.empty() && (url[0] == '"' || url[0] == '\'')) url = url.substr(1, url.size() - 2);
        ImagePtr im = g_tree && g_tree->image_url ? g_tree->image_url(url) : nullptr;
        if (!im) { cairo_restore(cr); continue; }
        const double iw = im->vector_svg ? im->svg_w : im->w, ih = im->vector_svg ? im->svg_h : im->h;
        if (iw <= 0 || ih <= 0) { cairo_restore(cr); continue; }
        // background-size
        double tw = iw, th = ih;
        const std::string sz = at(sizes, li, "auto");
        if (sz == "cover" || sz == "contain") { const double sc = sz == "cover" ? std::max(oa.w / iw, oa.h / ih) : std::min(oa.w / iw, oa.h / ih); tw = iw * sc; th = ih * sc; }
        else { auto p2 = split_top(sz, ' '); const std::string a = p2.size() > 0 ? p2[0] : "auto", c = p2.size() > 1 ? p2[1] : "auto";
            const bool aa = a == "auto", ca = c == "auto";
            if (!aa) tw = lenpct(a, oa.w, fs); if (!ca) th = lenpct(c, oa.h, fs);
            if (!aa && ca) th = tw * ih / iw; else if (aa && !ca) tw = th * iw / ih; }
        if (tw <= 0 || th <= 0) { cairo_restore(cr); continue; }
        const double ox = oa.x + pos_value(at(px, li, "0%"), oa.w - tw, fs), oy = oa.y + pos_value(at(py, li, "0%"), oa.h - th, fs);
        std::string rp = at(reps, li, "repeat");
        bool rx = true, ry = true;
        if (rp == "no-repeat") rx = ry = false; else if (rp == "repeat-x") ry = false; else if (rp == "repeat-y") rx = false;
        else { auto p2 = split_top(rp, ' '); if (p2.size() == 2) { rx = p2[0] != "no-repeat"; ry = p2[1] != "no-repeat"; } }
        double x0 = ox, y0 = oy;
        if (rx) while (x0 > pa.x) x0 -= tw;
        if (ry) while (y0 > pa.y) y0 -= th;
        int guard = 0;
        for (double yy = y0; (ry ? yy < pa.y + pa.h : yy == y0) && guard < 4000; yy += th)
            for (double xx = x0; (rx ? xx < pa.x + pa.w : xx == x0) && guard < 4000; xx += tw, ++guard) draw_image(cr, *im, xx, yy, tw, th);
        cairo_restore(cr);
    }
}
FontPtr font_of(const Box *b) {
    const CValue &fam = V(b, "font-family");
    const std::string st = V(b, "font-style").raw;
    const bool italic = st.find("italic") != std::string::npos || st.find("oblique") != std::string::npos;
    return FontManager::get().font(fam.type == CValue::Raw ? fam.raw : std::string("serif"), V(b, "font-weight").num, italic, V(b, "font-size").len.px);
}
std::map<void *, cairo_font_face_t *> g_faces;
void text(cairo_t *cr, const Box *container, const Box::TextRun &run) {
    const Box *o = run.owner;
    if (kw(o, "visibility") == "hidden") return;
    FontPtr f = font_of(o);
    auto &fm = FontManager::get();
    FT_Face face = static_cast<FT_Face>(fm.ft_face(f));
    if (!face) return;
    cairo_font_face_t *cf = g_faces[face];
    if (!cf) { cf = cairo_ft_font_face_create_for_ft_face(face, FT_LOAD_DEFAULT); g_faces[face] = cf; }
    std::vector<FontManager::Glyph> gl; fm.glyphs(f, run.text, gl);
    std::vector<cairo_glyph_t> cg; for (auto &g : gl) cg.push_back({g.id, run.x + g.x, run.y + g.y});
    double c[4]; color_to_srgba(V(o, "color").color, c);
    set(cr, c);
    cairo_set_font_face(cr, cf);
    cairo_set_font_size(cr, fm.size(f));
    cairo_show_glyphs(cr, cg.data(), static_cast<int>(cg.size()));
    // text decorations propagate from the inline ancestors and the block
    bool under = false, through = false, over = false;
    for (const Box *x = o; x; x = x->parent) {
        const std::string d = kw(x, "text-decoration-line");
        if (d.find("underline") != std::string::npos) under = true;
        if (d.find("line-through") != std::string::npos) through = true;
        if (d.find("overline") != std::string::npos) over = true;
        if (x == container) break;
    }
    if (under || through || over) {
        double w = 0; for (auto &g : gl) (void)g; ShapedRun sr; fm.shape(f, run.text, sr); w = sr.width;
        const double size = fm.size(f), th = std::max(1.0, std::round(size / 16));
        const FontMetrics m = fm.metrics(f);
        if (under) { cairo_rectangle(cr, run.x, std::round(run.y + std::max(1.0, size * 0.08)), w, th); cairo_fill(cr); }
        if (through) { cairo_rectangle(cr, run.x, std::round(run.y - m.x_height / 2), w, th); cairo_fill(cr); }
        if (over) { cairo_rectangle(cr, run.x, std::round(run.y - m.ascent), w, th); cairo_fill(cr); }
    }
}
// ---- transforms (CSS Transforms 1 / 2: the 2D functions, the individual properties, transform-origin)
double tlen(const ComponentValue &cv, const Box *b, double basis) {
    NumericValue n; LengthPct l; UnitContext u; u.font_size = V(b, "font-size").len.px; u.root_font_size = 16;
    if (!parse_numeric(cv, n, PctAs::Length)) return 0;
    if (n.type.is_number()) { double x; compute_number(n, u, x); return x; }
    if (!compute_length(n, u, l)) return 0;
    return l.resolve(basis);
}
double tangle(const ComponentValue &cv) {
    NumericValue n; UnitContext u; double d = 0;
    if (parse_numeric(cv, n, PctAs::None) && compute_angle_deg(n, u, d)) return d * M_PI / 180;
    return 0;
}
std::vector<const ComponentValue *> fargs(const ComponentValue &f) { std::vector<const ComponentValue *> o; for (auto &x : f.values) if (!(x.kind == ComponentValue::Preserved && (x.token.type == css::Token::Whitespace || x.token.type == css::Token::Comma))) o.push_back(&x); return o; }
bool box_transform(const Box *b, cairo_matrix_t &m) {
    cairo_matrix_init_identity(&m);
    bool any = false;
    const Rect &r = b->rect;
    auto apply_list = [&](const std::string &raw) {
        if (raw.empty() || raw == "none") return;
        const std::u32string src = decode_utf8(raw); Parser p(tokenize(src));
        for (const auto &f : p.parse_component_value_list()) {
            if (f.kind != ComponentValue::Func) continue;
            std::string fn = f.token.value; for (auto &c : fn) c = static_cast<char>(tolower(c));
            auto a = fargs(f);
            cairo_matrix_t t; cairo_matrix_init_identity(&t);
            if (fn == "translate" || fn == "translate3d") cairo_matrix_init_translate(&t, a.size() > 0 ? tlen(*a[0], b, r.w) : 0, a.size() > 1 ? tlen(*a[1], b, r.h) : 0);
            else if (fn == "translatex") cairo_matrix_init_translate(&t, a.size() ? tlen(*a[0], b, r.w) : 0, 0);
            else if (fn == "translatey") cairo_matrix_init_translate(&t, 0, a.size() ? tlen(*a[0], b, r.h) : 0);
            else if (fn == "scale" || fn == "scale3d") { const double sx = a.size() ? tlen(*a[0], b, 1) : 1; cairo_matrix_init_scale(&t, sx, a.size() > 1 ? tlen(*a[1], b, 1) : sx); }
            else if (fn == "scalex") cairo_matrix_init_scale(&t, a.size() ? tlen(*a[0], b, 1) : 1, 1);
            else if (fn == "scaley") cairo_matrix_init_scale(&t, 1, a.size() ? tlen(*a[0], b, 1) : 1);
            else if (fn == "rotate" || fn == "rotatez") cairo_matrix_init_rotate(&t, a.size() ? tangle(*a[0]) : 0);
            else if (fn == "skew" || fn == "skewx" || fn == "skewy") { const double ax = (fn != "skewy" && a.size()) ? std::tan(tangle(*a[0])) : 0, ay = fn == "skewy" ? (a.size() ? std::tan(tangle(*a[0])) : 0) : (a.size() > 1 ? std::tan(tangle(*a[1])) : 0); cairo_matrix_init(&t, 1, ay, ax, 1, 0, 0); }
            else if (fn == "matrix" && a.size() == 6) cairo_matrix_init(&t, tlen(*a[0], b, 1), tlen(*a[1], b, 1), tlen(*a[2], b, 1), tlen(*a[3], b, 1), tlen(*a[4], b, 1), tlen(*a[5], b, 1));
            else if (fn == "matrix3d" && a.size() == 16) cairo_matrix_init(&t, tlen(*a[0], b, 1), tlen(*a[1], b, 1), tlen(*a[4], b, 1), tlen(*a[5], b, 1), tlen(*a[12], b, 1), tlen(*a[13], b, 1));
            else continue;
            cairo_matrix_multiply(&m, &t, &m);
            any = true;
        }
    };
    // the individual properties come first (translate, rotate, scale), then transform
    auto prop_list = [&](const char *name, const char *fn) { const CValue &v = V(b, name); if (v.type == CValue::Raw && v.raw != "none") apply_list(std::string(fn) + "(" + v.raw + ")"); };
    prop_list("translate", "translate"); prop_list("rotate", "rotate"); prop_list("scale", "scale");
    { const CValue &v = V(b, "transform"); if (v.type == CValue::Raw) apply_list(v.raw); }
    if (!any) return false;
    // around transform-origin (default 50% 50%)
    double ox = r.w / 2, oy = r.h / 2;
    { const CValue &v = V(b, "transform-origin");
      if (v.type == CValue::Raw) { const std::u32string src = decode_utf8(v.raw); Parser p(tokenize(src)); int k = 0;
        for (const auto &cv : p.parse_component_value_list()) { if (cv.kind == ComponentValue::Preserved && cv.token.type == css::Token::Whitespace) continue;
            std::string id = cv.kind == ComponentValue::Preserved && cv.token.type == css::Token::Ident ? cv.token.value : std::string();
            if (id == "left") { ox = 0; ++k; continue; } if (id == "right") { ox = r.w; ++k; continue; } if (id == "top") { oy = 0; ++k; continue; } if (id == "bottom") { oy = r.h; ++k; continue; } if (id == "center") { ++k; continue; }
            if (k == 0) ox = tlen(cv, b, r.w); else if (k == 1) oy = tlen(cv, b, r.h); ++k; } } }
    cairo_matrix_t pre, post; cairo_matrix_init_translate(&pre, -(r.x + ox), -(r.y + oy)); cairo_matrix_init_translate(&post, r.x + ox, r.y + oy);
    cairo_matrix_t out; cairo_matrix_multiply(&out, &pre, &m); cairo_matrix_multiply(&out, &out, &post);
    m = out;
    return true;
}
// clip (positioned boxes) and clip-path basic shapes
bool box_clip(cairo_t *cr, const Box *b) {
    const Rect &r = b->rect;
    const std::string pos = kw(b, "position");
    const CValue &c = V(b, "clip");
    bool clipped = false;
    if ((pos == "absolute" || pos == "fixed") && c.type == CValue::Raw && c.raw.rfind("rect(", 0) == 0) {
        const std::u32string src = decode_utf8(c.raw); Parser p(tokenize(src)); auto l = p.parse_component_value_list();
        if (!l.empty() && l[0].kind == ComponentValue::Func) { auto a = fargs(l[0]);
            if (a.size() == 4) { auto val = [&](const ComponentValue *x, double dflt) { return (x->kind == ComponentValue::Preserved && x->token.type == css::Token::Ident) ? dflt : tlen(*x, b, 0); };
                const double t = val(a[0], 0), rr = val(a[1], r.w), bb = val(a[2], r.h), ll = val(a[3], 0);
                cairo_rectangle(cr, r.x + ll, r.y + t, std::max(0.0, rr - ll), std::max(0.0, bb - t)); cairo_clip(cr); clipped = true; } } }
    const CValue &cp = V(b, "clip-path");
    if (cp.type == CValue::Raw && cp.raw != "none") {
        const std::u32string src = decode_utf8(cp.raw); Parser p(tokenize(src));
        for (const auto &f : p.parse_component_value_list()) {
            if (f.kind != ComponentValue::Func) continue;
            std::string fn = f.token.value; for (auto &ch : fn) ch = static_cast<char>(tolower(ch));
            auto a = fargs(f);
            if (fn == "inset") { std::vector<double> v; for (auto *x : a) { if (x->kind == ComponentValue::Preserved && x->token.type == css::Token::Ident) break; v.push_back(tlen(*x, b, v.size() % 2 ? r.w : r.h)); }
                if (v.empty()) continue; const double t = v[0], rr = v.size() > 1 ? v[1] : t, bb = v.size() > 2 ? v[2] : t, ll = v.size() > 3 ? v[3] : rr;
                cairo_rectangle(cr, r.x + ll, r.y + t, std::max(0.0, r.w - ll - rr), std::max(0.0, r.h - t - bb)); cairo_clip(cr); clipped = true; }
            else if (fn == "circle" || fn == "ellipse") { const double rad = a.size() && !(a[0]->kind == ComponentValue::Preserved && a[0]->token.type == css::Token::Ident) ? tlen(*a[0], b, std::sqrt(r.w * r.w + r.h * r.h) / std::sqrt(2.0)) : std::min(r.w, r.h) / 2;
                cairo_new_sub_path(cr); cairo_arc(cr, r.x + r.w / 2, r.y + r.h / 2, rad, 0, 2 * M_PI); cairo_clip(cr); clipped = true; }
            else if (fn == "polygon") { std::vector<double> v; for (auto *x : a) { if (x->kind == ComponentValue::Preserved && x->token.type == css::Token::Ident) continue; v.push_back(tlen(*x, b, v.size() % 2 ? r.h : r.w)); }
                for (size_t k = 0; k + 1 < v.size(); k += 2) { if (k == 0) cairo_move_to(cr, r.x + v[k], r.y + v[k + 1]); else cairo_line_to(cr, r.x + v[k], r.y + v[k + 1]); }
                if (v.size() >= 6) { cairo_close_path(cr); cairo_clip(cr); clipped = true; } else cairo_new_path(cr); }
        }
    }
    return clipped;
}
bool clip_box_ellipsis(const Box *owner, const Box *b) {
    if (!owner || !owner->el || !owner->style || b->runs.empty()) return false;
    const CValue &to = V(owner, "text-overflow");
    const std::string tov = to.type == CValue::Raw ? to.raw : to.kw;
    if (tov.find("ellipsis") == std::string::npos) return false;
    const std::string ox = kw(owner, "overflow-x");
    return ox == "hidden" || ox == "clip" || ox == "scroll" || ox == "auto";
}
struct Painter {
    cairo_t *cr;
    std::vector<std::pair<long, const Box *>> positioned;   // (unused: kept for the root's list)
    bool painting_positioned = false;
    // stacking: a positioned or transformed box collects its positioned descendants and paints them, ordered by
    // z-index (tree order within a level), while its own transform / clip are still in effect
    std::vector<std::vector<std::pair<long, const Box *>> *> ctx;
    static bool is_positioned(const Box *b) { if (!b->el) return false; const std::string p = b->style->v[static_cast<size_t>(prop_id("position"))].kw; return p != "static"; }
    static long zindex(const Box *b) { const CValue &z = b->style->v[static_cast<size_t>(prop_id("z-index"))]; return z.type == CValue::Number ? static_cast<long>(z.num) : 0; }
    void inline_boxes(const Box *b) {
        for (const Box *k : b->kids) {
            if (k->kind != Box::Inline) continue;
            if (is_positioned(k) && !painting_positioned) { /* painted with its stacking level below */ }
            for (const Rect &fr : k->frags) background_and_border(cr, k, fr, k->b);
            inline_boxes(k);
        }
    }
    void atomics_in_inlines(const Box *b, int depth) {
        for (const Box *k : b->kids) {
            if (k->kind == Box::Inline) { atomics_in_inlines(k, depth); continue; }
            if (k->kind == Box::Text || k->kind == Box::LineBreak) continue;
            box(k, depth + 1);
        }
    }
    void marker(const Box *b) {
        if (kw(b, "display").find("list-item") == std::string::npos) return;
        const std::string type = kw(b, "list-style-type");
        if (type == "none") return;
        // the first line's baseline: the first text run in the item
        const Box::TextRun *first = nullptr;
        std::function<void(const Box *)> find = [&](const Box *x) { if (first) return; if (!x->runs.empty()) { first = &x->runs[0]; return; } for (const Box *k : x->kids) find(k); };
        find(b);
        const double fs = V(b, "font-size").len.px;
        const double cx = b->rect.x + b->b[3] + b->p[3];
        const double base = first ? first->y : b->rect.y + fs;
        double c[4]; color_to_srgba(V(b, "color").color, c); set(cr, c);
        if (type == "disc" || type == "circle" || type == "square") {
            const double r = fs * 0.18, mx = cx - fs * 0.6, my = base - fs * 0.3;
            if (type == "square") { cairo_rectangle(cr, mx - r, my - r, 2 * r, 2 * r); cairo_fill(cr); }
            else { cairo_arc(cr, mx, my, r, 0, 2 * M_PI); if (type == "circle") { cairo_set_line_width(cr, 1); cairo_stroke(cr); } else cairo_fill(cr); }
            return;
        }
        // decimal (and the other counters drawn as numbers for now)
        long idx = 1;
        if (b->parent) { long start = 1; if (b->parent->el && b->parent->el->attr("start")) start = strtol(b->parent->el->attr("start")->c_str(), nullptr, 10); idx = start;
            for (const Box *s : b->parent->kids) { if (s == b) break; if (s->style && kw(s, "display").find("list-item") != std::string::npos) ++idx; } }
        const std::string label = std::to_string(idx) + ". ";
        FontPtr f = font_of(b);
        auto &fm = FontManager::get();
        const double w = fm.measure(f, label);
        Box::TextRun run{cx - w, base, label, b};
        text(cr, b, run);
    }
    void box(const Box *b, int depth) {
        if (is_positioned(b) && !painting_positioned && depth > 0 && !ctx.empty()) { ctx.back()->push_back({zindex(b), b}); return; }
        const bool saved = painting_positioned; painting_positioned = false;
        std::vector<std::pair<long, const Box *>> local;
        const bool context = depth == 0 || is_positioned(b) || (b->el && b->style && ((V(b, "transform").type == CValue::Raw && V(b, "transform").raw != "none") || (V(b, "opacity").type == CValue::Number && V(b, "opacity").num < 1)));
        if (context) ctx.push_back(&local);
        const bool visible = !b->el || kw(b, "visibility") != "hidden";
        const CValue &op = b->style ? V(b, "opacity") : CValue();
        const bool group = b->el && op.type == CValue::Number && op.num < 1;
        cairo_matrix_t tm; const bool transformed = b->el && b->style && box_transform(b, tm);
        if (getenv("PPE_PAINT_DEBUG") && b->el && b->el->attr("data-testid") && *b->el->attr("data-testid") == "cellInnerDiv")
            fprintf(stderr, "cell rect %.1f,%.1f %.1fx%.1f transformed %d dy %.1f transform='%s'\n", b->rect.x, b->rect.y, b->rect.w, b->rect.h, transformed, transformed ? tm.y0 : 0.0, V(b, "transform").raw.c_str());
        if (transformed || b->el) cairo_save(cr);
        if (transformed) cairo_transform(cr, &tm);
        if (b->el && b->style) box_clip(cr, b);
        if (group) cairo_push_group(cr);
        if (b->el && visible && b->kind != Box::Inline && b->kind != Box::Text && b->kind != Box::LineBreak) background_and_border(cr, b, b->rect, b->b);
        if (b->el && visible) marker(b);
        if (b->el && visible && b->kind == Box::Replaced && b->image) {
            const Image &im = *b->image;
            const double cx = b->rect.x + b->b[3] + b->p[3], cy = b->rect.y + b->b[0] + b->p[0], cw = b->rect.w - b->b[1] - b->b[3] - b->p[1] - b->p[3], chh = b->rect.h - b->b[0] - b->b[2] - b->p[0] - b->p[2];
            const double iw = im.vector_svg ? im.svg_w : im.w, ih = im.vector_svg ? im.svg_h : im.h;
            double dw = cw, dh = chh;
            const std::string fit = kw(b, "object-fit");
            if (iw > 0 && ih > 0 && fit != "fill" && !fit.empty()) {
                double sc = 1;
                if (fit == "contain") sc = std::min(cw / iw, chh / ih); else if (fit == "cover") sc = std::max(cw / iw, chh / ih);
                else if (fit == "none") sc = 1; else if (fit == "scale-down") sc = std::min(1.0, std::min(cw / iw, chh / ih));
                dw = iw * sc; dh = ih * sc;
            }
            const CValue &opv = V(b, "object-position"); auto op = split_top(opv.type == CValue::Raw ? opv.raw : std::string("50% 50%"), ' ');
            const double fs = V(b, "font-size").len.px;
            const double ox = cx + pos_value(op.size() > 0 ? op[0] : "50%", cw - dw, fs), oy = cy + pos_value(op.size() > 1 ? op[1] : "50%", chh - dh, fs);
            cairo_save(cr);
            {   // replaced content is clipped to the content box, with the border radius (CSS Backgrounds 5.3)
                double rad[4]; radii(b, b->rect, rad);
                if (rad[0] > 0 || rad[1] > 0 || rad[2] > 0 || rad[3] > 0) {
                    double ir[4]; for (int k = 0; k < 4; ++k) ir[k] = std::max(0.0, rad[k] - std::max(b->b[0] + b->p[0], b->b[3] + b->p[3]));
                    rounded(cr, cx, cy, cw, chh, ir);
                } else cairo_rectangle(cr, cx, cy, cw, chh);
                cairo_clip(cr);
            }
            draw_image(cr, im, ox, oy, dw, dh); cairo_restore(cr);
        }
        if (b->el && visible && b->kind == Box::Replaced && b->el->ns == NS::SVG && b->el->local_name == "svg") {
            double cur[4]; color_to_srgba(V(b, "color").color, cur);
            SvgCss sc{kw(b, "fill"), kw(b, "stroke"), kw(b, "stroke-width"), kw(b, "fill-opacity"), kw(b, "stroke-opacity"), kw(b, "fill-rule")};
            // the cascade's fill wins over the presentation attribute only when an author rule set it (the attribute is a hint)
            if (b->el->attr("fill") && sc.fill == "black") sc.fill.clear();
            paint_svg(cr, b->el, b->rect.x + b->b[3] + b->p[3], b->rect.y + b->b[0] + b->p[0], b->rect.w - b->b[1] - b->b[3] - b->p[1] - b->p[3], b->rect.h - b->b[0] - b->b[2] - b->p[0] - b->p[2], cur, &sc);
        }
        if (b->el && visible && b->kind == Box::Replaced && (b->el->is_html("input") || b->el->is_html("textarea"))) {
            const std::string *val = b->el->attr("value"); const std::string *ph = b->el->attr("placeholder");
            std::string t; bool placeholder = false;
            if (val && !val->empty()) t = *val; else if (ph) { t = *ph; placeholder = true; }
            const std::string type = b->el->attr("type") ? *b->el->attr("type") : std::string("text");
            if (!t.empty() && type != "checkbox" && type != "radio" && type != "hidden") {
                FontPtr f = font_of(b); const FontMetrics m = FontManager::get().metrics(f);
                const double ch = b->rect.h - b->b[0] - b->b[2] - b->p[0] - b->p[2];
                const double base = b->rect.y + b->b[0] + b->p[0] + (ch - (m.ascent + m.descent)) / 2 + m.ascent;
                cairo_save(cr); cairo_rectangle(cr, b->rect.x + b->b[3], b->rect.y + b->b[0], b->rect.w - b->b[1] - b->b[3], b->rect.h - b->b[0] - b->b[2]); cairo_clip(cr);
                Box::TextRun run{b->rect.x + b->b[3] + b->p[3], base, t, b};
                if (placeholder) { cairo_push_group(cr); text(cr, b, run); cairo_pop_group_to_source(cr); cairo_paint_with_alpha(cr, 0.45); }
                else text(cr, b, run);
                cairo_restore(cr);
            }
        }
        const std::string ox = b->el ? kw(b, "overflow-x") : std::string("visible");
        const bool clip = ox == "hidden" || ox == "clip" || ox == "scroll" || ox == "auto";
        if (clip) {
            cairo_save(cr);
            double rad[4]; radii(b, b->rect, rad);
            const double px0 = b->rect.x + b->b[3], py0 = b->rect.y + b->b[0], pw = b->rect.w - b->b[1] - b->b[3], ph = b->rect.h - b->b[0] - b->b[2];
            if (rad[0] > 0 || rad[1] > 0 || rad[2] > 0 || rad[3] > 0) {
                double ir[4] = {std::max(0.0, rad[0] - std::max(b->b[0], b->b[3])), std::max(0.0, rad[1] - std::max(b->b[0], b->b[1])), std::max(0.0, rad[2] - std::max(b->b[2], b->b[1])), std::max(0.0, rad[3] - std::max(b->b[2], b->b[3]))};
                rounded(cr, px0, py0, pw, ph, ir);
            } else cairo_rectangle(cr, px0, py0, pw, ph);
            cairo_clip(cr);
        }
        inline_boxes(b);
        for (const Box *k : b->kids) {
            if (k->kind == Box::Text || k->kind == Box::LineBreak) continue;
            if (k->kind == Box::Inline) { atomics_in_inlines(k, depth); continue; }
            box(k, depth + 1);
        }
        {   // text-overflow: ellipsis (CSS Overflow 3): lines overflowing the content box end with "..." at the edge
            const Box *owner = b->el ? b : b->parent;
            const bool ell = clip_box_ellipsis(owner, b);
            if (!ell) { for (const auto &r : b->runs) text(cr, b, r); }
            else {
                const Box *eb = owner;
                const double limit = eb->rect.x + eb->rect.w - eb->b[1] - eb->p[1];
                double done_line = -1e18;
                for (const auto &r : b->runs) {
                    if (std::fabs(r.y - done_line) < 0.5) continue;
                    FontPtr f = font_of(r.owner); auto &fm = FontManager::get();
                    const double w = fm.measure(f, r.text);
                    if (r.x + w <= limit + 0.5) { text(cr, b, r); continue; }
                    // the longest prefix (whole characters) that fits with the ellipsis
                    const std::string dots = "\xE2\x80\xA6";
                    const double dw = fm.measure(f, dots);
                    std::vector<size_t> cuts; for (size_t q = 1; q <= r.text.size(); ++q) if (q == r.text.size() || (static_cast<unsigned char>(r.text[q]) & 0xC0) != 0x80) cuts.push_back(q);
                    std::string keep;
                    for (size_t q = cuts.size(); q-- > 0;) { std::string pre = r.text.substr(0, cuts[q]); if (r.x + fm.measure(f, pre) + dw <= limit + 0.5) { keep = pre; break; } }
                    Box::TextRun t2 = r; t2.text = keep + dots;
                    if (r.x + dw <= limit + 0.5) text(cr, b, t2);
                    done_line = r.y;
                }
            }
        }
        if (context) {
            ctx.pop_back();
            std::stable_sort(local.begin(), local.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
            for (auto &pp : local) { painting_positioned = true; box(pp.second, depth + 1); }
        }
        if (clip) cairo_restore(cr);
        if (group) { cairo_pop_group_to_source(cr); cairo_paint_with_alpha(cr, op.num); }
        if (transformed || b->el) cairo_restore(cr);
        painting_positioned = saved;
    }
};
} // namespace

void paint_tree(const LayoutTree &t, cairo_t *cr, double width, double height) {
    // the canvas: the root's background, or the body's when the root has none (CSS Backgrounds 2.11.2)
    double bg[4] = {1, 1, 1, 1};
    if (t.root) {
        double c[4];
        if (rgba(t.root, V(t.root, "background-color"), c)) { for (int k = 0; k < 4; ++k) bg[k] = c[k]; }
        else for (const Box *k : t.root->kids) if (k->el && k->el->is_html("body") && rgba(k, V(k, "background-color"), c)) { for (int q = 0; q < 4; ++q) bg[q] = c[q]; break; }
    }
    cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
    set(cr, bg); cairo_rectangle(cr, 0, 0, width, height); cairo_fill(cr);
    if (!t.root) return;
    cairo_font_options_t *fo = cairo_font_options_create();
    cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY); cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_ON);
    cairo_set_font_options(cr, fo); cairo_font_options_destroy(fo);
    g_tree = &t;
    Painter p{cr};
    p.box(t.root, 0);
    // positioned boxes by z-index (stable: tree order within a level); nested ones are collected as they paint
    for (size_t q = 0; q < p.positioned.size(); ++q) {
        std::stable_sort(p.positioned.begin() + static_cast<long>(q), p.positioned.end(), [](const auto &a, const auto &b2) { return a.first < b2.first; });
        p.painting_positioned = true;
        p.box(p.positioned[q].second, 1);
    }
}
}}
