// ppengine - CSS Values 4: math functions, types, unit resolution.
#include "css_values.hpp"
#include "css_color.hpp"   // fmt_number
#include <cmath>
#include <limits>
#include <algorithm>
#include <functional>

namespace ppe { namespace css {

static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }

Unit unit_from(const std::string &u0) {
    std::string u = lower(u0);
    // small / large / dynamic viewport units: one fixed viewport here
    if (u.size() >= 3 && (u[0] == 's' || u[0] == 'l' || u[0] == 'd') && u[1] == 'v') u = u.substr(1);
    static const struct { const char *n; Unit u; } k[] = {
        {"px",Unit::Px},{"cm",Unit::Cm},{"mm",Unit::Mm},{"q",Unit::Q},{"in",Unit::In},{"pt",Unit::Pt},{"pc",Unit::Pc},
        {"em",Unit::Em},{"rem",Unit::Rem},{"ex",Unit::Ex},{"rex",Unit::Rex},{"ch",Unit::Ch},{"rch",Unit::Rch},{"cap",Unit::Cap},
        {"rcap",Unit::Rcap},{"ic",Unit::Ic},{"ric",Unit::Ric},{"lh",Unit::Lh},{"rlh",Unit::Rlh},
        {"vw",Unit::Vw},{"vh",Unit::Vh},{"vi",Unit::Vi},{"vb",Unit::Vb},{"vmin",Unit::Vmin},{"vmax",Unit::Vmax},
        {"cqw",Unit::Cqw},{"cqh",Unit::Cqh},{"cqi",Unit::Cqi},{"cqb",Unit::Cqb},{"cqmin",Unit::Cqmin},{"cqmax",Unit::Cqmax},
        {"deg",Unit::Deg},{"grad",Unit::Grad},{"rad",Unit::Rad},{"turn",Unit::Turn},{"s",Unit::S},{"ms",Unit::Ms},
        {"hz",Unit::Hz},{"khz",Unit::Khz},{"dpi",Unit::Dpi},{"dpcm",Unit::Dpcm},{"dppx",Unit::Dppx},{"x",Unit::Dppx},{"fr",Unit::Fr}};
    for (auto &e : k) if (u == e.n) return e.u;
    return Unit::Unknown;
}
static bool is_length_unit(Unit u) { return u >= Unit::Px && u <= Unit::Cqmax; }
static NumType leaf_type(Unit u, PctAs pct) {
    NumType t;
    if (u == Unit::Percent) { if (pct == PctAs::Length) t.length = 1; else if (pct == PctAs::Angle) t.angle = 1; else if (pct == PctAs::None) t.percent = 1; return t; }
    if (is_length_unit(u)) t.length = 1;
    else if (u >= Unit::Deg && u <= Unit::Turn) t.angle = 1;
    else if (u == Unit::S || u == Unit::Ms) t.time = 1;
    else if (u == Unit::Hz || u == Unit::Khz) t.freq = 1;
    else if (u >= Unit::Dpi && u <= Unit::Dppx) t.res = 1;
    else if (u == Unit::Fr) t.flex = 1;
    return t;
}
static NumType add_t(NumType a, const NumType &b, int sign) {
    a.length += sign * b.length; a.angle += sign * b.angle; a.time += sign * b.time; a.freq += sign * b.freq; a.res += sign * b.res; a.flex += sign * b.flex; a.percent += sign * b.percent;
    return a;
}

// ---------------------------------------------------------------- parsing
namespace {
struct Expr {
    const CVList &v; size_t i = 0; PctAs pct;
    Expr(const CVList &l, PctAs p) : v(l), pct(p) {}
    bool ws() const { return i < v.size() && v[i].kind == ComponentValue::Preserved && v[i].token.type == Token::Whitespace; }
    void skip() { while (ws()) ++i; }
    bool end() { skip(); return i >= v.size(); }
};
bool parse_sum(Expr &e, CalcPtr &out, NumType &t);
bool parse_function(const ComponentValue &cv, PctAs pct, CalcPtr &out, NumType &t);
bool leaf(const Token &k, PctAs pct, CalcPtr &out, NumType &t) {
    auto n = std::make_shared<CalcNode>();
    if (k.type == Token::Number) { n->value = k.num; n->unit = Unit::Number; }
    else if (k.type == Token::Percentage) { n->value = k.num; n->unit = Unit::Percent; }
    else if (k.type == Token::Dimension) { n->value = k.num; n->unit = unit_from(k.unit); if (n->unit == Unit::Unknown) return false; }
    else return false;
    t = leaf_type(n->unit, pct);
    out = n;
    return true;
}
// a calc-value: number / dimension / percentage / constant / (sum) / math function
bool parse_value(Expr &e, CalcPtr &out, NumType &t) {
    e.skip();
    if (e.i >= e.v.size()) return false;
    const ComponentValue &cv = e.v[e.i++];
    if (cv.kind == ComponentValue::Preserved) {
        if (cv.token.type == Token::Ident) {
            const std::string id = lower(cv.token.value);
            auto n = std::make_shared<CalcNode>(); n->unit = Unit::Number;
            if (id == "e") n->value = M_E; else if (id == "pi") n->value = M_PI;
            else if (id == "infinity") n->value = std::numeric_limits<double>::infinity();
            else if (id == "-infinity") n->value = -std::numeric_limits<double>::infinity();
            else if (id == "nan") n->value = std::numeric_limits<double>::quiet_NaN();
            else return false;
            t = NumType(); out = n; return true;
        }
        return leaf(cv.token, e.pct, out, t);
    }
    if (cv.kind == ComponentValue::Block && cv.token.type == Token::LParen) {
        Expr in(cv.values, e.pct);
        if (!parse_sum(in, out, t) || !in.end()) return false;
        return true;
    }
    if (cv.kind == ComponentValue::Func) return parse_function(cv, e.pct, out, t);
    return false;
}
bool parse_product(Expr &e, CalcPtr &out, NumType &t) {
    CalcPtr first; NumType ft;
    if (!parse_value(e, first, ft)) return false;
    auto prod = std::make_shared<CalcNode>(); prod->op = CalcNode::Product; prod->kids.push_back(first);
    t = ft;
    for (;;) {
        const size_t save = e.i;
        e.skip();
        if (e.i >= e.v.size()) break;
        const ComponentValue &op = e.v[e.i];
        if (!(op.kind == ComponentValue::Preserved && op.token.type == Token::Delim && (op.token.delim == '*' || op.token.delim == '/'))) { e.i = save; break; }
        ++e.i;
        CalcPtr r; NumType rt;
        if (!parse_value(e, r, rt)) return false;
        if (op.token.delim == '/') { auto inv = std::make_shared<CalcNode>(); inv->op = CalcNode::Invert; inv->kids.push_back(r); r = inv; t = add_t(t, rt, -1); }
        else t = add_t(t, rt, 1);
        prod->kids.push_back(r);
    }
    out = prod->kids.size() == 1 ? first : prod;
    return true;
}
bool parse_sum(Expr &e, CalcPtr &out, NumType &t) {
    CalcPtr first; NumType ft;
    if (!parse_product(e, first, ft)) return false;
    auto sum = std::make_shared<CalcNode>(); sum->op = CalcNode::Sum; sum->kids.push_back(first);
    t = ft;
    for (;;) {
        // '+' / '-' must have whitespace on both sides
        if (!e.ws()) break;
        const size_t save = e.i;
        e.skip();
        if (e.i >= e.v.size()) break;
        const ComponentValue &op = e.v[e.i];
        if (!(op.kind == ComponentValue::Preserved && op.token.type == Token::Delim && (op.token.delim == '+' || op.token.delim == '-'))) { e.i = save; return false; }
        ++e.i;
        if (!e.ws()) return false;
        CalcPtr r; NumType rt;
        if (!parse_product(e, r, rt)) return false;
        if (!(rt == t)) return false;   // a sum needs one type
        if (op.token.delim == '-') { auto neg = std::make_shared<CalcNode>(); neg->op = CalcNode::Negate; neg->kids.push_back(r); r = neg; }
        sum->kids.push_back(r);
    }
    out = sum->kids.size() == 1 ? first : sum;
    return true;
}
// comma-separated calc-sums
bool parse_args(const CVList &v, PctAs pct, std::vector<CalcPtr> &out, std::vector<NumType> &ts, std::vector<bool> *nones = nullptr) {
    std::vector<CVList> parts(1);
    for (const auto &cv : v) { if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Comma) parts.emplace_back(); else parts.back().push_back(cv); }
    for (auto &p : parts) {
        Expr e(p, pct);
        if (nones) {   // clamp() accepts "none" for its bounds
            Expr q(p, pct); q.skip();
            if (q.i + 1 == p.size() || (q.i < p.size() && [&]{ size_t j = q.i + 1; while (j < p.size() && p[j].kind == ComponentValue::Preserved && p[j].token.type == Token::Whitespace) ++j; return j == p.size(); }())) {
                const ComponentValue &x = p[q.i];
                if (x.kind == ComponentValue::Preserved && x.token.type == Token::Ident && lower(x.token.value) == "none") { out.push_back(nullptr); ts.push_back(NumType()); nones->push_back(true); continue; }
            }
            nones->push_back(false);
        }
        CalcPtr n; NumType t;
        if (!parse_sum(e, n, t) || !e.end()) return false;
        out.push_back(n); ts.push_back(t);
    }
    return true;
}
bool parse_function(const ComponentValue &cv, PctAs pct, CalcPtr &out, NumType &t) {
    const std::string fn = lower(cv.token.value);
    auto node = std::make_shared<CalcNode>();
    std::vector<CalcPtr> a; std::vector<NumType> ts;
    auto same = [&]() { for (size_t i = 1; i < ts.size(); ++i) if (!(ts[i] == ts[0])) return false; return true; };
    if (fn == "calc" || fn == "-webkit-calc") {
        Expr e(cv.values, pct);
        if (!parse_sum(e, out, t) || !e.end()) return false;
        return true;
    }
    if (fn == "min" || fn == "max" || fn == "hypot") {
        if (!parse_args(cv.values, pct, a, ts) || a.empty() || !same()) return false;
        node->op = fn == "min" ? CalcNode::Min : fn == "max" ? CalcNode::Max : CalcNode::Hypot;
        node->kids = a; t = ts[0]; out = node; return true;
    }
    if (fn == "clamp") {
        std::vector<bool> nones;
        if (!parse_args(cv.values, pct, a, ts, &nones) || a.size() != 3 || nones[1]) return false;
        NumType tt = ts[1];
        for (int i : {0, 2}) if (!nones[static_cast<size_t>(i)] && !(ts[static_cast<size_t>(i)] == tt)) return false;
        node->op = CalcNode::Clamp; node->kids = a; t = tt; out = node; return true;
    }
    if (fn == "round") {
        // round(<strategy>?, A, B?)
        CVList rest = cv.values;
        char strat = 'n';
        {
            size_t k = 0; while (k < rest.size() && rest[k].kind == ComponentValue::Preserved && rest[k].token.type == Token::Whitespace) ++k;
            if (k < rest.size() && rest[k].kind == ComponentValue::Preserved && rest[k].token.type == Token::Ident) {
                const std::string s = lower(rest[k].token.value);
                if (s == "nearest") strat = 'n'; else if (s == "up") strat = 'u'; else if (s == "down") strat = 'd'; else if (s == "to-zero") strat = 'z'; else strat = 0;
                if (strat) {
                    size_t j = k + 1; while (j < rest.size() && rest[j].kind == ComponentValue::Preserved && rest[j].token.type == Token::Whitespace) ++j;
                    if (j >= rest.size() || !(rest[j].kind == ComponentValue::Preserved && rest[j].token.type == Token::Comma)) return false;
                    rest.erase(rest.begin(), rest.begin() + static_cast<long>(j) + 1);
                } else strat = 'n';
            }
        }
        if (!parse_args(rest, pct, a, ts) || a.empty() || a.size() > 2) return false;
        if (a.size() == 1) { if (!ts[0].is_number()) return false; auto one = std::make_shared<CalcNode>(); one->value = 1; a.push_back(one); ts.push_back(NumType()); }
        if (!same()) return false;
        node->op = CalcNode::Round; node->rounding = strat; node->kids = a; t = ts[0]; out = node; return true;
    }
    if (fn == "mod" || fn == "rem" || fn == "atan2") {
        if (!parse_args(cv.values, pct, a, ts) || a.size() != 2 || !same()) return false;
        node->op = fn == "mod" ? CalcNode::Mod : fn == "rem" ? CalcNode::Rem : CalcNode::Atan2;
        node->kids = a; t = fn == "atan2" ? NumType() : ts[0];
        if (fn == "atan2") t.angle = 1;
        out = node; return true;
    }
    if (fn == "abs" || fn == "sign") {
        if (!parse_args(cv.values, pct, a, ts) || a.size() != 1) return false;
        node->op = fn == "abs" ? CalcNode::Abs : CalcNode::Sign; node->kids = a; t = fn == "abs" ? ts[0] : NumType(); out = node; return true;
    }
    if (fn == "pow" || fn == "sqrt" || fn == "exp" || fn == "log") {
        if (!parse_args(cv.values, pct, a, ts)) return false;
        for (auto &x : ts) if (!x.is_number()) return false;
        const size_t want = fn == "pow" ? 2 : 1;
        if (fn == "log") { if (a.empty() || a.size() > 2) return false; } else if (a.size() != want) return false;
        node->op = fn == "pow" ? CalcNode::Pow : fn == "sqrt" ? CalcNode::Sqrt : fn == "exp" ? CalcNode::Exp : CalcNode::Log;
        node->kids = a; t = NumType(); out = node; return true;
    }
    if (fn == "sin" || fn == "cos" || fn == "tan" || fn == "asin" || fn == "acos" || fn == "atan") {
        if (!parse_args(cv.values, pct, a, ts) || a.size() != 1) return false;
        const bool inverse = fn[0] == 'a';
        if (inverse) { if (!ts[0].is_number()) return false; }
        else { NumType ang; ang.angle = 1; if (!ts[0].is_number() && !(ts[0] == ang)) return false; }
        node->op = fn == "sin" ? CalcNode::Sin : fn == "cos" ? CalcNode::Cos : fn == "tan" ? CalcNode::Tan : fn == "asin" ? CalcNode::Asin : fn == "acos" ? CalcNode::Acos : CalcNode::Atan;
        node->kids = a; t = NumType(); if (inverse) t.angle = 1; out = node; return true;
    }
    return false;
}
} // namespace

