// ppengine - CSS Color 4 / 5 (parsing per the color function grammars; conversions from the spec's conversions.js)
#include "css_color.hpp"
#include "css_named_colors.inc"
#include "css_color_matrices.inc"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace ppe { namespace css {

double g_fmt_bias = 0;
std::string fmt_number(double v) {
    if (std::isnan(v)) return "0";
    double r = std::round((v + g_fmt_bias) * 1e6) / 1e6;
    if (r == 0) r = 0;   // no "-0"
    char b[64]; snprintf(b, sizeof b, "%.6f", r);
    std::string s = b;
    if (s.find('.') != std::string::npos) { while (!s.empty() && s.back() == '0') s.pop_back(); if (!s.empty() && s.back() == '.') s.pop_back(); }
    if (s == "-0") s = "0";
    return s;
}
static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }

namespace {
// ---- component readers. kind: 'n' number, 'p' percentage, 'h' hue (number or angle), 'x' none
struct Arg { char kind = 0; double v = 0; };
bool read_arg(const ComponentValue &cv, Arg &a, bool allow_none) {
    if (cv.kind == ComponentValue::Preserved) {
        const Token &t = cv.token;
        if (t.type == Token::Number) { a.kind = 'n'; a.v = t.num; return true; }
        if (t.type == Token::Percentage) { a.kind = 'p'; a.v = t.num; return true; }
        if (t.type == Token::Dimension) {
            const std::string u = lower(t.unit);
            if (u == "deg") { a.kind = 'h'; a.v = t.num; return true; }
            if (u == "grad") { a.kind = 'h'; a.v = t.num * 0.9; return true; }
            if (u == "rad") { a.kind = 'h'; a.v = t.num * 180.0 / M_PI; return true; }
            if (u == "turn") { a.kind = 'h'; a.v = t.num * 360.0; return true; }
            return false;
        }
        if (t.type == Token::Ident && allow_none && lower(t.value) == "none") { a.kind = 'x'; return true; }
    }
    return false;
}
// splits a function's arguments: either comma-separated (legacy) or space-separated with an optional "/ alpha"
struct Args { std::vector<const ComponentValue *> items; const ComponentValue *alpha = nullptr; bool commas = false; bool slash = false; };
bool split_args(const CVList &v, Args &out) {
    std::vector<std::vector<const ComponentValue *>> groups(1);
    int commas = 0, slashes = 0;
    for (const auto &cv : v) {
        if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace) continue;
        if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Comma) { ++commas; groups.emplace_back(); continue; }
        if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Delim && cv.token.delim == '/') { ++slashes; groups.emplace_back(); continue; }
        groups.back().push_back(&cv);
    }
    if (commas && slashes) return false;
    if (commas) {
        for (auto &g : groups) { if (g.size() != 1) return false; out.items.push_back(g[0]); }
        out.commas = true;
        return true;
    }
    if (slashes > 1) return false;
    out.items = groups[0];
    if (slashes) { if (groups[1].size() != 1) return false; out.alpha = groups[1][0]; out.slash = true; }
    return true;
}
bool read_alpha(const ComponentValue *cv, Color &c, bool allow_none) {
    if (!cv) return true;
    Arg a;
    if (!read_arg(*cv, a, allow_none)) return false;
    if (a.kind == 'x') { c.alpha_none = true; c.alpha = 0; return true; }
    if (a.kind == 'n') c.alpha = a.v; else if (a.kind == 'p') c.alpha = a.v / 100.0; else return false;
    c.alpha = std::max(0.0, std::min(1.0, c.alpha));
    return true;
}
double norm_hue(double h) { h = std::fmod(h, 360.0); if (h < 0) h += 360.0; return h; }
void hsl_to_rgb(double h, double s, double l, double out[3]) {
    h = norm_hue(h); s /= 100; l /= 100;
    auto f = [&](double n) { const double k = std::fmod(n + h / 30, 12.0); const double a = s * std::min(l, 1 - l); return l - a * std::max(-1.0, std::min(std::min(k - 3, 9 - k), 1.0)); };
    out[0] = f(0); out[1] = f(8); out[2] = f(4);
}
void hwb_to_rgb(double h, double w, double b, double out[3]) {
    w /= 100; b /= 100;
    if (w + b >= 1) { const double g = w / (w + b); out[0] = out[1] = out[2] = g; return; }
    hsl_to_rgb(h, 100, 50, out);
    for (int i = 0; i < 3; ++i) out[i] = out[i] * (1 - w - b) + w;
}
bool parse_hex(const std::string &h, Color &c, int level) {
    auto hv = [](char x) { return x >= '0' && x <= '9' ? x - '0' : (x >= 'a' && x <= 'f') ? x - 'a' + 10 : (x >= 'A' && x <= 'F') ? x - 'A' + 10 : -1; };
    for (char x : h) if (hv(x) < 0) return false;
    const size_t n = h.size();
    if (level < 4 && (n == 4 || n == 8)) return false;
    c = Color(); c.space = Color::Legacy;
    if (n == 3 || n == 4) { for (int i = 0; i < 3; ++i) c.c[i] = hv(h[i]) * 17; if (n == 4) c.alpha = hv(h[3]) * 17 / 255.0; return true; }
    if (n == 6 || n == 8) { for (int i = 0; i < 3; ++i) c.c[i] = hv(h[2 * i]) * 16 + hv(h[2 * i + 1]); if (n == 8) c.alpha = (hv(h[6]) * 16 + hv(h[7])) / 255.0; return true; }
    return false;
}
const char *const kSystemColors[] = {"accentcolor","accentcolortext","activetext","buttonborder","buttonface","buttontext","canvas","canvastext",
    "field","fieldtext","graytext","highlight","highlighttext","linktext","mark","marktext","selecteditem","selecteditemtext","visitedtext",
    // deprecated system colors (CSS Color 4 appendix): still valid
    "activeborder","activecaption","appworkspace","background","buttonhighlight","buttonshadow","captiontext","inactiveborder",
    "inactivecaption","inactivecaptiontext","infobackground","infotext","menu","menutext","scrollbar","threeddarkshadow","threedface",
    "threedhighlight","threedlightshadow","threedshadow","window","windowframe","windowtext", nullptr};
} // namespace

