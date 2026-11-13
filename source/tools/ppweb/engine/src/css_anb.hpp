// ppengine - the <an+b> microsyntax (CSS Syntax Level 3, section 6), on component values (whitespace allowed only
// where the grammar allows it). Returns false for invalid syntax.
#pragma once
#include "css_syntax.hpp"
namespace ppe { namespace css {
bool parse_anb(const CVList &in, long &a, long &b);
}}
