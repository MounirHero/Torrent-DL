#include "../src/css_color.hpp"
#include <iostream>
#include <cmath>
using namespace ppe::css;
int main() { std::string l; while (std::getline(std::cin, l)) { Color c; double o[4] = {0,0,0,1}; if (parse_color(l, c)) color_to_srgba(c, o); std::cout << (int)std::lround(o[0]*255) << " " << (int)std::lround(o[1]*255) << " " << (int)std::lround(o[2]*255) << "\n"; } }