bool parse_color(const ComponentValue &v, Color &c, int level) {
    c = Color();
    if (v.kind == ComponentValue::Preserved) {
        const Token &t = v.token;
        if (t.type == Token::Hash) return parse_hex(t.value, c, level);
        if (t.type != Token::Ident) return false;
        const std::string id = lower(t.value);
        if (id == "transparent") { c.space = Color::Legacy; c.alpha = 0; return true; }
        if (id == "currentcolor") { c.space = Color::CurrentColor; return true; }
        for (unsigned i = 0; i < kNamedColorCount; ++i) if (id == kNamedColors[i].name) {
            if (level < 4 && id == "rebeccapurple") return false;
            const unsigned rgb = kNamedColors[i].rgb; c.c[0] = (rgb >> 16) & 255; c.c[1] = (rgb >> 8) & 255; c.c[2] = rgb & 255; return true;
        }
        for (int i = 0; kSystemColors[i]; ++i) if (id == kSystemColors[i]) { c.space = Color::System; c.name = id; return true; }
        return false;
    }
    if (v.kind != ComponentValue::Func) return false;
    const std::string fn = lower(v.token.value);
    if (fn == "light-dark" && level >= 5) {
        std::vector<CVList> parts(1);
        for (const auto &cv : v.values) { if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Comma) parts.emplace_back(); else parts.back().push_back(cv); }
        if (parts.size() != 2) return false;
        auto one = [&](CVList &p, std::shared_ptr<Color> &dst) {
            const ComponentValue *only = nullptr; int k = 0;
            for (auto &cv : p) { if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace) continue; only = &cv; ++k; }
            if (k != 1) return false;
            dst = std::make_shared<Color>();
            return parse_color(*only, *dst, level);
        };
        c.space = Color::LightDark;
        return one(parts[0], c.light) && one(parts[1], c.dark);
    }
    Args a;
    if (!split_args(v.values, a)) return false;
    const bool modern = !a.commas;
    if (level < 4 && modern && !(a.items.size() <= 1)) return false;   // Color 3: comma syntax only
    const bool allow_none = modern && level >= 4;
    std::vector<Arg> args;
    if (fn != "color") for (auto *it : a.items) { Arg x; if (!read_arg(*it, x, allow_none)) return false; args.push_back(x); }
    if (fn == "rgb" || fn == "rgba") {
        if (a.commas) {
            if (args.size() != 3 && args.size() != 4) return false;
            const char k = args[0].kind;
            if (k != 'n' && k != 'p') return false;
            for (int i = 0; i < 3; ++i) if (args[i].kind != k) return false;
            if (args.size() == 4) { if (args[3].kind == 'n') c.alpha = args[3].v; else if (args[3].kind == 'p') c.alpha = args[3].v / 100; else return false; c.alpha = std::max(0.0, std::min(1.0, c.alpha)); }
        } else {
            if (args.size() != 3) return false;
            if (!read_alpha(a.alpha, c, true)) return false;
        }
        for (int i = 0; i < 3; ++i) {
            if (args[static_cast<size_t>(i)].kind == 'x') { c.none[i] = true; c.c[i] = 0; continue; }
            if (args[static_cast<size_t>(i)].kind == 'h') return false;
            const double x = args[static_cast<size_t>(i)].kind == 'p' ? args[static_cast<size_t>(i)].v * 2.55 : args[static_cast<size_t>(i)].v;
            c.c[i] = std::max(0.0, std::min(255.0, x));
        }
        c.space = Color::Legacy;
        return true;
    }
    if (fn == "hsl" || fn == "hsla" || fn == "hwb") {
        const bool hwb = fn == "hwb";
        if (hwb && a.commas) return false;
        if (args.size() != 3 && !(a.commas && args.size() == 4)) return false;
        if (a.commas) {
            if (!(args[0].kind == 'n' || args[0].kind == 'h') || args[1].kind != 'p' || args[2].kind != 'p') return false;
            if (level < 4 && args[0].kind == 'h') return false;
            if (args.size() == 4) { if (args[3].kind == 'n') c.alpha = args[3].v; else if (args[3].kind == 'p') c.alpha = args[3].v / 100; else return false; c.alpha = std::max(0.0, std::min(1.0, c.alpha)); }
        } else {
            if (!(args[0].kind == 'n' || args[0].kind == 'h' || args[0].kind == 'x')) return false;
            for (int i = 1; i < 3; ++i) if (!(args[static_cast<size_t>(i)].kind == 'n' || args[static_cast<size_t>(i)].kind == 'p' || args[static_cast<size_t>(i)].kind == 'x')) return false;
            if (!read_alpha(a.alpha, c, true)) return false;
        }
        const double h = args[0].kind == 'x' ? 0 : args[0].v;
        const double s = args[1].kind == 'x' ? 0 : args[1].v, l = args[2].kind == 'x' ? 0 : args[2].v;
        double rgb[3];
        if (hwb) hwb_to_rgb(h, s, l, rgb); else hsl_to_rgb(h, std::max(0.0, s), l, rgb);
        for (int i = 0; i < 3; ++i) c.c[i] = rgb[i] * 255;
        c.space = Color::Legacy;
        return true;
    }
    if (fn == "lab" || fn == "lch" || fn == "oklab" || fn == "oklch") {
        if (a.commas || args.size() != 3) return false;
        if (!read_alpha(a.alpha, c, true)) return false;
        const bool ok = fn[0] == 'o';
        const bool polar = fn.back() == 'h';
        const double lscale = ok ? 0.01 : 1.0;                                   // 100% L = 1 (ok) or 100
        const double abscale = ok ? 0.004 : 1.25;                                // 100% a/b = 0.4 or 125
        const double cscale = ok ? 0.004 : 1.5;                                  // 100% C = 0.4 or 150
        for (int i = 0; i < 3; ++i) {
            const Arg &x = args[static_cast<size_t>(i)];
            if (x.kind == 'x') { c.none[i] = true; continue; }
            if (i == 2 && polar) { if (x.kind == 'p') return false; c.c[2] = norm_hue(x.v); continue; }
            if (x.kind == 'h') return false;
            const double sc = i == 0 ? lscale : (polar ? cscale : abscale);
            c.c[i] = x.kind == 'p' ? x.v * sc : x.v;
        }
        c.space = fn == "lab" ? Color::Lab : fn == "lch" ? Color::LCH : fn == "oklab" ? Color::OKLab : Color::OKLCH;
        return true;
    }
    if (fn == "color") {
        if (a.commas || a.items.empty()) return false;
        const ComponentValue *sp = a.items[0];
        if (sp->kind != ComponentValue::Preserved || sp->token.type != Token::Ident) return false;
        const std::string s = lower(sp->token.value);
        static const struct { const char *n; Color::Space sp; } kSpaces[] = {{"srgb",Color::SRGB},{"srgb-linear",Color::SRGBLinear},
            {"display-p3",Color::DisplayP3},{"a98-rgb",Color::A98},{"prophoto-rgb",Color::ProPhoto},{"rec2020",Color::Rec2020},
            {"xyz",Color::XYZD65},{"xyz-d50",Color::XYZD50},{"xyz-d65",Color::XYZD65}};
        bool custom = level >= 5 && sp->token.value.rfind("--", 0) == 0;
        bool found = custom;
        for (auto &k : kSpaces) if (s == k.n) { c.space = k.sp; found = true; }
        if (!found) return false;
        std::vector<Arg> comps;
        for (size_t i = 1; i < a.items.size(); ++i) { Arg x; if (!read_arg(*a.items[i], x, true)) return false; if (x.kind == 'h') return false; comps.push_back(x); }
        if (!custom && comps.size() != 3) return false;
        if (custom && comps.empty()) return false;
        if (!read_alpha(a.alpha, c, true)) return false;
        if (custom) { c.space = Color::Custom; c.name = sp->token.value; }
        c.n = static_cast<int>(comps.size());
        for (size_t i = 0; i < comps.size(); ++i) {
            const double val = comps[i].kind == 'x' ? 0 : comps[i].kind == 'p' ? comps[i].v / 100 : comps[i].v;
            if (i < 4) { c.c[i] = val; c.none[i] = comps[i].kind == 'x'; } else c.extra.push_back(val);
        }
        return true;
    }
    if (fn == "device-cmyk" && level >= 5) {
        if (args.size() != 4) return false;
        if (a.commas) { for (auto &x : args) if (x.kind != 'n') return false; }
        else if (!read_alpha(a.alpha, c, true)) return false;
        for (int i = 0; i < 4; ++i) {
            const Arg &x = args[static_cast<size_t>(i)];
            if (x.kind == 'h') return false;
            if (x.kind == 'x') { c.none[i] = true; continue; }
            c.c[i] = std::max(0.0, std::min(1.0, x.kind == 'p' ? x.v / 100 : x.v));
        }
        c.n = 4; c.space = Color::DeviceCMYK;
        return true;
    }
    return false;
}
bool parse_color(const std::string &text, Color &out, int level) {
    const std::u32string src = decode_utf8(text);
    Parser p(tokenize(src));
    ComponentValue cv; int err = 0;
    if (!p.parse_component_value(cv, err)) return false;
    return parse_color(cv, out, level);
}

