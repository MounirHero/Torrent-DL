#include "../../src/css_values.hpp"
#include <iostream>
using namespace ppe::css;
int main() {
    UnitContext c; c.font_size = 20; c.root_font_size = 16; c.ex = 20 * 0.5; c.vw = 1280; c.vh = 720;
    std::string l;
    while (std::getline(std::cin, l)) {
        const std::u32string s = decode_utf8(l); Parser p(tokenize(s)); ComponentValue cv; int e = 0;
        NumericValue v; LengthPct lp;
        if (!p.parse_component_value(cv, e) || !parse_numeric(cv, v, PctAs::Length) || !compute_length(v, c, lp)) { std::cout << "invalid\n"; continue; }
        // width is non-negative: negative plain values are invalid at parse time; calc() results clamp at computed time
        if (!v.is_calc && v.node->op == CalcNode::Leaf && v.node->value < 0) { std::cout << "invalid\n"; continue; }
        if (!lp.has_pct && !lp.tree && lp.px < 0) lp.px = 0;
        std::cout << serialize_length(lp) << "\n";
    }
}
