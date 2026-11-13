// our side: element border boxes keyed like rect_oracle.py (#id, else the tag path)
#include "../../src/html_parser.hpp"
#include "../../src/layout.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <cstdio>
using namespace ppe; using namespace ppe::css; using namespace ppe::layout;
static std::string slurp(const std::string &p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void styles_text(Node *n, std::string &css) { for (Node *c = n->first_child; c; c = c->next) { if (c->is_element() && c->as_element()->is_html("style")) { for (Node *t = c->first_child; t; t = t->next) if (t->type == NodeType::Text) css += t->data; css += "\n"; } styles_text(c, css); } }
static void walk(Element *e, const std::string &path, LayoutTree &t, std::string &out) {
    std::map<std::string, int> seen;
    for (Node *c = e->first_child; c; c = c->next) {
        if (!c->is_element()) continue;
        Element *k = c->as_element();
        const std::string tag = k->local_name;
        const int i = ++seen[tag];
        const std::string p = path + ">" + tag + (i > 1 ? "[" + std::to_string(i) + "]" : "");
        Rect r;
        if (t.element_rect(k, r)) {
            const std::string key = k->attr("id") ? "#" + *k->attr("id") : p;
            char b[256]; snprintf(b, sizeof b, "%s\"%s\":[%.3f,%.3f,%.3f,%.3f]", out.size() > 1 ? "," : "", key.c_str(), r.x, r.y, r.w, r.h);
            out += b;
        }
        walk(k, p, t, out);
    }
}
int main(int argc, char **argv) {
    const std::string S = argv[2];
    FontManager::get().add_dir(argc > 3 ? argv[3] : "/usr/share/fonts/truetype/dejavu");
    Document *doc = new Document(); doc->ref();
    TreeBuilder tb(doc, true); tb.parse(slurp(argv[1]));
    std::string css; styles_text(doc, css);
    StyleSheetSet sheets; Environment env;
    sheets.add(slurp(S + "/ua.css"), UserAgent, env); sheets.add(slurp(S + "/ua-forms.css"), UserAgent, env);
    if (doc->quirks == QuirksMode::Quirks) sheets.add(slurp(S + "/ua-quirks.css"), UserAgent, env);
    sheets.add(css, Author, env);
    StyleContext sc; sc.sheets = &sheets; sc.env = env; sc.quirks = doc->quirks == QuirksMode::Quirks;
    LayoutTree t; build_and_layout(doc, sc, 1280, 720, t);
    std::string out = "{";
    Rect r; Element *root = doc->document_element();
    if (t.element_rect(root, r)) { char b[128]; snprintf(b, sizeof b, "\"html\":[%.3f,%.3f,%.3f,%.3f]", r.x, r.y, r.w, r.h); out += b; }
    walk(root, "html", t, out);
    std::cout << out << "}\n";
}