static std::string alpha_suffix(const Color &c) {
    if (c.alpha_none) return " / none";
    if (c.alpha >= 1) return "";
    return " / " + fmt_number(c.alpha);
}
std::string serialize_color(const Color &c, int level) {
    auto comp = [&](int i) { return c.none[i] ? std::string("none") : fmt_number(c.c[i]); };
    switch (c.space) {
    case Color::Legacy: {
        if (level >= 5) {   // as color(srgb ...)
            std::string s = "color(srgb";
            for (int i = 0; i < 3; ++i) s += " " + (c.none[i] ? std::string("none") : fmt_number(c.c[i] / 255.0));
            return s + alpha_suffix(c) + ")";
        }
        std::string r = fmt_number(c.c[0]), g = fmt_number(c.c[1]), b = fmt_number(c.c[2]);
        if (c.alpha >= 1) return "rgb(" + r + ", " + g + ", " + b + ")";
        return "rgba(" + r + ", " + g + ", " + b + ", " + fmt_number(c.alpha) + ")";
    }
    case Color::Lab: return "lab(" + comp(0) + " " + comp(1) + " " + comp(2) + alpha_suffix(c) + ")";
    case Color::LCH: return "lch(" + comp(0) + " " + comp(1) + " " + comp(2) + alpha_suffix(c) + ")";
    case Color::OKLab: return "oklab(" + comp(0) + " " + comp(1) + " " + comp(2) + alpha_suffix(c) + ")";
    case Color::OKLCH: return "oklch(" + comp(0) + " " + comp(1) + " " + comp(2) + alpha_suffix(c) + ")";
    case Color::CurrentColor: return "currentcolor";
    case Color::System: return c.name;
    case Color::LightDark: return "light-dark(" + serialize_color(*c.light, level) + ", " + serialize_color(*c.dark, level) + ")";
    default: break;
    }
    static const char *const kName[] = {"", "srgb", "srgb-linear", "display-p3", "a98-rgb", "prophoto-rgb", "rec2020", "xyz-d50", "xyz-d65"};
    std::string s = "color(";
    if (c.space == Color::DeviceCMYK) s += "device-cmyk"; else if (c.space == Color::Custom) s += c.name; else s += kName[c.space];
    for (int i = 0; i < c.n && i < 4; ++i) s += " " + comp(i);
    for (double x : c.extra) s += " " + fmt_number(x);
    return s + alpha_suffix(c) + ")";
}

