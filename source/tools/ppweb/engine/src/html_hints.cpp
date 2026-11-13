#include "html_hints.hpp"
#include "css_named_colors.inc"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cmath>

namespace ppe {
static std::string lower(std::string s) { for (auto &c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c))); return s; }
static std::string trim(const std::string &s) { size_t a = 0, b = s.size(); while (a < b && strchr(" \t\n\f\r", s[a])) ++a; while (b > a && strchr(" \t\n\f\r", s[b - 1])) --b; return s.substr(a, b - a); }

bool parse_legacy_color(const std::string &in0, unsigned &rgb) {
    if (in0.empty()) return false;
    std::string in = trim(in0);
    if (lower(in) == "transparent" || in.empty()) return false;
    const std::string li = lower(in);
    for (unsigned i = 0; i < css::kNamedColorCount; ++i) if (li == css::kNamedColors[i].name) { rgb = css::kNamedColors[i].rgb; return true; }
    auto hv = [](char c) { return isdigit(static_cast<unsigned char>(c)) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; };
    if (in.size() == 4 && in[0] == '#' && hv(in[1]) >= 0 && hv(in[2]) >= 0 && hv(in[3]) >= 0) { rgb = (hv(in[1]) * 17u << 16) | (hv(in[2]) * 17u << 8) | (hv(in[3]) * 17u); return true; }
    // code points above U+FFFF -> "00" (UTF-8: 4-byte sequences); then work per character
    std::string s;
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        if (n == 4) s += "00"; else if (n == 1) s += static_cast<char>(c); else s += 'x';   // any other non-hex char becomes 0 below
        i += static_cast<size_t>(n);
    }
    if (s.size() > 128) s.resize(128);
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    for (auto &c : s) if (hv(c) < 0) c = '0';
    while (s.empty() || s.size() % 3) s += '0';
    size_t len = s.size() / 3;
    std::string comp[3] = {s.substr(0, len), s.substr(len, len), s.substr(2 * len, len)};
    if (len > 8) { for (auto &c : comp) c = c.substr(len - 8); len = 8; }
    while (len > 2 && comp[0][0] == '0' && comp[1][0] == '0' && comp[2][0] == '0') { for (auto &c : comp) c.erase(0, 1); --len; }
    if (len > 2) for (auto &c : comp) c.resize(2);
    unsigned v[3];
    for (int k = 0; k < 3; ++k) { v[k] = 0; for (char c : comp[k]) v[k] = v[k] * 16 + static_cast<unsigned>(hv(c)); }
    rgb = (v[0] << 16) | (v[1] << 8) | v[2];
    return true;
}
// the "rules for parsing dimension values": "<digits>[.<digits>]" then '%' -> percent, else px. nonzero: 0 is failure
static bool dimension(const std::string &in, std::string &css, bool nonzero = false) {
    size_t i = 0; while (i < in.size() && strchr(" \t\n\f\r", in[i])) ++i;
    if (i >= in.size() || !isdigit(static_cast<unsigned char>(in[i]))) return false;
    double v = 0; while (i < in.size() && isdigit(static_cast<unsigned char>(in[i]))) v = v * 10 + (in[i++] - '0');
    if (i < in.size() && in[i] == '.' && i + 1 < in.size() && isdigit(static_cast<unsigned char>(in[i + 1]))) { ++i; double f = 0.1; while (i < in.size() && isdigit(static_cast<unsigned char>(in[i]))) { v += (in[i++] - '0') * f; f /= 10; } }
    if (nonzero && v == 0) return false;
    char b[64]; snprintf(b, sizeof b, "%g", v);
    css = b; css += (i < in.size() && in[i] == '%') ? "%" : "px";
    return true;
}
static bool integer(const std::string &in, long &out) {
    size_t i = 0; while (i < in.size() && strchr(" \t\n\f\r", in[i])) ++i;
    bool neg = false; if (i < in.size() && (in[i] == '-' || in[i] == '+')) neg = in[i++] == '-';
    if (i >= in.size() || !isdigit(static_cast<unsigned char>(in[i]))) return false;
    long v = 0; while (i < in.size() && isdigit(static_cast<unsigned char>(in[i])) && v < 100000000) v = v * 10 + (in[i++] - '0');
    out = neg ? -v : v; return true;
}
static void add(std::string &o, const std::string &p, const std::string &v) { o += p + ": " + v + "; "; }
static std::string hexcolor(unsigned rgb) { char b[16]; snprintf(b, sizeof b, "#%06x", rgb & 0xffffff); return b; }

