// ppengine - inline SVG painting (first version): shapes, paths (full path grammar incl. arcs), groups, transforms,
// <use>, fill / stroke with currentColor, opacity, fill-rule, viewBox + preserveAspectRatio.
#pragma once
#include "dom.hpp"
typedef struct _cairo cairo_t;
namespace ppe { namespace paint {
// draws the <svg> element into the box (x, y, w, h); current: the element's CSS color (r, g, b, a in 0..1)
struct SvgCss { std::string fill, stroke, stroke_width, fill_opacity, stroke_opacity, fill_rule; };   // computed CSS of the <svg>
void paint_svg(cairo_t *cr, const Element *svg, double x, double y, double w, double h, const double current[4], const SvgCss *css = nullptr);
}}
