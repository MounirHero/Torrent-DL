// ppengine - CSS Values and Units Level 4: numeric values, math functions (calc() and friends) with type checking,
// resolution of relative units, and lengths that keep their percentage part until layout knows the basis.
#pragma once
#include "css_syntax.hpp"
#include <memory>

namespace ppe { namespace css {

enum class Unit : uint8_t {
    Number, Percent,
    Px, Cm, Mm, Q, In, Pt, Pc,                                  // absolute lengths
    Em, Rem, Ex, Rex, Ch, Rch, Cap, Rcap, Ic, Ric, Lh, Rlh,     // font-relative
    Vw, Vh, Vi, Vb, Vmin, Vmax,                                 // viewport (sv / lv / dv map here: a fixed viewport)
    Cqw, Cqh, Cqi, Cqb, Cqmin, Cqmax,                           // container (no containers yet: like the small viewport)
    Deg, Grad, Rad, Turn, S, Ms, Hz, Khz, Dpi, Dpcm, Dppx, Fr,
    Unknown
};
// the dimension a value has (CSS Values 4 "type"): powers of each base type; percent carries its hint separately
struct NumType {
    signed char length = 0, angle = 0, time = 0, freq = 0, res = 0, flex = 0, percent = 0;
    bool operator==(const NumType &o) const { return length == o.length && angle == o.angle && time == o.time && freq == o.freq && res == o.res && flex == o.flex && percent == o.percent; }
    bool is_number() const { return !length && !angle && !time && !freq && !res && !flex && !percent; }
};
struct CalcNode;
using CalcPtr = std::shared_ptr<CalcNode>;
struct CalcNode {
    enum Op : uint8_t { Leaf, Sum, Product, Negate, Invert, Min, Max, Clamp, Round, Mod, Rem, Abs, Sign, Pow, Sqrt, Hypot, Log, Exp,
                        Sin, Cos, Tan, Asin, Acos, Atan, Atan2 } op = Leaf;
    double value = 0; Unit unit = Unit::Number;   // Leaf
    char rounding = 'n';                            // round(): n nearest, u up, d down, z to-zero
    std::vector<CalcPtr> kids;
};

// what percentages are resolved against for a property (decides whether % is allowed and its type)
enum class PctAs : uint8_t { None, Length, Number, Angle };

struct NumericValue {
    CalcPtr node;               // the specified value (a leaf for a plain token)
    NumType type;
    bool is_calc = false;
};
// parse one component value as a number / dimension / percentage / math function. allow_pct: how % behaves.
bool parse_numeric(const ComponentValue &cv, NumericValue &out, PctAs pct_as = PctAs::Length);

// everything needed to turn relative units into px
struct UnitContext {
    double font_size = 16, root_font_size = 16, line_height = 19.2, root_line_height = 19.2;
    double ex = 8, ch = 8, cap = 11.2, ic = 16;    // of the current font (ex ~0.5em, ch ~0.5em without metrics)
    double vw = 1280, vh = 720;                    // viewport (px)
    bool vertical = false;                         // writing mode: vi / vb
};
// a computed <length-percentage>: px + pct% when linear (pct = 0 and !has_pct for a plain length); otherwise a tree whose
// non-percentage leaves are px (resolved at layout time with the basis)
struct LengthPct {
    double px = 0, pct = 0;
    bool has_pct = false;
    CalcPtr tree;               // non-linear in % (min(50%, 10px), ...): evaluated by resolve()
    double resolve(double basis) const;
    bool is_zero() const { return !tree && px == 0 && (!has_pct || pct == 0); }
};
// compute a numeric value: relative lengths to px, angles to deg, times to s. Returns false if the result's type does
// not fit (e.g. a length where a number is wanted). Range clamping is the caller's (property's) business.
bool compute_length(const NumericValue &v, const UnitContext &ctx, LengthPct &out);
bool compute_number(const NumericValue &v, const UnitContext &ctx, double &out);        // numbers (and % as number/100 if pct_as Number)
bool compute_angle_deg(const NumericValue &v, const UnitContext &ctx, double &out);
bool compute_time_s(const NumericValue &v, const UnitContext &ctx, double &out);
std::string serialize_length(const LengthPct &l);     // "10px", "50%", "calc(50% + 10px)"
Unit unit_from(const std::string &u);

}} // namespace ppe::css