// ---- conversion to sRGB (CSS Color 4 conversions.js)
namespace {
void mul(const double M[3][3], const double v[3], double o[3]) { for (int i = 0; i < 3; ++i) o[i] = M[i][0] * v[0] + M[i][1] * v[1] + M[i][2] * v[2]; }
double sgnpow(double v, double p) { return v < 0 ? -std::pow(-v, p) : std::pow(v, p); }
double lin_srgb(double v) { const double a = std::fabs(v); return a <= 0.04045 ? v / 12.92 : (v < 0 ? -1 : 1) * std::pow((a + 0.055) / 1.055, 2.4); }
double gam_srgb(double v) { const double a = std::fabs(v); return a > 0.0031308 ? (v < 0 ? -1 : 1) * (1.055 * std::pow(a, 1 / 2.4) - 0.055) : 12.92 * v; }
double lin_prophoto(double v) { const double a = std::fabs(v); return a <= 16.0 / 512 ? v / 16 : (v < 0 ? -1 : 1) * std::pow(a, 1.8); }
void lab_to_xyz(const double lab[3], double xyz[3]) {
    const double k = 24389.0 / 27, e = 216.0 / 24389;
    double f[3]; f[1] = (lab[0] + 16) / 116; f[0] = lab[1] / 500 + f[1]; f[2] = f[1] - lab[2] / 200;
    const double x = std::pow(f[0], 3) > e ? std::pow(f[0], 3) : (116 * f[0] - 16) / k;
    const double y = lab[0] > k * e ? std::pow((lab[0] + 16) / 116, 3) : lab[0] / k;
    const double z = std::pow(f[2], 3) > e ? std::pow(f[2], 3) : (116 * f[2] - 16) / k;
    xyz[0] = x * cm::D50[0]; xyz[1] = y * cm::D50[1]; xyz[2] = z * cm::D50[2];
}
void oklab_to_xyz(const double ok[3], double xyz[3]) {
    double lms[3]; mul(cm::OKLab_to_XYZ_OKLabtoLMS, ok, lms);
    for (double &x : lms) x = x * x * x;
    mul(cm::OKLab_to_XYZ_LMStoXYZ, lms, xyz);
}
void xyz_to_oklab(const double xyz[3], double ok[3]) {
    double lms[3]; mul(cm::XYZ_to_OKLab_XYZtoLMS, xyz, lms);
    for (double &x : lms) x = std::cbrt(x);
    mul(cm::XYZ_to_OKLab_LMStoOKLab, lms, ok);
}
// OKLCH -> sRGB (gamma-encoded, unclipped)
void oklch_to_srgb(double L, double C, double H, double rgb[3]) {
    const double h = H * M_PI / 180;
    double ok[3] = {L, C * std::cos(h), C * std::sin(h)}, xyz[3], lin[3];
    oklab_to_xyz(ok, xyz); mul(cm::XYZ_to_lin_sRGB, xyz, lin);
    for (int i = 0; i < 3; ++i) rgb[i] = gam_srgb(lin[i]);
}
void srgb_to_oklab(const double rgb[3], double ok[3]) {
    double lin[3] = {lin_srgb(rgb[0]), lin_srgb(rgb[1]), lin_srgb(rgb[2])}, xyz[3];
    mul(cm::lin_sRGB_to_XYZ, lin, xyz); xyz_to_oklab(xyz, ok);
}
bool in_gamut(const double rgb[3]) { const double e = 1e-6; for (int i = 0; i < 3; ++i) if (rgb[i] < -e || rgb[i] > 1 + e) return false; return true; }
// CSS Color 4, 13.2.2 "CSS gamut mapping to an RGB destination": reduce OKLCH chroma until the clipped color is within
// a just-noticeable difference (deltaEOK < 0.02) of the chroma-reduced one
void gamut_map_srgb(const double xyz65[3], double out[3]) {
    double ok[3]; xyz_to_oklab(xyz65, ok);
    const double L = ok[0], C0 = std::sqrt(ok[1] * ok[1] + ok[2] * ok[2]);
    const double H = std::atan2(ok[2], ok[1]) * 180 / M_PI;
    if (L >= 1) { out[0] = out[1] = out[2] = 1; return; }
    if (L <= 0) { out[0] = out[1] = out[2] = 0; return; }
    double cur[3]; oklch_to_srgb(L, C0, H, cur);
    if (in_gamut(cur)) { for (int i = 0; i < 3; ++i) out[i] = cur[i]; return; }
    const double JND = 0.02, eps = 0.0001;
    auto clip = [](const double in[3], double o[3]) { for (int i = 0; i < 3; ++i) o[i] = std::max(0.0, std::min(1.0, in[i])); };
    auto delta = [&](const double a[3], double Lc, double Cc) {   // deltaEOK between clipped sRGB a and the OKLCH point
        double oa[3]; srgb_to_oklab(a, oa);
        const double h = H * M_PI / 180; const double b[3] = {Lc, Cc * std::cos(h), Cc * std::sin(h)};
        return std::sqrt((oa[0] - b[0]) * (oa[0] - b[0]) + (oa[1] - b[1]) * (oa[1] - b[1]) + (oa[2] - b[2]) * (oa[2] - b[2]));
    };
    double clipped[3]; clip(cur, clipped);
    if (delta(clipped, L, C0) < JND) { for (int i = 0; i < 3; ++i) out[i] = clipped[i]; return; }
    double lo = 0, hi = C0; bool lo_in = true;
    while (hi - lo > eps) {
        const double chroma = (lo + hi) / 2;
        oklch_to_srgb(L, chroma, H, cur);
        if (lo_in && in_gamut(cur)) { lo = chroma; continue; }
        clip(cur, clipped);
        const double E = delta(clipped, L, chroma);
        if (E < JND) { if (JND - E < eps) break; lo_in = false; lo = chroma; }
        else hi = chroma;
    }
    for (int i = 0; i < 3; ++i) out[i] = clipped[i];
}
} // namespace

