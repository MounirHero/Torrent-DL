#include "../src/css_color.hpp"
#include <iostream>
using namespace ppe::css;
static std::string js(const std::string &s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; }
int main() {
    g_fmt_bias = 1e-7;   // the suite's serializer: round(value + 0.0000001, 6)
    std::string lv, nstr;
    while (std::getline(std::cin, lv) && std::getline(std::cin, nstr)) {
        const int level = std::stoi(lv);
        const size_t n = std::stoul(nstr); std::string in(n, '\0'); std::cin.read(&in[0], (std::streamsize)n); std::cin.get();
        Color c;
        const bool ok = parse_color(in, c, level);
        if (!ok) {
            // light-dark that failed: the suite expects [null, null]
            std::string t = in; for (auto &ch : t) ch = (char)tolower(ch);
            std::cout << (t.find("light-dark(") != std::string::npos ? "[null,null]" : "null") << "\n";
            continue;
        }
        if (c.space == Color::LightDark) std::cout << "[" << js(serialize_color(*c.light, level)) << "," << js(serialize_color(*c.dark, level)) << "]\n";
        else std::cout << js(serialize_color(c, level)) << "\n";
    }
}
