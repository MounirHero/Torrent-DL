// a real saved page through our engine: external style sheets, images, layout, paint -> PNG
#include "../../src/html_parser.hpp"
#include "../../src/layout.hpp"
#include "../../src/paint.hpp"
#include <cairo.h>
#include <fstream>
#include <sstream>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unistd.h>
#include <curl/curl.h>
static size_t cwr(char *p, size_t a, size_t n, void *u) { static_cast<std::string *>(u)->append(p, a * n); return a * n; }
static bool http_get(const std::string &url, std::string &out) {
    CURL *c = curl_easy_init(); if (!c) return false;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str()); curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/1");
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L); curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, cwr); curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    const bool ok = curl_easy_perform(c) == CURLE_OK; long st = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st); curl_easy_cleanup(c); return ok && st < 400;
}
#include <curl/curl.h>
static size_t cw(char *p, size_t a, size_t b, void *u) { static_cast<std::string *>(u)->append(p, a * b); return a * b; }
static bool net_get(const std::string &url, std::string &out) {
    CURL *c = curl_easy_init(); if (!c) return false; long st = 0;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str()); curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/1");
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L); curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, cw); curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    const bool ok = curl_easy_perform(c) == CURLE_OK; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st); curl_easy_cleanup(c); return ok && st < 400;
}
using namespace ppe; using namespace ppe::css; using namespace ppe::layout;
static std::string slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static std::string pct_decode(const std::string &s) { std::string o; for (size_t i = 0; i < s.size(); ++i) { if (s[i] == '%' && i + 2 < s.size()) { o += static_cast<char>(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; } else o += s[i]; } return o; }
int main(int argc, char **argv) {
    const std::string page = argv[1], out = argv[2], S = argv[3];
    const double vw = argc > 4 ? atof(argv[4]) : 412, vh = argc > 5 ? atof(argv[5]) : 915;
    auto t0 = std::chrono::steady_clock::now();
    FontManager::get().add_dir("/usr/share/fonts/truetype/dejavu");
    Resources res;
    int fetched = 0, missing = 0;
    res.fetch = [&](const std::string &url, std::string &bytes) {
        if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) { if (net_get(url, bytes)) { ++fetched; return true; } ++missing; return false; }
        if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) { if (http_get(url, bytes)) { ++fetched; return true; } ++missing; return false; }
        if (url.rfind("file://", 0) != 0) { ++missing; return false; }
        std::ifstream f(pct_decode(url.substr(7)), std::ios::binary); if (!f) { ++missing; return false; }
        std::stringstream s; s << f.rdbuf(); bytes = s.str(); ++fetched; return true;
    };
    char cwd[4096]; if (!getcwd(cwd, sizeof cwd)) return 1;
    const std::string doc_url = argc > 6 ? std::string(argv[6]) : "file://" + std::string(cwd) + "/" + page;
    Document *doc = new Document(); doc->ref();
    TreeBuilder tb(doc, true); tb.parse(slurp(page));
    auto t1 = std::chrono::steady_clock::now();
    StyleSheetSet sheets; Environment env; env.width = vw; env.height = vh; env.scripting = false;
    sheets.add(slurp(S + "/ua.css"), UserAgent, env); sheets.add(slurp(S + "/ua-forms.css"), UserAgent, env);
    if (doc->quirks == QuirksMode::Quirks) sheets.add(slurp(S + "/ua-quirks.css"), UserAgent, env);
    load_document_styles(doc, doc_url, res, sheets, env);
    auto t2 = std::chrono::steady_clock::now();
    StyleContext sc; sc.sheets = &sheets; sc.env = env; sc.quirks = doc->quirks == QuirksMode::Quirks;
    LayoutTree t;
    t.image_for = [&](const Element *e) -> ImagePtr {
        std::string src = e->attr("src") ? *e->attr("src") : std::string();
        if (src.empty() && e->attr("srcset")) { src = *e->attr("srcset"); size_t sp = src.find_first_of(" ,"); if (sp != std::string::npos) src = src.substr(0, sp); }
        if (src.empty()) return nullptr;
        return res.image(resolve_url(doc_url, src));
    };
    t.image_url = [&](const std::string &url) { return res.image(resolve_url(doc_url, url)); };
    build_and_layout(doc, sc, vw, vh, t);
    if (const char *want = getenv("PPE_FIND")) {   // debug: the display of every ancestor of the first text containing PPE_FIND
        std::vector<Node *> st{doc}; Node *hit = nullptr;
        while (!st.empty() && !hit) { Node *n = st.back(); st.pop_back(); if (n->type == NodeType::Text && n->data.find(want) != std::string::npos && n->parent && n->parent->is_element() && n->parent->as_element()->local_name != "script") { hit = n; break; }
            std::vector<Node *> kids; for (Node *c = n->first_child; c; c = c->next) kids.push_back(c); for (auto it = kids.rbegin(); it != kids.rend(); ++it) st.push_back(*it); }
        if (!hit) fprintf(stderr, "PPE_FIND: no text with \"%s\"\n", want);
        else {
            std::vector<Element *> chain; for (Node *p = hit->parent; p && p->is_element(); p = p->parent) chain.push_back(p->as_element());
            std::reverse(chain.begin(), chain.end());
            std::vector<ComputedStyle> cs(chain.size());
            const int did = prop_id("display");
            for (size_t i = 0; i < chain.size(); ++i) {
                compute_style(chain[i], i ? &cs[i - 1] : nullptr, sc, cs[i]);
                const Element *e = chain[i];
                fprintf(stderr, "%2zu %-34s display %-12s%s id=%.24s class=%.60s\n", i, e->local_name.c_str(), cs[i][did].kw.c_str(), e->attr("hidden") ? " [hidden]" : "", e->attr("id") ? e->attr("id")->c_str() : "", e->attr("class") ? e->attr("class")->c_str() : "");
            }
        }
    }
    auto t3 = std::chrono::steady_clock::now();
    if (getenv("PPE_SVG_DEBUG")) { int n = 0; for (auto &b : t.boxes) if (b->el && b->el->ns == NS::SVG && b->el->local_name == "svg" && n++ < 12) {
        const CValue &d = b->style->v[static_cast<size_t>(prop_id("display"))];
        fprintf(stderr, "svg %d: rect %.1f,%.1f %.1fx%.1f kind %d display %s ratio %.3f class=%.60s\n", n, b->rect.x, b->rect.y, b->rect.w, b->rect.h, (int)b->kind, d.kw.c_str(), b->ratio, b->el->attr("class") ? b->el->attr("class")->c_str() : ""); } }
    double h = vh;
    // the document's scrollable extent: the lowest box (content may overflow the root)
    for (auto &b : t.boxes) { if (b->rect.h > 0 || b->rect.w > 0) h = std::max(h, b->rect.y + b->rect.h); for (auto &f : b->frags) h = std::max(h, f.y + f.h); }
    h = std::min(h, 30000.0);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, static_cast<int>(vw), static_cast<int>(std::ceil(h)));
    cairo_t *cr = cairo_create(s);
    paint::paint_tree(t, cr, vw, std::ceil(h));
    cairo_destroy(cr); cairo_surface_write_to_png(s, out.c_str()); cairo_surface_destroy(s);
    auto t4 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    fprintf(stderr, "%s: parse %.0f ms, style sheets %.0f ms (%zu rules, %d files, %d not available), cascade+layout %.0f ms (%zu boxes), paint %.0f ms, height %.0f\n",
            page.c_str(), ms(t0, t1), ms(t1, t2), sheets.rules().size(), fetched, missing, ms(t2, t3), t.boxes.size(), ms(t3, t4), h);
}
