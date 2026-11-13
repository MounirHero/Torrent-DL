// ppweb_container_ppengine.cpp (b52) - the page renderer on ppengine instead of litehtml: the same extern "C" API the
// bridge uses (render / relayout / paint / images / geometry / hit testing / focusables), so ppweb_bridge.c and the UI
// do not change. Chosen at build time (tools/ppweb/build.sh PPWEB_RENDERER=ppengine); litehtml stays the fallback.
#include "../engine/src/html_parser.hpp"
#include "../engine/src/layout.hpp"
#include "../engine/src/paint.hpp"
#include <cairo.h>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "../engine/src/ua_sheets.inc"

using namespace ppe; using namespace ppe::css; using namespace ppe::layout;
typedef int (*ppweb_fetch_fn)(const char *url, char **body, int *len);

namespace {
ppweb_fetch_fn g_fetch = nullptr;
Document *g_doc = nullptr;
std::unique_ptr<LayoutTree> g_tree;
std::unique_ptr<StyleSheetSet> g_sheets;
std::string g_base, g_master;
int g_w = 1280, g_h = 720, g_doc_h = 0;
Resources g_res;                                   // style sheets (synchronous, through the app's fetch)
std::map<std::string, ImagePtr> g_images;          // decoded pictures by URL (fed by the bridge), canvases, video frames
std::set<std::string> g_wanted, g_asked;           // pictures the page needs / already asked for
std::deque<std::string> g_queue;
std::mutex g_imx;
ImagePtr rgba_image(const unsigned char *rgba, int w, int h) {   // straight RGBA -> premultiplied ARGB32
    auto im = std::make_shared<Image>(); im->w = w; im->h = h; im->px.resize((size_t)w * h);
    for (size_t i = 0; i < im->px.size(); ++i) {
        const unsigned r = rgba[i * 4], g = rgba[i * 4 + 1], b = rgba[i * 4 + 2], a = rgba[i * 4 + 3];
        im->px[i] = (a << 24) | ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255);
    }
    return im;
}
ImagePtr image_url(const std::string &url) {
    std::lock_guard<std::mutex> lk(g_imx);
    auto it = g_images.find(url);
    if (it != g_images.end()) return it->second;
    if (!url.empty() && url.rfind("data:", 0) != 0 && url.rfind("ppweb-", 0) != 0 && !g_asked.count(url) && !g_wanted.count(url)) { g_wanted.insert(url); g_queue.push_back(url); }
    if (url.rfind("data:", 0) == 0) {   // data: URLs decode in place
        const size_t comma = url.find(','); if (comma == std::string::npos) return nullptr;
        std::string body = url.substr(comma + 1), bytes;
        if (url.substr(0, comma).find(";base64") != std::string::npos) {
            static const std::string A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            int v = 0, bits = 0; for (char c : body) { const size_t p = A.find(c); if (p == std::string::npos) continue; v = (v << 6) | (int)p; bits += 6; if (bits >= 8) { bits -= 8; bytes += (char)((v >> bits) & 0xFF); } }
        } else { for (size_t i = 0; i < body.size(); ++i) { if (body[i] == '%' && i + 2 < body.size()) { bytes += (char)strtol(body.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; } else bytes += body[i]; } }
        auto im = std::make_shared<Image>(); if (!decode_image(bytes, *im)) im = nullptr;
        g_images[url] = im; return im;
    }
    return nullptr;
}
std::string img_src(const Element *e) {
    if (e->local_name == "canvas" && e->attr("data-ppcanvas")) return "ppweb-canvas:" + *e->attr("data-ppcanvas");
    if (e->local_name == "video" && e->attr("data-ppvideo")) return "ppweb-video:" + *e->attr("data-ppvideo");
    std::string src = e->attr("src") ? *e->attr("src") : std::string();
    if (e->local_name == "video" && e->attr("poster")) src = *e->attr("poster");
    if (src.empty() && e->attr("srcset")) { src = *e->attr("srcset"); const size_t sp = src.find_first_of(" ,"); if (sp != std::string::npos) src = src.substr(0, sp); }
    if (src.empty()) return src;
    if (src.rfind("ppweb-", 0) == 0) return src;
    return resolve_url(g_base, src);
}
void layout_now() {
    if (!g_doc) return;
    Environment env; env.width = g_w; env.height = g_h; env.scripting = true;
    g_sheets.reset(new StyleSheetSet());
    g_sheets->add(kUaCss, UserAgent, env); g_sheets->add(kUaFormsCss, UserAgent, env);
    if (g_doc->quirks == QuirksMode::Quirks) g_sheets->add(kUaQuirksCss, UserAgent, env);
    if (!g_master.empty()) g_sheets->add(g_master, UserAgent, env);
    load_document_styles(g_doc, g_base, g_res, *g_sheets, env);
    StyleContext sc; sc.sheets = g_sheets.get(); sc.env = env; sc.quirks = g_doc->quirks == QuirksMode::Quirks;
    g_tree.reset(new LayoutTree());
    g_tree->image_for = [](const Element *e) { const std::string u = img_src(e); return u.empty() ? nullptr : image_url(u); };
    g_tree->image_url = [](const std::string &u) { return image_url(resolve_url(g_base, u)); };
    build_and_layout(g_doc, sc, g_w, g_h, *g_tree);
    double h = g_h;
    for (auto &b : g_tree->boxes) if (b->rect.w > 0 || b->rect.h > 0) h = std::max(h, b->rect.y + b->rect.h);
    g_doc_h = (int)h;
}
void paint_now(unsigned char *rgba, int w, int h, int scroll) {
    if (!rgba) return;
    cairo_surface_t *s = cairo_image_surface_create_for_data(rgba, CAIRO_FORMAT_ARGB32, w, h, w * 4);
    cairo_t *cr = cairo_create(s);
    cairo_translate(cr, 0, -scroll);
    if (g_tree) paint::paint_tree(*g_tree, cr, w, std::max(h + scroll, g_doc_h));
    cairo_destroy(cr); cairo_surface_flush(s); cairo_surface_destroy(s);
    // Cairo writes B,G,R,A bytes; the bridge's page buffer is R,G,B,A
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) std::swap(rgba[i * 4], rgba[i * 4 + 2]);
}
// the element a point is on: the last (topmost) box whose rect holds it, deepest first
const Element *element_at(int x, int y) {
    if (!g_tree) return nullptr;
    const Element *best = nullptr; double best_area = 1e18;
    for (auto &b : g_tree->boxes) {
        if (!b->el) continue;
        Rect r; if (!g_tree->element_rect(b->el, r)) continue;
        if (x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) continue;
        const double area = r.w * r.h;
        if (area <= best_area) { best_area = area; best = b->el; }   // the smallest box under the point
    }
    return best;
}
const Element *with_attr(const Element *e, const char *a) { for (const Node *n = e; n; n = n->parent) if (n->is_element() && n->as_element()->attr(a)) return n->as_element(); return nullptr; }
const Element *link_of(const Element *e) { for (const Node *n = e; n; n = n->parent) if (n->is_element() && n->as_element()->is_html("a") && n->as_element()->attr("href")) return n->as_element(); return nullptr; }
char *dup(const std::string &s) { char *r = static_cast<char *>(std::malloc(s.size() + 1)); if (r) std::memcpy(r, s.c_str(), s.size() + 1); return r; }
} // namespace

