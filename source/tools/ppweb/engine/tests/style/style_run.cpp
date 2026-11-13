#include "../../src/html_parser.hpp"
#include "../../src/css_cascade.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
using namespace ppe; using namespace ppe::css;
static std::string slurp(const char *p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static std::string js(const std::string &s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; }
static void styles_text(Node *n, std::string &css) {
    for (Node *c = n->first_child; c; c = c->next) {
        if (c->is_element() && c->as_element()->is_html("style")) { for (Node *t = c->first_child; t; t = t->next) if (t->type == NodeType::Text) css += t->data; css += "\n"; }
        styles_text(c, css);
    }
}
struct Ctx { StyleContext sc; std::vector<std::string> props; std::string out; bool in = false; bool first = true; };
static void walk(Element *e, const ComputedStyle *parent, Ctx &c) {
    ComputedStyle cs; compute_style(e, parent, c.sc, cs);
    if (!parent) { c.sc.root_font_size = cs.font_size(); }
    const bool was = c.in;
    if (e->attr("id") && *e->attr("id") == "__t") c.in = true;
    if (c.in) {
        if (!c.first) c.out += ","; c.first = false;
        c.out += "{";
        for (size_t i = 0; i < c.props.size(); ++i) {
            const std::string &p = c.props[i]; std::string v;
            if (p.rfind("--", 0) == 0) { auto it = cs.custom.find(p); if (it != cs.custom.end()) v = serialize_component_values(it->second); }
            else { const int id = prop_id(p); if (id >= 0) v = serialize_value(id, cs.v[static_cast<size_t>(id)], cs.v.data()); }
            c.out += (i ? "," : "") + js(p) + ":" + js(v);
        }
        c.out += "}";
    }
    for (Node *k = e->first_child; k; k = k->next) if (k->is_element()) walk(k->as_element(), &cs, c);
    c.in = was;
}
int main(int argc, char **argv) {
    std::string html = slurp(argv[1]);
    { const std::string a = "<div id=\"__t\">"; size_t p = html.find(a); if (p != std::string::npos) html.replace(p, a.size(), "<div id=\"__t\" style=\"display:none\">"); }
    Document *doc = new Document(); doc->ref();
    TreeBuilder tb(doc, true); tb.parse(html);
    std::string css; styles_text(doc, css);
    StyleSheetSet sheets; Environment env;
    sheets.add(slurp(argv[3]), UserAgent, env);
    { std::string f = argv[3]; f.replace(f.rfind("ua.css"), 6, "ua-forms.css"); sheets.add(slurp(f.c_str()), UserAgent, env); }
    if (doc->quirks == QuirksMode::Quirks) { std::string q = argv[3]; q.replace(q.rfind("ua.css"), 6, "ua-quirks.css"); sheets.add(slurp(q.c_str()), UserAgent, env); }
    sheets.add(css, Author, env);
    Ctx c; c.sc.sheets = &sheets; c.sc.env = env; c.sc.quirks = doc->quirks == QuirksMode::Quirks;
    std::stringstream ps(slurp(argv[2])); std::string l; while (std::getline(ps, l)) if (!l.empty()) c.props.push_back(l);
    c.out = "[";
    walk(doc->document_element(), nullptr, c);
    std::cout << c.out << "]\n";
    doc->unref();
}