bool parse_numeric(const ComponentValue &cv, NumericValue &out, PctAs pct) {
    out = NumericValue();
    if (cv.kind == ComponentValue::Preserved) return leaf(cv.token, pct, out.node, out.type);
    if (cv.kind == ComponentValue::Func) { out.is_calc = true; return parse_function(cv, pct, out.node, out.type); }
    return false;
}

// ---------------------------------------------------------------- evaluation
namespace {
double to_px(Unit u, double v, const UnitContext &c) {
    switch (u) {
    case Unit::Px: return v; case Unit::Cm: return v * 96 / 2.54; case Unit::Mm: return v * 96 / 25.4; case Unit::Q: return v * 96 / 101.6;
    case Unit::In: return v * 96; case Unit::Pt: return v * 96 / 72; case Unit::Pc: return v * 16;
    case Unit::Em: return v * c.font_size; case Unit::Rem: return v * c.root_font_size;
    case Unit::Ex: return v * c.ex; case Unit::Rex: return v * c.root_font_size * 0.5;
    case Unit::Ch: return v * c.ch; case Unit::Rch: return v * c.root_font_size * 0.5;
    case Unit::Cap: return v * c.cap; case Unit::Rcap: return v * c.root_font_size * 0.7;
    case Unit::Ic: return v * c.ic; case Unit::Ric: return v * c.root_font_size;
    case Unit::Lh: return v * c.line_height; case Unit::Rlh: return v * c.root_line_height;
    case Unit::Vw: case Unit::Cqw: return v * c.vw / 100; case Unit::Vh: case Unit::Cqh: return v * c.vh / 100;
    case Unit::Vi: case Unit::Cqi: return v * (c.vertical ? c.vh : c.vw) / 100; case Unit::Vb: case Unit::Cqb: return v * (c.vertical ? c.vw : c.vh) / 100;
    case Unit::Vmin: case Unit::Cqmin: return v * std::min(c.vw, c.vh) / 100; case Unit::Vmax: case Unit::Cqmax: return v * std::max(c.vw, c.vh) / 100;
    default: return v;
    }
}
// canonical value of a leaf: lengths in px, angles in deg, times in s, frequencies in Hz, resolutions in dppx
double canon(Unit u, double v, const UnitContext &c) {
    if (is_length_unit(u)) return to_px(u, v, c);
    switch (u) {
    case Unit::Grad: return v * 0.9; case Unit::Rad: return v * 180 / M_PI; case Unit::Turn: return v * 360;
    case Unit::Ms: return v / 1000; case Unit::Khz: return v * 1000; case Unit::Dpi: return v / 96; case Unit::Dpcm: return v * 2.54 / 96;
    default: return v;
    }
}
const double kNaN = std::numeric_limits<double>::quiet_NaN();
// full numeric evaluation; percentages become pct * basis / 100 (basis NaN: unknown)
double eval(const CalcNode &n, const UnitContext &c, double basis, bool trig_deg_leafs = false) {
    switch (n.op) {
    case CalcNode::Leaf: if (n.unit == Unit::Percent) return std::isnan(basis) ? kNaN : n.value * basis / 100; return canon(n.unit, n.value, c);
    case CalcNode::Sum: { double s = 0; for (auto &k : n.kids) s += eval(*k, c, basis); return s; }
    case CalcNode::Product: { double s = 1; for (auto &k : n.kids) s *= eval(*k, c, basis); return s; }
    case CalcNode::Negate: return -eval(*n.kids[0], c, basis);
    case CalcNode::Invert: return 1 / eval(*n.kids[0], c, basis);
    case CalcNode::Min: { double m = std::numeric_limits<double>::infinity(); for (auto &k : n.kids) { const double x = eval(*k, c, basis); if (std::isnan(x)) return x; m = std::min(m, x); } return m; }
    case CalcNode::Max: { double m = -std::numeric_limits<double>::infinity(); for (auto &k : n.kids) { const double x = eval(*k, c, basis); if (std::isnan(x)) return x; m = std::max(m, x); } return m; }
    case CalcNode::Clamp: {
        const double v = eval(*n.kids[1], c, basis);
        const double lo = n.kids[0] ? eval(*n.kids[0], c, basis) : -std::numeric_limits<double>::infinity();
        const double hi = n.kids[2] ? eval(*n.kids[2], c, basis) : std::numeric_limits<double>::infinity();
        return std::max(lo, std::min(v, hi));
    }
    case CalcNode::Round: {
        const double a = eval(*n.kids[0], c, basis), b = eval(*n.kids[1], c, basis);
        if (b == 0 || std::isnan(a) || std::isnan(b)) return kNaN;
        const double q = a / b;
        double r;
        switch (n.rounding) { case 'u': r = std::ceil(q); break; case 'd': r = std::floor(q); break; case 'z': r = std::trunc(q); break; default: r = std::floor(q + 0.5); }
        return r * b;
    }
    case CalcNode::Mod: { const double a = eval(*n.kids[0], c, basis), b = eval(*n.kids[1], c, basis); if (b == 0) return kNaN; double m = std::fmod(a, b); if (m != 0 && ((m < 0) != (b < 0))) m += b; return m; }
    case CalcNode::Rem: { const double a = eval(*n.kids[0], c, basis), b = eval(*n.kids[1], c, basis); if (b == 0) return kNaN; return std::fmod(a, b); }
    case CalcNode::Abs: return std::fabs(eval(*n.kids[0], c, basis));
    case CalcNode::Sign: { const double x = eval(*n.kids[0], c, basis); return x > 0 ? 1 : x < 0 ? -1 : x; }
    case CalcNode::Pow: return std::pow(eval(*n.kids[0], c, basis), eval(*n.kids[1], c, basis));
    case CalcNode::Sqrt: return std::sqrt(eval(*n.kids[0], c, basis));
    case CalcNode::Exp: return std::exp(eval(*n.kids[0], c, basis));
    case CalcNode::Log: { const double x = eval(*n.kids[0], c, basis); return n.kids.size() > 1 ? std::log(x) / std::log(eval(*n.kids[1], c, basis)) : std::log(x); }
    case CalcNode::Hypot: { double s = 0; for (auto &k : n.kids) { const double x = eval(*k, c, basis); s += x * x; } return std::sqrt(s); }
    case CalcNode::Sin: case CalcNode::Cos: case CalcNode::Tan: {
        // the argument: an angle (canonical deg) or a number (radians)
        const CalcNode &k = *n.kids[0];
        bool angle = false;
        std::function<void(const CalcNode &)> scan = [&](const CalcNode &x) { if (x.op == CalcNode::Leaf && x.unit >= Unit::Deg && x.unit <= Unit::Turn) angle = true; for (auto &y : x.kids) if (y) scan(*y); };
        scan(k);
        double x = eval(k, c, basis); if (angle) x = x * M_PI / 180;
        return n.op == CalcNode::Sin ? std::sin(x) : n.op == CalcNode::Cos ? std::cos(x) : std::tan(x);
    }
    case CalcNode::Asin: return std::asin(eval(*n.kids[0], c, basis)) * 180 / M_PI;
    case CalcNode::Acos: return std::acos(eval(*n.kids[0], c, basis)) * 180 / M_PI;
    case CalcNode::Atan: return std::atan(eval(*n.kids[0], c, basis)) * 180 / M_PI;
    case CalcNode::Atan2: return std::atan2(eval(*n.kids[0], c, basis), eval(*n.kids[1], c, basis)) * 180 / M_PI;
    }
    return kNaN;
}
bool has_pct(const CalcNode &n) { if (n.op == CalcNode::Leaf) return n.unit == Unit::Percent; for (auto &k : n.kids) if (k && has_pct(*k)) return true; return false; }
// linear form px + pct (false when % sits inside a non-linear function)
bool linear(const CalcNode &n, const UnitContext &c, double &px, double &pct) {
    switch (n.op) {
    case CalcNode::Leaf: if (n.unit == Unit::Percent) { px = 0; pct = n.value; } else { px = canon(n.unit, n.value, c); pct = 0; } return true;
    case CalcNode::Sum: { px = pct = 0; for (auto &k : n.kids) { double a, b; if (!linear(*k, c, a, b)) return false; px += a; pct += b; } return true; }
    case CalcNode::Negate: { if (!linear(*n.kids[0], c, px, pct)) return false; px = -px; pct = -pct; return true; }
    case CalcNode::Product: {
        // at most one factor may carry the dimension; the others are plain numbers
        double sp = 1, spct = 0, spx = 0; bool dim = false;
        for (auto &k : n.kids) {
            if (has_pct(*k) || (k->op == CalcNode::Leaf && is_length_unit(k->unit)) || !std::isfinite(eval(*k, c, kNaN))) {
                double a, b; if (dim || !linear(*k, c, a, b)) return false; dim = true; spx = a; spct = b;
            } else sp *= eval(*k, c, kNaN);
        }
        if (!dim) { px = sp; pct = 0; return true; }
        px = spx * sp; pct = spct * sp; return true;
    }
    default:
        if (has_pct(n)) return false;
        px = eval(n, c, kNaN); pct = 0; return true;
    }
}
// a copy with every non-percentage leaf turned into its canonical value (px for lengths)
CalcPtr absolutize(const CalcPtr &n, const UnitContext &c) {
    if (!n) return n;
    auto m = std::make_shared<CalcNode>(*n);
    if (m->op == CalcNode::Leaf) { if (m->unit != Unit::Percent && m->unit != Unit::Number) { m->value = canon(m->unit, m->value, c); m->unit = is_length_unit(n->unit) ? Unit::Px : n->unit; } return m; }
    for (auto &k : m->kids) k = absolutize(k, c);
    return m;
}
} // namespace

