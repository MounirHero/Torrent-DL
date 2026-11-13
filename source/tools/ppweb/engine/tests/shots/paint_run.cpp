#include "../../src/html_parser.hpp"
#include "../../src/layout.hpp"
#include "../../src/paint.hpp"
#include <cairo.h>
#include <fstream>
#include <sstream>
#include <functional>
#include <cmath>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
using namespace ppe; using namespace ppe::css; using namespace ppe::layout;
static std::string slurp(const std::string &p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void styles_text(Node *n, std::string &css) { for (Node *c = n->first_child; c; c = c->next) { if (c->is_element() && c->as_element()->is_html("style")) { for (Node *t = c->first_child; t; t = t->next) if (t->type == NodeType::Text) css += t->data; css += "\n"; } styles_text(c, css); } }
int main(int, char **argv) {
    const std::string S = argv[3];
    FontManager::get().add_dir("/usr/share/fonts/truetype/dejavu"); FontManager::get().add_dir("/usr/share/fonts/truetype/liberation");
    Document *doc = new Document(); doc->ref();
    TreeBuilder tb(doc, true); tb.parse(slurp(argv[1]));
    std::string css; styles_text(doc, css);
    StyleSheetSet sheets; Environment env;
    sheets.add(slurp(S + "/ua.css"), UserAgent, env); sheets.add(slurp(S + "/ua-forms.css"), UserAgent, env);
    if (doc->quirks == QuirksMode::Quirks) sheets.add(slurp(S + "/ua-quirks.css"), UserAgent, env);
    sheets.add(css, Author, env);
    StyleContext sc; sc.sheets = &sheets; sc.env = env; sc.quirks = doc->quirks == QuirksMode::Quirks;
    auto T0 = std::chrono::steady_clock::now();
    LayoutTree t; build_and_layout(doc, sc, 1280, 720, t);
    auto T1 = std::chrono::steady_clock::now();
    double h = 720;
    for (auto &b : t.boxes) h = std::max(h, b->rect.y + b->rect.h + (b->el && b->el->is_html("body") ? b->m[2] : 0));
    fprintf(stderr, "styles + layout %.2fs, %zu boxes, document height %.0f\n", std::chrono::duration<double>(T1 - T0).count(), t.boxes.size(), h);
    if (getenv("PPE_BIG")) {
        std::vector<const Box *> v; for (auto &b : t.boxes) if (b->el) v.push_back(b.get());
        std::sort(v.begin(), v.end(), [](const Box *a, const Box *b2) { return a->rect.y + a->rect.h > b2->rect.y + b2->rect.h; });
        for (size_t i = 0; i < v.size() && i < 6; ++i) { const Box *b = v[i]; std::string cls = b->el->attr("class") ? b->el->attr("class")->substr(0, 60) : "";
            std::string pos = b->style->v[static_cast<size_t>(prop_id("position"))].kw, hh = serialize_value(prop_id("height"), b->style->v[static_cast<size_t>(prop_id("height"))], b->style->v.data()), top = serialize_value(prop_id("top"), b->style->v[static_cast<size_t>(prop_id("top"))], b->style->v.data());
            fprintf(stderr, "  %s.%s pos=%s height=%s top=%s rect y=%.0f h=%.0f\n", b->el->local_name.c_str(), cls.c_str(), pos.c_str(), hh.c_str(), top.c_str(), b->rect.y, b->rect.h); }
    }
    if (!(h > 0) || h > 30000) h = 30000;   // cairo surfaces are limited to 32767 px
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1280, static_cast<int>(std::ceil(h)));
    cairo_t *cr = cairo_create(s);
    paint::paint_tree(t, cr, 1280, std::ceil(h));
    cairo_destroy(cr);
    cairo_surface_write_to_png(s, argv[2]);
    cairo_surface_destroy(s);
}
