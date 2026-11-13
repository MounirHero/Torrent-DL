// ppengine - CSS Color 4 / 5 values: parsing, serialization, conversion to sRGB for painting.
#pragma once
#include "css_syntax.hpp"
#include <memory>

namespace ppe { namespace css {

struct Color {
    enum Space : uint8_t { Legacy, SRGB, SRGBLinear, DisplayP3, A98, ProPhoto, Rec2020, XYZD50, XYZD65, Lab, LCH, OKLab, OKLCH,
                           DeviceCMYK, Custom, CurrentColor, System, LightDark } space = Legacy;
    double c[4] = {0, 0, 0, 0};   // components (Legacy: r g b in 0..255; others: their own units)
    bool none[4] = {false, false, false, false};
    int n = 3;                    // components in use (cmyk 4, custom any up to 4 kept)
    double alpha = 1;
    bool alpha_none = false;
    std::string name;             // custom color space (--x) / system color keyword
    std::shared_ptr<Color> light, dark;   // light-dark()
    std::vector<double> extra;    // custom color spaces with more than 4 components
};

// level 3 = CSS Color 3 syntax only (no 4/8-digit hex, no space syntax, no none); 4 = CSS Color 4; 5 = + Color 5 forms
bool parse_color(const ComponentValue &v, Color &out, int level = 5);
bool parse_color(const std::string &text, Color &out, int level = 5);
// serialization; level 5 writes sRGB colors as color(srgb ...) (as the Color 5 module does)
std::string serialize_color(const Color &c, int level = 4);
// to non-premultiplied sRGB in 0..1 (gamut clipped), for painting; current = currentcolor's value; dark: light-dark() choice
void color_to_srgba(const Color &c, double out[4], const double *current = nullptr, bool dark = false);
std::string fmt_number(double v);   // CSS serialization of a number: at most 6 decimals, no trailing zeros
extern double g_fmt_bias;           // tests only: css-parsing-tests' serializer adds 1e-7 before rounding (0 in the engine)

}} // namespace ppe::css
