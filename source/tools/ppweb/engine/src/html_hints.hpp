// ppengine - HTML presentational hints (HTML rendering section): legacy attributes mapped to CSS declarations, applied in
// the author presentational-hint origin (specificity 0, before every author style sheet).
#pragma once
#include "dom.hpp"
#include <string>
namespace ppe {
std::string presentational_hints(const Element *e, bool quirks);   // "prop: value; ..." (empty: none)
bool parse_legacy_color(const std::string &in, unsigned &rgb);      // the "rules for parsing a legacy color value"
}
