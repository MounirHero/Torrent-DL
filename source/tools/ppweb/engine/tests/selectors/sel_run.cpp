// our side of the selector comparison: same output shape as sel_oracle.py
#include "../../src/html_parser.hpp"
#include "../../src/css_selectors.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
using namespace ppe;
static void collect(Node *n, std::vector<Element *> &out) { for (Node *c = n->first_child; c; c = c->next) if (c->is_element()) { out.push_back(c->as_element()); collect(c, out); } }
static std::string js(const std::string &s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; }
int main(int argc, char **argv) {
    std::ifstream f(argv[1]); std::stringstream ss; ss << f.rdbuf();
    Document *doc = new Document(); doc->ref();
    TreeBuilder tb(doc, true); tb.parse(ss.str());
    std::vector<Element *> all; collect(doc, all);
    if (argc > 3) { for (size_t i = 0; i < all.size(); ++i) { std::cout << i << " " << all[i]->local_name; for (auto &a : all[i]->attrs) std::cout << " " << a.name << "=" << a.value; std::cout << "\n"; } return 0; }
    css::MatchContext mc; mc.quirks = doc->quirks == QuirksMode::Quirks;
    std::ifstream sf(argv[2]); std::string line; std::string o = "{";
    bool first = true;
    while (std::getline(sf, line)) {
        if (line.empty()) continue;
        css::SelectorList l;
        std::string v;
        if (!css::parse_selector_list(line, l)) v = "\"invalid\"";
        else { v = "["; bool f2 = true; for (size_t i = 0; i < all.size(); ++i) if (css::matches_any(l, all[i], mc)) { if (!f2) v += ","; f2 = false; v += std::to_string(i); } v += "]"; }
        if (!first) o += ","; first = false;
        o += js(line) + ":" + v;
    }
    o += ",\"__count\":" + std::to_string(all.size()) + ",\"__mode\":" + (mc.quirks ? "\"BackCompat\"" : "\"CSS1Compat\"") + "}";
    std::cout << o << "\n";
    doc->unref();
}