double LengthPct::resolve(double basis) const {
    if (tree) { UnitContext c; return eval(*tree, c, basis); }
    return px + (has_pct ? pct * basis / 100 : 0);
}
bool compute_length(const NumericValue &v, const UnitContext &c, LengthPct &out) {
    out = LengthPct();
    NumType want; want.length = 1;
    if (!(v.type == want)) {
        // a plain 0 is a valid length
        if (!(v.node->op == CalcNode::Leaf && v.node->unit == Unit::Number && v.node->value == 0 && !v.is_calc)) return false;
        return true;
    }
    if (!has_pct(*v.node)) {
        out.px = eval(*v.node, c, kNaN);
        // infinite / NaN results clamp to the largest length the engine represents (as browsers do: 33554428px)
        const double kMax = 33554428;
        if (std::isnan(out.px)) out.px = 0;
        out.px = std::max(-kMax, std::min(kMax, out.px));
        return true;
    }
    double px, pct;
    if (linear(*v.node, c, px, pct)) { out.px = px; out.pct = pct; out.has_pct = true; return true; }
    out.tree = absolutize(v.node, c); out.has_pct = true;
    return true;
}
bool compute_number(const NumericValue &v, const UnitContext &c, double &out) {
    if (!v.type.is_number()) return false;
    out = eval(*v.node, c, 1);     // a % that resolves as a number: 50% -> 0.5
    return true;
}
bool compute_angle_deg(const NumericValue &v, const UnitContext &c, double &out) {
    NumType want; want.angle = 1;
    if (!(v.type == want)) { if (v.node->op == CalcNode::Leaf && v.node->unit == Unit::Number && v.node->value == 0 && !v.is_calc) { out = 0; return true; } return false; }
    out = eval(*v.node, c, kNaN);
    return true;
}
bool compute_time_s(const NumericValue &v, const UnitContext &c, double &out) {
    NumType want; want.time = 1;
    if (!(v.type == want)) return false;
    out = eval(*v.node, c, kNaN);
    return true;
}

