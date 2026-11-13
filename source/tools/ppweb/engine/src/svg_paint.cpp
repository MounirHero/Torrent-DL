#include "svg_paint.hpp"
#include "css_color.hpp"
#include <cairo.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <map>

namespace ppe { namespace paint {
namespace {
struct Paint { bool none = false; bool current = false; double c[4] = {0, 0, 0, 1}; bool set = false; };
struct SvgStyle {
    Paint fill, stroke;
    double stroke_width = 1, opacity = 1, fill_opacity = 1, stroke_opacity = 1;
    bool evenodd = false;
    double cur[4] = {0, 0, 0, 1};
};
std::string trim(const std::string &s) { size_t a = s.find_first_not_of(" \t\n\r"), b = s.find_last_not_of(" \t\n\r"); return a == std::string::npos ? "" : s.substr(a, b - a + 1); }
bool parse_paint(const std::string &v0, Paint &p) {
    const std::string v = trim(v0);
    if (v.empty()) return false;
    p = Paint(); p.set = true;
    if (v == "none") { p.none = true; return true; }
    if (v == "currentColor" || v == "currentcolor") { p.current = true; return true; }
    if (v.rfind("url(", 0) == 0) { p.c[0] = p.c[1] = p.c[2] = 0.5; p.c[3] = 1;   // gradients / patterns: a neutral stand-in for now
        const size_t sp = v.find(')'); if (sp != std::string::npos && sp + 1 < v.size()) { Paint fb; if (parse_paint(v.substr(sp + 1), fb)) p = fb; } return true; }
    css::Color c; if (!css::parse_color(v, c)) return false;
    css::color_to_srgba(c, p.c);
    return true;
}
double num(const std::string &v, double dflt) { if (v.empty()) return dflt; char *e = nullptr; const double x = strtod(v.c_str(), &e); return e == v.c_str() ? dflt : x; }
const std::string *attr(const Element *e, const char *n) { return e->attr(n); }
// "a:b; c:d" -> map
std::map<std::string, std::string> style_attr(const Element *e) {
    std::map<std::string, std::string> m;
    const std::string *s = attr(e, "style"); if (!s) return m;
    size_t i = 0;
    while (i < s->size()) {
        size_t c = s->find(':', i); if (c == std::string::npos) break;
        size_t sc = s->find(';', c); if (sc == std::string::npos) sc = s->size();
        m[trim(s->substr(i, c - i))] = trim(s->substr(c + 1, sc - c - 1));
        i = sc + 1;
    }
    return m;
}
void apply_style(const Element *e, SvgStyle &st) {
    auto sm = style_attr(e);
    auto get = [&](const char *n) -> std::string { auto it = sm.find(n); if (it != sm.end()) return it->second; const std::string *a = attr(e, n); return a ? *a : std::string(); };
    std::string v;
    if (!(v = get("color")).empty()) { css::Color c; if (css::parse_color(v, c)) css::color_to_srgba(c, st.cur); }
    if (!(v = get("fill")).empty()) parse_paint(v, st.fill);
    if (!(v = get("stroke")).empty()) parse_paint(v, st.stroke);
    if (!(v = get("stroke-width")).empty()) st.stroke_width = num(v, st.stroke_width);
    if (!(v = get("fill-opacity")).empty()) st.fill_opacity = num(v, 1);
    if (!(v = get("stroke-opacity")).empty()) st.stroke_opacity = num(v, 1);
    if (!(v = get("fill-rule")).empty()) st.evenodd = v == "evenodd";
}
// ---- path data (SVG 2 9.3), with the endpoint -> center arc conversion (SVG implementation notes B.2.4)
struct PathParser {
    const char *p; explicit PathParser(const char *s) : p(s) {}
    void ws() { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') ++p; }
    bool number(double &v) {
        ws(); const char *s = p;
        if (*p == '+' || *p == '-') ++p;
        bool digits = false; while (isdigit(static_cast<unsigned char>(*p))) { ++p; digits = true; }
        if (*p == '.') { ++p; while (isdigit(static_cast<unsigned char>(*p))) { ++p; digits = true; } }
        if (digits && (*p == 'e' || *p == 'E')) { const char *q = p + 1; if (*q == '+' || *q == '-') ++q; if (isdigit(static_cast<unsigned char>(*q))) { p = q; while (isdigit(static_cast<unsigned char>(*p))) ++p; } }
        if (!digits) { p = s; return false; }
        v = strtod(s, nullptr); return true;
    }
    bool flag(double &v) { ws(); if (*p == '0' || *p == '1') { v = *p - '0'; ++p; return true; } return false; }
};
void arc_to(cairo_t *cr, double x1, double y1, double rx, double ry, double phi_deg, bool large, bool sweep, double x2, double y2) {
    if (rx == 0 || ry == 0) { cairo_line_to(cr, x2, y2); return; }
    rx = std::fabs(rx); ry = std::fabs(ry);
    const double phi = phi_deg * M_PI / 180, cp = std::cos(phi), sp = std::sin(phi);
    const double dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
    const double x1p = cp * dx + sp * dy, y1p = -sp * dx + cp * dy;
    double lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1) { const double s = std::sqrt(lam); rx *= s; ry *= s; }
    double num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    double den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    double co = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
    if (large == sweep) co = -co;
    const double cxp = co * rx * y1p / ry, cyp = -co * ry * x1p / rx;
    const double cx = cp * cxp - sp * cyp + (x1 + x2) / 2, cy = sp * cxp + cp * cyp + (y1 + y2) / 2;
    auto ang = [](double ux, double uy, double vx, double vy) { const double a = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy); return a; };
    const double t1 = ang(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
    double dt = ang((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
    if (!sweep && dt > 0) dt -= 2 * M_PI; else if (sweep && dt < 0) dt += 2 * M_PI;
    cairo_save(cr);
    cairo_translate(cr, cx, cy); cairo_rotate(cr, phi); cairo_scale(cr, rx, ry);
    if (sweep) cairo_arc(cr, 0, 0, 1, t1, t1 + dt); else cairo_arc_negative(cr, 0, 0, 1, t1, t1 + dt);
    cairo_restore(cr);
}
void path(cairo_t *cr, const std::string &d) {
    PathParser pp(d.c_str());
    char cmd = 0; double cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0; char last = 0;
    cairo_new_path(cr);
    for (int guard = 0; guard < 200000; ++guard) {
        pp.ws();
        if (!*pp.p) break;
        if (isalpha(static_cast<unsigned char>(*pp.p))) { cmd = *pp.p++; }
        else if (!cmd) break;
        const bool rel = islower(static_cast<unsigned char>(cmd));
        const char C = static_cast<char>(toupper(static_cast<unsigned char>(cmd)));
        double a[7];
        auto read = [&](int n) { for (int k = 0; k < n; ++k) if (!pp.number(a[k])) return false; return true; };
        if (C == 'Z') { cairo_close_path(cr); cx = sx; cy = sy; last = 'Z'; cmd = 0; continue; }
        if (C == 'M') { if (!read(2)) break; if (rel) { a[0] += cx; a[1] += cy; } cairo_move_to(cr, a[0], a[1]); cx = sx = a[0]; cy = sy = a[1]; cmd = rel ? 'l' : 'L'; last = 'M'; continue; }
        if (C == 'L') { if (!read(2)) break; if (rel) { a[0] += cx; a[1] += cy; } cairo_line_to(cr, a[0], a[1]); cx = a[0]; cy = a[1]; last = 'L'; continue; }
        if (C == 'H') { if (!read(1)) break; cx = rel ? cx + a[0] : a[0]; cairo_line_to(cr, cx, cy); last = 'H'; continue; }
        if (C == 'V') { if (!read(1)) break; cy = rel ? cy + a[0] : a[0]; cairo_line_to(cr, cx, cy); last = 'V'; continue; }
        if (C == 'C') { if (!read(6)) break; if (rel) for (int k = 0; k < 6; k += 2) { a[k] += cx; a[k + 1] += cy; }
            cairo_curve_to(cr, a[0], a[1], a[2], a[3], a[4], a[5]); lcx = a[2]; lcy = a[3]; cx = a[4]; cy = a[5]; last = 'C'; continue; }
        if (C == 'S') { if (!read(4)) break; if (rel) for (int k = 0; k < 4; k += 2) { a[k] += cx; a[k + 1] += cy; }
            const double x1 = (last == 'C' || last == 'S') ? 2 * cx - lcx : cx, y1 = (last == 'C' || last == 'S') ? 2 * cy - lcy : cy;
            cairo_curve_to(cr, x1, y1, a[0], a[1], a[2], a[3]); lcx = a[0]; lcy = a[1]; cx = a[2]; cy = a[3]; last = 'S'; continue; }
        if (C == 'Q' || C == 'T') {
            double qx, qy, x, y;
            if (C == 'Q') { if (!read(4)) break; if (rel) for (int k = 0; k < 4; k += 2) { a[k] += cx; a[k + 1] += cy; } qx = a[0]; qy = a[1]; x = a[2]; y = a[3]; }
            else { if (!read(2)) break; if (rel) { a[0] += cx; a[1] += cy; } qx = (last == 'Q' || last == 'T') ? 2 * cx - lcx : cx; qy = (last == 'Q' || last == 'T') ? 2 * cy - lcy : cy; x = a[0]; y = a[1]; }
            cairo_curve_to(cr, cx + 2.0 / 3 * (qx - cx), cy + 2.0 / 3 * (qy - cy), x + 2.0 / 3 * (qx - x), y + 2.0 / 3 * (qy - y), x, y);
            lcx = qx; lcy = qy; cx = x; cy = y; last = C; continue;
        }
        if (C == 'A') {
            double fl1, fl2;
            if (!pp.number(a[0]) || !pp.number(a[1]) || !pp.number(a[2]) || !pp.flag(fl1) || !pp.flag(fl2) || !pp.number(a[5]) || !pp.number(a[6])) break;
            if (rel) { a[5] += cx; a[6] += cy; }
            arc_to(cr, cx, cy, a[0], a[1], a[2], fl1 != 0, fl2 != 0, a[5], a[6]);
            cx = a[5]; cy = a[6]; last = 'A'; continue;
        }
        break;
    }
}
void transform(cairo_t *cr, const std::string &t) {
    const char *p = t.c_str();
    while (*p) {
        while (*p == ' ' || *p == ',') ++p;
        const char *n = p; while (isalpha(static_cast<unsigned char>(*p))) ++p;
        const std::string fn(n, static_cast<size_t>(p - n));
        while (*p == ' ') ++p;
        if (*p != '(') break;
        ++p; std::vector<double> v;
        while (*p && *p != ')') { char *e = nullptr; const double x = strtod(p, &e); if (e == p) { ++p; continue; } v.push_back(x); p = e; }
        if (*p == ')') ++p;
        if (fn == "translate") cairo_translate(cr, v.size() > 0 ? v[0] : 0, v.size() > 1 ? v[1] : 0);
        else if (fn == "scale") cairo_scale(cr, v.size() > 0 ? v[0] : 1, v.size() > 1 ? v[1] : (v.size() > 0 ? v[0] : 1));
        else if (fn == "rotate") { const double a = (v.size() > 0 ? v[0] : 0) * M_PI / 180; if (v.size() >= 3) { cairo_translate(cr, v[1], v[2]); cairo_rotate(cr, a); cairo_translate(cr, -v[1], -v[2]); } else cairo_rotate(cr, a); }
        else if (fn == "matrix" && v.size() == 6) { cairo_matrix_t m; cairo_matrix_init(&m, v[0], v[1], v[2], v[3], v[4], v[5]); cairo_transform(cr, &m); }
        else if (fn == "skewX" && !v.empty()) { cairo_matrix_t m; cairo_matrix_init(&m, 1, 0, std::tan(v[0] * M_PI / 180), 1, 0, 0); cairo_transform(cr, &m); }
        else if (fn == "skewY" && !v.empty()) { cairo_matrix_t m; cairo_matrix_init(&m, 1, std::tan(v[0] * M_PI / 180), 0, 1, 0, 0); cairo_transform(cr, &m); }
    }
}
const Element *find_id(const Node *n, const std::string &id) {
    for (const Node *c = n->first_child; c; c = c->next) {
        if (!c->is_element()) continue;
        const Element *e = c->as_element();
        if (const std::string *v = e->attr("id")) if (*v == id) return e;
        if (const Element *r = find_id(c, id)) return r;
    }
    return nullptr;
}
void fill_stroke(cairo_t *cr, const SvgStyle &st) {
    auto src = [&](const Paint &p, double op) { const double *c = p.current ? st.cur : p.c; cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3] * op * st.opacity); };
    const Paint fill = st.fill.set ? st.fill : Paint();   // the initial fill is black
    if (!fill.none) { src(fill, st.fill_opacity); cairo_set_fill_rule(cr, st.evenodd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING); cairo_fill_preserve(cr); }
    if (st.stroke.set && !st.stroke.none && st.stroke_width > 0) { src(st.stroke, st.stroke_opacity); cairo_set_line_width(cr, st.stroke_width); cairo_stroke_preserve(cr); }
    cairo_new_path(cr);
}
void element(cairo_t *cr, const Element *e, SvgStyle st, int depth) {
    if (depth > 64 || e->ns != NS::SVG) return;
    const std::string &n = e->local_name;
    if (n == "defs" || n == "clipPath" || n == "mask" || n == "linearGradient" || n == "radialGradient" || n == "pattern" || n == "symbol" || n == "title" || n == "desc" || n == "style" || n == "script" || n == "metadata" || n == "filter" || n == "marker") return;
    if (const std::string *d = e->attr("display")) if (trim(*d) == "none") return;
    apply_style(e, st);
    if (const std::string *op = e->attr("opacity")) st.opacity *= num(*op, 1);
    cairo_save(cr);
    if (const std::string *t = e->attr("transform")) transform(cr, *t);
    auto A = [&](const char *k, double d = 0) { const std::string *v = e->attr(k); return v ? num(*v, d) : d; };
    if (n == "path") { if (const std::string *d = e->attr("d")) { path(cr, *d); fill_stroke(cr, st); } }
    else if (n == "rect") {
        const double x = A("x"), y = A("y"), w = A("width"), h = A("height"); double rx = A("rx", -1), ry = A("ry", -1);
        if (rx < 0) rx = ry; if (ry < 0) ry = rx; rx = std::max(0.0, std::min(rx, w / 2)); ry = std::max(0.0, std::min(ry, h / 2));
        if (w > 0 && h > 0) {
            if (rx > 0 && ry > 0) { cairo_save(cr); cairo_translate(cr, x, y); cairo_scale(cr, rx, ry); const double W = w / rx, H = h / ry;
                cairo_new_sub_path(cr); cairo_arc(cr, W - 1, 1, 1, -M_PI / 2, 0); cairo_arc(cr, W - 1, H - 1, 1, 0, M_PI / 2); cairo_arc(cr, 1, H - 1, 1, M_PI / 2, M_PI); cairo_arc(cr, 1, 1, 1, M_PI, 3 * M_PI / 2); cairo_close_path(cr); cairo_restore(cr); }
            else cairo_rectangle(cr, x, y, w, h);
            fill_stroke(cr, st);
        }
    }
    else if (n == "circle") { const double r = A("r"); if (r > 0) { cairo_new_sub_path(cr); cairo_arc(cr, A("cx"), A("cy"), r, 0, 2 * M_PI); fill_stroke(cr, st); } }
    else if (n == "ellipse") { const double rx = A("rx"), ry = A("ry"); if (rx > 0 && ry > 0) { cairo_save(cr); cairo_translate(cr, A("cx"), A("cy")); cairo_scale(cr, rx, ry); cairo_new_sub_path(cr); cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI); cairo_restore(cr); fill_stroke(cr, st); } }
    else if (n == "line") { cairo_move_to(cr, A("x1"), A("y1")); cairo_line_to(cr, A("x2"), A("y2")); SvgStyle s2 = st; s2.fill.set = true; s2.fill.none = true; fill_stroke(cr, s2); }
    else if (n == "polyline" || n == "polygon") {
        if (const std::string *pts = e->attr("points")) {
            PathParser pp(pts->c_str()); double x, y; bool first = true;
            while (pp.number(x) && pp.number(y)) { if (first) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y); first = false; }
            if (n == "polygon") cairo_close_path(cr);
            SvgStyle s2 = st; if (n == "polyline" && !st.fill.set) { s2.fill.set = true; s2.fill.none = true; }
            fill_stroke(cr, s2);
        }
    }
    else if (n == "use") {
        const std::string *h = e->attr("href"); if (!h) for (const auto &a : e->attrs) if (a.name == "href") h = &a.value;
        if (h && !h->empty() && (*h)[0] == '#') {
            const Node *root = e; while (root->parent) root = root->parent;
            if (const Element *ref = find_id(root, h->substr(1))) {
                cairo_translate(cr, A("x"), A("y"));
                if (ref->local_name == "symbol") { for (const Node *c = ref->first_child; c; c = c->next) if (c->is_element()) element(cr, c->as_element(), st, depth + 1); }
                else element(cr, ref, st, depth + 1);
            }
        }
    }
    else if (n == "g" || n == "a" || n == "svg" || n == "switch") {
        for (const Node *c = e->first_child; c; c = c->next) if (c->is_element()) element(cr, c->as_element(), st, depth + 1);
    }
    cairo_restore(cr);
}
} // namespace