extern "C" {
void ppweb_set_fetch(ppweb_fetch_fn fn) {
    g_fetch = fn;
    g_res.fetch = [](const std::string &url, std::string &bytes) {
        if (!g_fetch || url.rfind("data:", 0) == 0) return false;
        char *b = nullptr; int n = 0;
        if (!g_fetch(url.c_str(), &b, &n) || !b) { std::free(b); return false; }
        bytes.assign(b, (size_t)n); std::free(b); return true;
    };
}
void ppweb_container_init(const char *font_path) {
    if (font_path) FontManager::get().add_dir(font_path);
    FontManager::get().add_dir("/usr/share/fonts/truetype/dejavu");   // (host tests; absent on the console)
}
void ppweb_render(const char *html, const char *base_url, unsigned char *rgba, int w, int h, const char *master_css) {
    if (g_doc) { g_doc->unref(); g_doc = nullptr; }
    g_doc = new Document(); g_doc->ref();
    TreeBuilder tb(g_doc, true); tb.parse(html ? html : "");
    g_base = base_url ? base_url : ""; g_master = master_css ? master_css : "";
    g_w = w; g_h = h;
    { std::lock_guard<std::mutex> lk(g_imx); g_wanted.clear(); }
    layout_now(); paint_now(rgba, w, h, 0);
}
void ppweb_relayout(unsigned char *rgba, int w, int h, int scroll) { g_w = w; g_h = h; layout_now(); paint_now(rgba, w, h, scroll); }
void ppweb_paint_scrolled(unsigned char *rgba, int w, int h, int scroll) { paint_now(rgba, w, h, scroll); }
void ppweb_invalidate(void) {}
int ppweb_doc_height(void) { return g_doc_h; }
int ppweb_take_dirty(void) { return 0; }
// pictures: the bridge fetches what the page asked for and feeds the bytes back
int ppweb_next_image(char *url, int cap) {
    std::lock_guard<std::mutex> lk(g_imx);
    if (g_queue.empty()) return 0;
    const std::string u = g_queue.front(); g_queue.pop_front(); g_asked.insert(u);
    std::snprintf(url, (size_t)cap, "%s", u.c_str());
    return 1;
}
void ppweb_feed_image(const char *url, const unsigned char *bytes, int len) {
    auto im = std::make_shared<Image>();
    if (!bytes || len <= 0 || !decode_image(std::string((const char *)bytes, (size_t)len), *im)) im = nullptr;
    std::lock_guard<std::mutex> lk(g_imx); g_images[url ? url : ""] = im;
}
void *ppweb_image_prepare(const unsigned char *bytes, int len) {   // (decode off the engine thread)
    Image *im = new Image();
    if (!bytes || len <= 0 || !decode_image(std::string((const char *)bytes, (size_t)len), *im)) { delete im; return nullptr; }
    return im;
}
void ppweb_image_install(const char *url, void *prepared) { std::lock_guard<std::mutex> lk(g_imx); g_images[url ? url : ""] = prepared ? ImagePtr(static_cast<Image *>(prepared)) : nullptr; }
void ppweb_image_discard(void *prepared) { delete static_cast<Image *>(prepared); }
// a canvas's / video's pixels become the picture of its box
void ppweb_canvas_publish(int id, const unsigned char *rgba, int w, int h) { auto im = rgba_image(rgba, w, h); std::lock_guard<std::mutex> lk(g_imx); g_images["ppweb-canvas:" + std::to_string(id)] = im; }
void ppweb_video_publish(int id, const unsigned char *rgba, int w, int h) { auto im = rgba_image(rgba, w, h); std::lock_guard<std::mutex> lk(g_imx); g_images["ppweb-video:" + std::to_string(id)] = im; }
int ppweb_image_rgba(const char *url, const unsigned char **rgba, int *w, int *h) {   // (drawImage of a page picture: straight RGBA)
    static std::map<std::string, std::vector<unsigned char>> straight;
    std::lock_guard<std::mutex> lk(g_imx);
    auto it = g_images.find(url ? url : ""); if (it == g_images.end() || !it->second || it->second->vector_svg) return 0;
    const Image &im = *it->second; auto &v = straight[url]; v.resize(im.px.size() * 4);
    for (size_t i = 0; i < im.px.size(); ++i) { const uint32_t p = im.px[i]; const unsigned a = p >> 24; v[i * 4 + 3] = (unsigned char)a;
        for (int k = 0; k < 3; ++k) { const unsigned c = (p >> (16 - 8 * k)) & 0xFF; v[i * 4 + k] = (unsigned char)(a ? std::min(255u, c * 255 / a) : 0); } }
    *rgba = v.data(); *w = im.w; *h = im.h; return 1;
}
// what the scripts and the pad see
char *ppweb_geometry(void) {
    if (!g_tree) return nullptr;
    std::string out; out.reserve(1 << 16); char b[96];
    for (auto &kv : g_tree->box_of) {
        const Element *e = kv.first; const std::string *id = e->attr("data-ppid"); if (!id) continue;
        Rect r; if (!g_tree->element_rect(e, r)) continue;
        std::snprintf(b, sizeof b, "%s:%d,%d,%d,%d;", id->c_str(), (int)r.x, (int)r.y, (int)r.w, (int)r.h); out += b;
    }
    return dup(out);
}
int ppweb_hit(int x, int y) { const Element *e = element_at(x, y); const Element *p = e ? with_attr(e, "data-ppid") : nullptr; return p ? std::atoi(p->attr("data-ppid")->c_str()) : 0; }
int ppweb_click(int x, int y, char *out, int cap) {
    const Element *e = element_at(x, y); const Element *a = e ? link_of(e) : nullptr;
    if (!a) return 0;
    std::snprintf(out, (size_t)cap, "%s", resolve_url(g_base, *a->attr("href")).c_str());
    return 1;
}
int ppweb_link_at(int x, int y, char *out, int cap) { return ppweb_click(x, y, out, cap); }
int ppweb_hover(int x, int y, char *out, int cap) { return ppweb_click(x, y, out, cap); }
int ppweb_focusables(int *xs, int *ys, int *ws, int *hs, int cap) {
    if (!g_tree) return 0;
    int n = 0;
    for (auto &kv : g_tree->box_of) {
        if (n >= cap) break;
        const Element *e = kv.first; const std::string &t = e->local_name;
        const bool f = (t == "a" && e->attr("href")) || t == "button" || t == "input" || t == "select" || t == "textarea" || e->attr("onclick") || e->attr("tabindex") ||
                       (e->attr("role") && (*e->attr("role") == "button" || *e->attr("role") == "link" || *e->attr("role") == "tab"));
        if (!f) continue;
        Rect r; if (!g_tree->element_rect(e, r) || r.w < 4 || r.h < 4) continue;
        xs[n] = (int)r.x; ys[n] = (int)r.y; ws[n] = (int)r.w; hs[n] = (int)r.h; ++n;
    }
    return n;
}
// forms without scripts, media hand-off, frames: not handled by this renderer yet (the JS runtime covers forms / media)
int ppweb_focus(char *value, int cap) { if (cap) value[0] = 0; return 0; }
int ppweb_fill(const char *, int, char *, int, char *, int) { return 0; }
int ppweb_key(const char *) { return 0; }
int ppweb_take_media(char *, int) { return 0; }
void ppweb_media_play(void *) {}
char *ppweb_frames(void) { return dup(""); }
void ppweb_frames_forget(void) {}
void ppweb_render_frame(int, const char *, const char *, int, int) {}
int ppweb_frame_box(int, int *, int *, int *, int *) { return 0; }
int ppweb_frame_hit(int, int, int) { return 0; }
// the litehtml-only DOM path (pages without the JS runtime): not built with this renderer - the JS runtime handles them
typedef int (*ppweb_ck_get_fn)(const char *, char *, int); typedef void (*ppweb_ck_set_fn)(const char *, const char *); typedef void (*ppweb_req_fn)(int, const char *, const char *, const char *, const char *);
#ifdef PPWEB_RENDERER_PPENGINE
void ppweb_dom_set_fetch(ppweb_fetch_fn) {} void ppweb_dom_set_location(const char *) {} int ppweb_dom_tick(double) { return 0; } int ppweb_dom_has_timers(void) { return 0; }
void ppweb_dom_set_cookie_fns(ppweb_ck_get_fn, ppweb_ck_set_fn) {} void ppweb_dom_set_request(ppweb_req_fn) {}
#endif
// litehtml painter hooks (unused here)
void ppweb_alpha_push(float) {} void ppweb_alpha_pop(void) {} void ppweb_shadow(int, int, int, int, int, const char *) {}
int ppweb_layer_push(int, int, int, int) { return 0; } void ppweb_layer_effects(const char *, const char *) {} void ppweb_backdrop(int, int, int, int, const char *) {} void ppweb_layer_pop(float, float, float) {}
}
