// reads cases: "<context or empty>\n<scripting 0|1>\n<byte count>\n<bytes>\n"; prints the html5lib tree + "\x01END"
#include "../src/html_parser.hpp"
#include <iostream>
using namespace ppe;
int main() {
    std::string ctx, scr, nstr;
    while (std::getline(std::cin, ctx) && std::getline(std::cin, scr) && std::getline(std::cin, nstr)) {
        const size_t n = std::stoul(nstr);
        std::string in(n, '\0'); std::cin.read(&in[0], (std::streamsize)n); std::cin.get();
        Document *doc = new Document(); doc->ref();
        TreeBuilder tb(doc, scr == "1");
        std::string out;
        if (ctx.empty()) { tb.parse(in); out = serialize_tree(doc); }
        else {
            NS ns = NS::HTML; std::string local = ctx;
            if (ctx.rfind("svg ", 0) == 0) { ns = NS::SVG; local = ctx.substr(4); }
            else if (ctx.rfind("math ", 0) == 0) { ns = NS::MathML; local = ctx.substr(5); }
            Element *root = tb.parse_fragment(in, local, ns);
            out = serialize_tree(root);
        }
        std::cout << out << "\x01" "END\n";
        doc->unref();
    }
}
