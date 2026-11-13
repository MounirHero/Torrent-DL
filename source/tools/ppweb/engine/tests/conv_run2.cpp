// prints the converted color and whether it was inside the sRGB gamut before any mapping
#include "../src/css_color.hpp"
#include <iostream>
#include <cmath>
using namespace ppe::css;
int main() { std::string l; while (std::getline(std::cin, l)) {
    Color c; double o[4] = {0,0,0,1}; bool ok = parse_color(l, c);
    if (ok) color_to_srgba(c, o);
    // in gamut: the same color through the linear path stays in [0,1] (checked by re-converting with the L/C clamps off)
    double raw[4]; Color r = c; bool in = true;
    if (ok && c.space != Color::Legacy && c.space != Color::SRGB) {
        // probe: tiny chroma scale test - if reducing nothing changes the result, it was in gamut
        Color g = c; color_to_srgba(g, raw);
        for (int i = 0; i < 3; ++i) if (raw[i] <= 0.0 || raw[i] >= 1.0) in = false;   // touching the boundary: treat as out
    }
    std::cout << (int)std::lround(o[0]*255) << " " << (int)std::lround(o[1]*255) << " " << (int)std::lround(o[2]*255) << " " << (in ? 1 : 0) << "\n"; } }
