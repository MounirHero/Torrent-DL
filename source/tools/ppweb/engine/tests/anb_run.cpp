#include "../src/css_anb.hpp"
#include <iostream>
using namespace ppe::css;
int main() {
    std::string nstr;
    while (std::getline(std::cin, nstr)) {
        const size_t n = std::stoul(nstr); std::string in(n, '\0'); std::cin.read(&in[0], (std::streamsize)n); std::cin.get();
        const std::u32string src = decode_utf8(in);
        Parser p(tokenize(src)); CVList l = p.parse_component_value_list();
        long a = 0, b = 0;
        if (parse_anb(l, a, b)) std::cout << "[" << a << "," << b << "]\n"; else std::cout << "null\n";
    }
}