static std::string ser_node(const CalcNode &n, bool top);
static std::string ser_leaf(const CalcNode &n) {
    std::string u = n.unit == Unit::Percent ? "%" : n.unit == Unit::Px ? "px" : n.unit == Unit::Deg ? "deg" : n.unit == Unit::S ? "s" : "";
    return fmt_number(n.value) + u;
}
static std::string ser_node(const CalcNode &n, bool top) {
    switch (n.op) {
    case CalcNode::Leaf: return ser_leaf(n);
    case CalcNode::Sum: {
        std::string s = top ? "calc(" : "(";
        for (size_t i = 0; i < n.kids.size(); ++i) {
            const CalcNode &k = *n.kids[i];
            if (i == 0) s += ser_node(k, false);
            else if (k.op == CalcNode::Negate) s += " - " + ser_node(*k.kids[0], false);
            else s += " + " + ser_node(k, false);
        }
        return s + ")";
    }
    case CalcNode::Product: { std::string s = top ? "calc(" : ""; for (size_t i = 0; i < n.kids.size(); ++i) { if (i) s += n.kids[i]->op == CalcNode::Invert ? " / " : " * "; s += n.kids[i]->op == CalcNode::Invert ? ser_node(*n.kids[i]->kids[0], false) : ser_node(*n.kids[i], false); } return top ? s + ")" : s; }
    case CalcNode::Negate: return top ? "calc(-1 * " + ser_node(*n.kids[0], false) + ")" : "(-1 * " + ser_node(*n.kids[0], false) + ")";
    case CalcNode::Invert: return "(1 / " + ser_node(*n.kids[0], false) + ")";
    default: {
        static const char *const names[] = {"", "", "", "", "", "min", "max", "clamp", "round", "mod", "rem", "abs", "sign", "pow", "sqrt", "hypot", "log", "exp", "sin", "cos", "tan", "asin", "acos", "atan", "atan2"};
        std::string s = names[n.op]; s += "(";
        if (n.op == CalcNode::Round && n.rounding != 'n') s += n.rounding == 'u' ? "up, " : n.rounding == 'd' ? "down, " : "to-zero, ";
        for (size_t i = 0; i < n.kids.size(); ++i) { if (i) s += ", "; s += n.kids[i] ? ser_node(*n.kids[i], true) : "none"; }
        return s + ")";
    }
    }
}
std::string serialize_length(const LengthPct &l) {
    if (l.tree) return ser_node(*l.tree, true);
    if (!l.has_pct) return fmt_number(l.px) + "px";
    if (l.px == 0) return fmt_number(l.pct) + "%";
    return "calc(" + fmt_number(l.pct) + "% " + (l.px < 0 ? "- " : "+ ") + fmt_number(std::fabs(l.px)) + "px)";
}

}} // namespace ppe::css