void paint_svg(cairo_t *cr, const Element *svg, double x, double y, double w, double h, const double current[4], const SvgCss *css) {
    if (w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_rectangle(cr, x, y, w, h);
    const std::string *ov = svg->attr("overflow");
    if (!ov || (*ov != "visible")) cairo_clip(cr); else cairo_new_path(cr);
    cairo_translate(cr, x, y);
    if (const std::string *vb = svg->attr("viewBox")) {
        double bx, by, bw, bh;
        if (sscanf(vb->c_str(), "%lf%*[ ,]%lf%*[ ,]%lf%*[ ,]%lf", &bx, &by, &bw, &bh) == 4 && bw > 0 && bh > 0) {
            // preserveAspectRatio: xMidYMid meet by default
            std::string par = svg->attr("preserveAspectRatio") ? *svg->attr("preserveAspectRatio") : std::string("xMidYMid meet");
            double sx = w / bw, sy = h / bh, tx = 0, ty = 0;
            if (par.find("none") == std::string::npos) {
                const bool slice = par.find("slice") != std::string::npos;
                const double s = slice ? std::max(sx, sy) : std::min(sx, sy); sx = sy = s;
                const double ex = w - bw * s, ey = h - bh * s;
                tx = par.find("xMin") != std::string::npos ? 0 : par.find("xMax") != std::string::npos ? ex : ex / 2;
                ty = par.find("YMin") != std::string::npos ? 0 : par.find("YMax") != std::string::npos ? ey : ey / 2;
            }
            cairo_translate(cr, tx, ty); cairo_scale(cr, sx, sy); cairo_translate(cr, -bx, -by);
        }
    }
    SvgStyle st; for (int k = 0; k < 4; ++k) st.cur[k] = current[k];
    if (css) {   // the cascade's values (class rules such as "fill: currentcolor"), attributes and style="" may still refine them
        if (!css->fill.empty()) parse_paint(css->fill, st.fill);
        if (!css->stroke.empty()) parse_paint(css->stroke, st.stroke);
        if (!css->stroke_width.empty()) st.stroke_width = num(css->stroke_width, 1);
        if (!css->fill_opacity.empty()) st.fill_opacity = num(css->fill_opacity, 1);
        if (!css->stroke_opacity.empty()) st.stroke_opacity = num(css->stroke_opacity, 1);
        st.evenodd = css->fill_rule == "evenodd";
    }
    apply_style(svg, st);
    for (const Node *c = svg->first_child; c; c = c->next) if (c->is_element()) element(cr, c->as_element(), st, 1);
    cairo_restore(cr);
}
}}