// SVG presentation attributes of the outer <svg> (SVG 2: width / height are geometry properties; display, overflow,
// visibility, color and fill are presentation attributes)
static std::string svg_hints(const Element *e) {
    std::string o;
    auto lenattr = [&](const char *n, const char *prop) {
        const std::string *v = e->attr(n); if (!v) return;
        std::string t = trim(*v); if (t.empty() || t == "auto") return;
        char *end = nullptr; const double x = strtod(t.c_str(), &end);
        if (end == t.c_str() || x < 0) return;
        std::string unit = trim(std::string(end));
        if (unit.empty()) { char b[48]; snprintf(b, sizeof b, "%gpx", x); add(o, prop, b); }
        else if (unit == "%" || unit == "px" || unit == "em" || unit == "rem" || unit == "pt" || unit == "cm" || unit == "mm" || unit == "in" || unit == "vw" || unit == "vh") add(o, prop, t);
    };
    if (e->local_name == "svg") { lenattr("width", "width"); lenattr("height", "height"); }
    for (const char *p : {"display", "overflow", "visibility", "color", "opacity"}) if (const std::string *v = e->attr(p)) add(o, p, trim(*v));
    return o;
}
std::string presentational_hints(const Element *e, bool quirks) {
    if (e->ns == NS::SVG) return svg_hints(e);
    if (e->ns != NS::HTML) return std::string();
    const std::string &n = e->local_name;
    std::string o, v;
    auto a = [&](const char *name) -> const std::string * { return e->attr(name); };
    const bool tablepart = n == "table" || n == "thead" || n == "tbody" || n == "tfoot" || n == "tr" || n == "td" || n == "th";
    // center / align on blocks and table parts
    if (n == "center") add(o, "text-align", "-webkit-center");
    if (const std::string *al = a("align")) {
        const std::string x = lower(trim(*al));
        if ((n == "p" || (n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6')) && (x == "center" || x == "middle")) add(o, "text-align", "-webkit-center");
        if (n == "div" || n == "caption" || n == "thead" || n == "tbody" || n == "tfoot" || n == "tr" || n == "td" || n == "th") {
            if (x == "center" || x == "middle") add(o, "text-align", "-webkit-center");
            else if (x == "left") add(o, "text-align", "-webkit-left");
            else if (x == "right") add(o, "text-align", "-webkit-right");
            else if (x == "justify") add(o, "text-align", "justify");
        }
        if (n == "table") { if (x == "left") add(o, "float", "left"); else if (x == "right") add(o, "float", "right"); else if (x == "center") { add(o, "margin-inline-start", "auto"); add(o, "margin-inline-end", "auto"); } }
        if (n == "caption" && (x == "top" || x == "bottom")) add(o, "caption-side", x);
        if (n == "img" || n == "object" || n == "embed" || n == "iframe" || (n == "input" && a("type") && lower(*a("type")) == "image")) {
            if (x == "left") { add(o, "float", "left"); add(o, "vertical-align", "top"); } else if (x == "right") { add(o, "float", "right"); add(o, "vertical-align", "top"); }
            else if (x == "top") add(o, "vertical-align", "top"); else if (x == "middle" || x == "absmiddle" || x == "abscenter") add(o, "vertical-align", "middle");
            else if (x == "bottom" || x == "baseline") add(o, "vertical-align", "baseline");
            else if (x == "texttop") add(o, "vertical-align", "text-top");
        }
        if (n == "hr") { if (x == "left") { add(o, "margin-left", "0"); add(o, "margin-right", "auto"); } else if (x == "right") { add(o, "margin-left", "auto"); add(o, "margin-right", "0"); } else if (x == "center") { add(o, "margin-left", "auto"); add(o, "margin-right", "auto"); } }
    }
    if (n == "td" || n == "th") if (const std::string *va = a("valign")) { const std::string x = lower(trim(*va)); if (x == "top" || x == "middle" || x == "bottom" || x == "baseline") add(o, "vertical-align", x); }
    if (n == "thead" || n == "tbody" || n == "tfoot" || n == "tr") if (const std::string *va = a("valign")) { const std::string x = lower(trim(*va)); if (x == "top" || x == "middle" || x == "bottom" || x == "baseline") add(o, "vertical-align", x); }
    unsigned rgb;
    if ((n == "body" || tablepart || n == "marquee") && a("bgcolor") && parse_legacy_color(*a("bgcolor"), rgb)) add(o, "background-color", hexcolor(rgb));
    if (n == "body" && a("text") && parse_legacy_color(*a("text"), rgb)) add(o, "color", hexcolor(rgb));
    if ((n == "body" || tablepart) && a("background") && !trim(*a("background")).empty()) add(o, "background-image", "url(\"" + trim(*a("background")) + "\")");
    if (n == "body") {
        for (const char *m : {"marginheight", "topmargin"}) if (a(m) && dimension(*a(m), v)) { add(o, "margin-top", v); add(o, "margin-bottom", v); break; }
        for (const char *m : {"marginwidth", "leftmargin"}) if (a(m) && dimension(*a(m), v)) { add(o, "margin-left", v); add(o, "margin-right", v); break; }
        if (a("topmargin") && dimension(*a("topmargin"), v)) add(o, "margin-top", v);
        if (a("bottommargin") && dimension(*a("bottommargin"), v)) add(o, "margin-bottom", v);
        if (a("leftmargin") && dimension(*a("leftmargin"), v)) add(o, "margin-left", v);
        if (a("rightmargin") && dimension(*a("rightmargin"), v)) add(o, "margin-right", v);
    }
    // width / height
    const bool w_el = n == "table" || n == "col" || n == "colgroup" || n == "td" || n == "th" || n == "hr" || n == "img" || n == "iframe" || n == "embed" ||
                      n == "object" || n == "video" || n == "canvas" || n == "marquee" || n == "pre" || (n == "input" && a("type") && lower(*a("type")) == "image");
    const bool h_el = n == "table" || n == "tr" || n == "td" || n == "th" || n == "thead" || n == "tbody" || n == "tfoot" || n == "img" || n == "iframe" ||
                      n == "embed" || n == "object" || n == "video" || n == "canvas" || n == "marquee" || (n == "input" && a("type") && lower(*a("type")) == "image");
    if (w_el && a("width") && dimension(*a("width"), v, n != "img" && n != "iframe" && n != "embed" && n != "object" && n != "video" && n != "canvas" && n != "pre")) add(o, "width", v);
    if (h_el && a("height") && dimension(*a("height"), v, n == "table" || n == "td" || n == "th")) add(o, "height", v);
    // images: hspace / vspace / border
    if (n == "img" || n == "object" || n == "embed" || n == "iframe" || n == "video" || (n == "input" && a("type") && lower(*a("type")) == "image")) {
        if (a("hspace") && dimension(*a("hspace"), v)) { add(o, "margin-left", v); add(o, "margin-right", v); }
        if (a("vspace") && dimension(*a("vspace"), v)) { add(o, "margin-top", v); add(o, "margin-bottom", v); }
    }
    if ((n == "img" || n == "object") && a("border")) { long b; if (integer(*a("border"), b) && b >= 0) { add(o, "border-width", std::to_string(b) + "px"); add(o, "border-style", "solid"); } }
    if (n == "iframe" && a("frameborder")) { long b; if (integer(*a("frameborder"), b) && b == 0) add(o, "border-width", "0"); }
    // tables
    if (n == "table") {
        if (const std::string *b = a("border")) { long bw = 1; if (!integer(*b, bw)) bw = 1; if (bw > 0) { add(o, "border-width", std::to_string(bw) + "px"); add(o, "border-style", "outset"); } }
        if (a("cellspacing") && dimension(*a("cellspacing"), v)) add(o, "border-spacing", v);
        if (a("bordercolor") && parse_legacy_color(*a("bordercolor"), rgb)) add(o, "border-color", hexcolor(rgb));
    }
    if (n == "td" || n == "th") {
        // the table's cellpadding and border apply to its cells
        const Node *t = e->parent;
        while (t && !(t->is_element() && t->as_element()->is_html("table"))) t = t->parent;
        if (t) {
            const Element *te = t->as_element();
            if (te->attr("cellpadding") && dimension(*te->attr("cellpadding"), v)) add(o, "padding", v);
            if (const std::string *b = te->attr("border")) { long bw = 1; if (!integer(*b, bw)) bw = 1; if (bw > 0) { add(o, "border-width", "1px"); add(o, "border-style", "inset"); } }
        }
        if (a("nowrap")) add(o, "white-space", "nowrap");
    }
    // font
    if (n == "font") {
        if (a("color") && parse_legacy_color(*a("color"), rgb)) add(o, "color", hexcolor(rgb));
        if (a("face") && !trim(*a("face")).empty()) add(o, "font-family", *a("face"));
        if (const std::string *sz = a("size")) {
            std::string t = trim(*sz); int mode = 0; if (!t.empty() && (t[0] == '+' || t[0] == '-')) { mode = t[0] == '+' ? 1 : -1; t = t.substr(1); }
            long val; if (integer(t, val)) { if (mode == 1) val = 3 + val; else if (mode == -1) val = 3 - val; if (val > 7) val = 7; if (val < 1) val = 1;
                static const char *const kSizes[] = {"", "x-small", "small", "medium", "large", "x-large", "xx-large", "xxx-large"}; add(o, "font-size", kSizes[val]); }
        }
    }
    if (n == "basefont") {}
    // hr
    if (n == "hr") {
        if (a("color") && parse_legacy_color(*a("color"), rgb)) { add(o, "border-style", "solid"); add(o, "border-color", hexcolor(rgb)); add(o, "background-color", hexcolor(rgb)); }
        if (a("noshade")) { add(o, "border-style", "solid"); add(o, "border-color", "gray"); add(o, "background-color", "gray"); }
        if (const std::string *sz = a("size")) { long s; if (integer(*sz, s) && s > 0) { if (s == 1) add(o, "border-bottom-width", "0"); else add(o, "height", std::to_string(s - 2) + "px"); } }
    }
    // lists
    if ((n == "ol" || n == "ul" || n == "li") && a("type")) {
        const std::string t = trim(*a("type"));
        const char *m = t == "1" ? "decimal" : t == "a" ? "lower-alpha" : t == "A" ? "upper-alpha" : t == "i" ? "lower-roman" : t == "I" ? "upper-roman" : nullptr;
        if (!m) { const std::string lt = lower(t); m = lt == "none" ? "none" : lt == "disc" ? "disc" : lt == "circle" ? "circle" : lt == "square" ? "square" : nullptr; }
        if (m) add(o, "list-style-type", m);
    }
    (void)quirks;
    return o;
}
}
