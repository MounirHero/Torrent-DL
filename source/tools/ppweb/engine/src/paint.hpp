// ppengine - painting (first version): the laid-out boxes to a Cairo surface, in a simplified CSS2 Appendix E order.
#pragma once
#include "layout.hpp"
typedef struct _cairo cairo_t;
namespace ppe { namespace paint {
void paint_tree(const layout::LayoutTree &t, cairo_t *cr, double width, double height);
}}