void color_to_srgba(const Color &c, double out[4], const double *current, bool dark) {
    out[3] = c.alpha;
    double v[3] = {c.none[0] ? 0 : c.c[0], c.none[1] ? 0 : c.c[1], c.none[2] ? 0 : c.c[2]};
    double xyz65[3], t[3];
    switch (c.space) {
    case Color::Legacy: out[0] = v[0] / 255; out[1] = v[1] / 255; out[2] = v[2] / 255; break;
    case Color::SRGB: out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; break;
    case Color::CurrentColor: if (current) { for (int i = 0; i < 4; ++i) out[i] = current[i]; } else { out[0] = out[1] = out[2] = 0; out[3] = 1; } return;
    case Color::LightDark: color_to_srgba(dark ? *c.dark : *c.light, out, current, dark); return;
    case Color::System: {   // the light palette
        const std::string &n = c.name;
        unsigned rgb = 0x000000;
        if (n == "canvas" || n == "field" || n == "window" || n == "buttonhighlight" || n == "infobackground" || n == "menu" || n == "threedhighlight" || n == "threedlightshadow") rgb = 0xffffff;
        else if (n == "linktext") rgb = 0x0000ee; else if (n == "visitedtext") rgb = 0x551a8b; else if (n == "activetext") rgb = 0xff0000;
        else if (n == "buttonface" || n == "threedface" || n == "buttonborder" || n == "scrollbar") rgb = 0xefefef;
        else if (n == "graytext" || n == "inactivecaptiontext") rgb = 0x808080; else if (n == "highlight" || n == "selecteditem") rgb = 0x3390ff;
        else if (n == "highlighttext" || n == "selecteditemtext" || n == "accentcolortext") rgb = 0xffffff; else if (n == "mark") rgb = 0xffff00;
        else if (n == "accentcolor") rgb = 0x0060df;
        out[0] = ((rgb >> 16) & 255) / 255.0; out[1] = ((rgb >> 8) & 255) / 255.0; out[2] = (rgb & 255) / 255.0; out[3] = 1;
        return;
    }
    case Color::DeviceCMYK: {   // naive conversion (no color profile)
        const double k = c.c[3];
        out[0] = (1 - c.c[0]) * (1 - k); out[1] = (1 - c.c[1]) * (1 - k); out[2] = (1 - c.c[2]) * (1 - k);
        break;
    }
    case Color::Custom: out[0] = out[1] = out[2] = 0; break;
    default: {
        // everything else through XYZ D65
        switch (c.space) {
        case Color::SRGBLinear: mul(cm::lin_sRGB_to_XYZ, v, xyz65); break;
        case Color::DisplayP3: for (int i = 0; i < 3; ++i) t[i] = lin_srgb(v[i]); mul(cm::lin_P3_to_XYZ, t, xyz65); break;
        case Color::A98: for (int i = 0; i < 3; ++i) t[i] = sgnpow(v[i], 563.0 / 256); mul(cm::lin_a98rgb_to_XYZ, t, xyz65); break;
        case Color::ProPhoto: { for (int i = 0; i < 3; ++i) t[i] = lin_prophoto(v[i]); double x50[3]; mul(cm::lin_ProPhoto_to_XYZ, t, x50); mul(cm::D50_to_D65, x50, xyz65); break; }
        case Color::Rec2020: for (int i = 0; i < 3; ++i) t[i] = sgnpow(v[i], 2.4); mul(cm::lin_2020_to_XYZ, t, xyz65); break;
        case Color::XYZD50: mul(cm::D50_to_D65, v, xyz65); break;
        case Color::XYZD65: for (int i = 0; i < 3; ++i) xyz65[i] = v[i]; break;
        case Color::Lab: case Color::LCH: {
            v[0] = std::max(0.0, std::min(100.0, v[0])); if (c.space == Color::LCH) v[1] = std::max(0.0, v[1]);
            double lab[3] = {v[0], v[1], v[2]};
            if (c.space == Color::LCH) { const double h = v[2] * M_PI / 180; lab[1] = v[1] * std::cos(h); lab[2] = v[1] * std::sin(h); }
            double x50[3]; lab_to_xyz(lab, x50); mul(cm::D50_to_D65, x50, xyz65); break;
        }
        case Color::OKLab: case Color::OKLCH: {
            v[0] = std::max(0.0, std::min(1.0, v[0])); if (c.space == Color::OKLCH) v[1] = std::max(0.0, v[1]);
            double ok[3] = {v[0], v[1], v[2]};
            if (c.space == Color::OKLCH) { const double h = v[2] * M_PI / 180; ok[1] = v[1] * std::cos(h); ok[2] = v[1] * std::sin(h); }
            oklab_to_xyz(ok, xyz65); break;
        }
        default: xyz65[0] = xyz65[1] = xyz65[2] = 0;
        }
        gamut_map_srgb(xyz65, out);
    }
    }
    for (int i = 0; i < 3; ++i) out[i] = std::max(0.0, std::min(1.0, out[i]));
    out[3] = std::max(0.0, std::min(1.0, out[3]));
}

}} // namespace ppe::css
