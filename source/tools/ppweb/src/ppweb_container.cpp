// ppweb_container.cpp — litehtml document_container that rasters a page into an RGBA buffer, using freetype for glyphs.
// The buffer is what nsb_frame_lock() returns and PS Play uploads as an OpenGL texture. Fase 2: real HTML/CSS layout and
// paint (text, boxes, borders, solid/gradient fills). Images and the QuickJS DOM come next. No Vulkan: a software raster
// to RGBA, drawn by PS Play's existing OpenGL path.
#include "litehtml.h"
#include "el_image.h"   // b51: el_input derives from it
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <cstring>
#include <strings.h>
#include <cctype>
#include <cmath>
#include <algorithm>
#include <map>
#include <chrono>
#include <set>
#include <vector>
#include <string>

/* image decode helpers (ppweb_image.c): bytes -> RGBA. 1 on success. */
extern "C" int ppweb_decode_image(const unsigned char *data, int len, unsigned char **rgba, int *w, int *h);
extern "C" void ppweb_last_natural(int *w, int *h);   // b49: an SVG's own size (its pixels are rastered larger)
extern "C" int ppweb_woff2_to_ttf(const unsigned char *data, int len, unsigned char **out, int *out_len);   // b51
#include <hb.h>
#include <hb-ft.h>   // b51: HarfBuzz shapes the text (kerning, ligatures: Material Icons' "search" -> its icon)
#include <unordered_map>
extern "C" void ppweb_dom_init(void);
extern "C" { typedef int (*ppweb_fetch_fn)(const char *url, char **body, int *len); }
static ppweb_fetch_fn g_fetch = nullptr;   // set by the bridge (PS Play's http client); body is malloc'd
extern "C" int ppweb_dom_run(const char *const *scripts, int n);
extern "C" int ppweb_dom_click(void *element);
extern "C" int ppweb_dom_event(void *element, const char *type, const char *key);
static int g_dom_dirty = 0;   // Fase 5: a click handler changed the DOM -> the bridge lays out again

namespace ppweb {

// is (x, y) inside the box with these corner radii (elliptical corners)
static bool in_rounded(float x, float y, const litehtml::position &b, const litehtml::border_radiuses &r) {
    auto corner = [&](float cx, float cy, float rx, float ry) { if (rx <= 0 || ry <= 0) return true; float dx = (x - cx) / rx, dy = (y - cy) / ry; return dx * dx + dy * dy <= 1.0f; };
    const float L = (float)b.x, T = (float)b.y, R = (float)(b.x + b.width), B = (float)(b.y + b.height);
    if (x < L + (float)r.top_left_x && y < T + (float)r.top_left_y) return corner(L + (float)r.top_left_x, T + (float)r.top_left_y, (float)r.top_left_x, (float)r.top_left_y);
    if (x > R - (float)r.top_right_x && y < T + (float)r.top_right_y) return corner(R - (float)r.top_right_x, T + (float)r.top_right_y, (float)r.top_right_x, (float)r.top_right_y);
    if (x > R - (float)r.bottom_right_x && y > B - (float)r.bottom_right_y) return corner(R - (float)r.bottom_right_x, B - (float)r.bottom_right_y, (float)r.bottom_right_x, (float)r.bottom_right_y);
    if (x < L + (float)r.bottom_left_x && y > B - (float)r.bottom_left_y) return corner(L + (float)r.bottom_left_x, B - (float)r.bottom_left_y, (float)r.bottom_left_x, (float)r.bottom_left_y);
    return true;
}
// a colour along the gradient stops at t (0..1)
static litehtml::web_color grad_at(const std::vector<litehtml::background_layer::color_point> &cp, float t) {
    if (cp.empty()) return litehtml::web_color(0, 0, 0, 0);
    if (t <= cp.front().offset) return cp.front().color;
    if (t >= cp.back().offset) return cp.back().color;
    for (std::size_t i = 1; i < cp.size(); i++)
        if (t <= cp[i].offset) {
            const auto &a = cp[i - 1], &b = cp[i];
            const float span = b.offset - a.offset, k = span > 1e-6f ? (t - a.offset) / span : 0.0f;
            auto mix = [&](int x, int y) { return (unsigned char)std::lround(x + (y - x) * k); };
            return litehtml::web_color(mix(a.color.red, b.color.red), mix(a.color.green, b.color.green), mix(a.color.blue, b.color.blue), mix(a.color.alpha, b.color.alpha));
        }
    return cp.back().color;
}
struct Canvas {
    unsigned char *px = nullptr;   // RGBA
    int w = 0, h = 0;
    int cy0 = 0, cy1 = 1 << 30;    // Fase 7: rows that may be written (the strip a scroll exposed)
    // b51: overflow:hidden / clip - litehtml asks set_clip / del_clip; the current clip is the intersection of the stack
    int kx0 = 0, ky0 = 0, kx1 = 1 << 30, ky1 = 1 << 30;
    int alpha = 256;   // b51: opacity of what is being drawn (256 = 1.0), the product of the open opacity layers
    int ox = 0, oy = 0;   // b51: the page point at pixel (0, 0) - a transform layer covers only its element's box
    bool layer = false;   // b51: a transparent layer: "over" keeps the alpha (composited later, turned / scaled)
    std::vector<int> alphas;
    std::vector<litehtml::position> clips;
    void clip_recalc() {
        kx0 = 0; ky0 = 0; kx1 = 1 << 30; ky1 = 1 << 30;
        for (const auto &c : clips) { kx0 = std::max(kx0, (int)c.x); ky0 = std::max(ky0, (int)c.y); kx1 = std::min(kx1, (int)(c.x + c.width)); ky1 = std::min(ky1, (int)(c.y + c.height)); }
    }
    void blend(int x, int y, litehtml::web_color c, int a /*0..255*/) {
        if (y < cy0 || y >= cy1 || a <= 0) return;
        if (x < kx0 || x >= kx1 || y < ky0 || y >= ky1) return;
        x -= ox; y -= oy;
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        if (alpha < 256) { a = a * alpha >> 8; if (a <= 0) return; }
        unsigned char *p = px + (y * w + x) * 4;
        if (layer && a < 255) {   // b51: source over a transparent pixel
            const int da = p[3], oa = a + da * (255 - a) / 255;
            if (oa <= 0) return;
            p[0] = (unsigned char)((c.red * a + p[0] * da * (255 - a) / 255) / oa);
            p[1] = (unsigned char)((c.green * a + p[1] * da * (255 - a) / 255) / oa);
            p[2] = (unsigned char)((c.blue * a + p[2] * da * (255 - a) / 255) / oa);
            p[3] = (unsigned char)oa;
            return;
        }
        if (a >= 255) { p[0] = c.red; p[1] = c.green; p[2] = c.blue; p[3] = 255; return; }   // b47 opt: opaque = store
        int ia = 255 - a;
        p[0] = (unsigned char)((p[0] * ia + c.red   * a) / 255);
        p[1] = (unsigned char)((p[1] * ia + c.green * a) / 255);
        p[2] = (unsigned char)((p[2] * ia + c.blue  * a) / 255);
        p[3] = 255;
    }
    // Fase 5: the layer's box, rounded, clipped to clip_box, coloured per pixel
    template <class F> void fill_layer(const litehtml::background_layer &L, F colour) {
        const litehtml::position &b = L.border_box;
        int x0 = std::max(ox, (int)b.x), y0 = std::max(oy, (int)b.y), x1 = std::min(ox + w, (int)(b.x + b.width)), y1 = std::min(oy + h, (int)(b.y + b.height));   // b51: + the origin
        if ((float)L.clip_box.width > 0 && (float)L.clip_box.height > 0) {
            x0 = std::max(x0, (int)L.clip_box.x); y0 = std::max(y0, (int)L.clip_box.y);
            x1 = std::min(x1, (int)(L.clip_box.x + L.clip_box.width)); y1 = std::min(y1, (int)(L.clip_box.y + L.clip_box.height));
        }
        const bool rounded = (float)L.border_radius.top_left_x > 0 || (float)L.border_radius.top_right_x > 0 || (float)L.border_radius.bottom_left_x > 0 || (float)L.border_radius.bottom_right_x > 0;
        y0 = std::max(std::max(y0, cy0), ky0); y1 = std::min(std::min(y1, cy1), ky1);   // b47 opt: only the rows that may be written
        x0 = std::max(x0, kx0); x1 = std::min(x1, kx1);   // b51: and inside the clip
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                if (rounded && !in_rounded(x + 0.5f, y + 0.5f, b, L.border_radius)) continue;
                const litehtml::web_color c = colour((float)x + 0.5f, (float)y + 0.5f);
                blend(x, y, c, c.alpha);
            }
    }
    void fill_rect(litehtml::position r, litehtml::web_color c) {
        int a = c.alpha;
        if (a <= 0) return;
        int x0 = std::max(std::max(ox, kx0), (int)r.x), y0 = std::max(std::max(std::max(oy, cy0), ky0), (int)r.y), x1 = std::min(std::min(ox + w, kx1), (int)(r.x + r.width)), y1 = std::min(std::min(std::min(oy + h, cy1), ky1), (int)(r.y + r.height));
        if (x1 <= x0 || y1 <= y0) return;
        if (a >= 255 && alpha >= 256 && ox == 0 && oy == 0) {   // b47 opt: one row built, then copied
            unsigned char *row = px + ((std::size_t)y0 * w + x0) * 4;
            for (int x = 0; x < x1 - x0; x++) { row[x * 4] = c.red; row[x * 4 + 1] = c.green; row[x * 4 + 2] = c.blue; row[x * 4 + 3] = 255; }
            for (int y = y0 + 1; y < y1; y++) std::memcpy(px + ((std::size_t)y * w + x0) * 4, row, (std::size_t)(x1 - x0) * 4);
            return;
        }
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                blend(x, y, c, a);
    }
};

// Fase 6: one decoded glyph, cached per font (FT_Load_Char + render once, then a blit)
struct Glyph { std::vector<unsigned char> a; int w = 0, h = 0, left = 0, top = 0, adv = 0; std::vector<unsigned char> rgba; };   // rgba: a colour glyph (emoji)
struct Font {
    Font *fallback = nullptr;   // b51: DejaVu at the same size, for words the web font has no glyphs for
    Font *extra[3] = {nullptr, nullptr, nullptr};   // b51: CJK (SC), Korean, emoji at this size - made when a character needs them
    bool color = false;         // b51: the emoji face (colour bitmaps at a fixed size)
    double scale = 1.0;         // b51: the emoji strike -> this size
    FT_Face face = nullptr;
    int size = 16;
    bool underline = false, strike = false;
    bool fake_bold = false, fake_italic = false;   // no real face of that style: synthesized
    bool invisible = false;   // b49: an icon font we could not load - its ligature text ("menu", "search") is not drawn
    std::map<unsigned, Glyph> glyphs;
    hb_font_t *hb = nullptr;                          // b51
    std::unordered_map<unsigned, Glyph> gglyphs;      // b51: by glyph index (what the shaper gives)
    std::unordered_map<std::string, int> widths;      // b51: shaped word widths
};
// next code point of a UTF-8 string (invalid bytes -> U+FFFD), advancing p
static unsigned utf8_next(const unsigned char *&p) {
    unsigned c = *p++;
    if (c < 0x80) return c;
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (!n) return 0xFFFD;
    unsigned cp = c & (0x3F >> n);
    for (int i = 0; i < n; i++) { if ((*p & 0xC0) != 0x80) return 0xFFFD; cp = (cp << 6) | (*p++ & 0x3F); }
    return cp;
}
struct Img { std::vector<unsigned char> rgba; int w = 0, h = 0, ow = 0, oh = 0; bool tried = false; };   // ow/oh: the natural size (layout)

// Fase 8: <video> / <audio> / <iframe> / <embed> - a box of their own size (width / height attributes, like <img>);
// the container paints a poster / play button / frame card over it, and a click hands the media to PS Play's player
class el_media : public litehtml::html_tag {
  public:
    explicit el_media(const std::shared_ptr<litehtml::document> &doc) : litehtml::html_tag(doc) {}
    void parse_attributes() override {
        // b51: width / height attributes become an inline style (author level: above the master CSS's 300 x 150)
        std::string add;
        auto dim = [&](const char *k) { const char *v = get_attr(k); if (!v || !*v) return; std::string t = v; if (t.find_first_not_of("0123456789.") == std::string::npos) t += "px"; add += std::string(k) + ":" + t + ";"; };
        dim("width"); dim("height");
        if (!add.empty()) { const char *st = get_attr("style"); set_attr("style", (add + (st ? st : "")).c_str()); }
        litehtml::html_tag::parse_attributes();
        if (const char *poster = get_attr("poster")) get_document()->container()->load_image(poster, nullptr, false);   // fetched like an <img>
    }
};
// b51: <input> / <textarea> / <select> as replaced boxes with an intrinsic size (like a picture): litehtml gives a void
// element no height, so a site's text field collapsed to nothing (PyPI's search box vanished). The size is a fake
// picture "ppweb-input:<w>x<h>"; the site's CSS width / height / padding still apply; the text is painted after
class el_input : public litehtml::el_image {
  public:
    explicit el_input(const std::shared_ptr<litehtml::document> &doc) : litehtml::el_image(doc) {}
    void parse_attributes() override {
        const char *t = get_tagName();
        std::string ty = get_attr("type") ? get_attr("type") : "";
        for (char &c : ty) c = (char)std::tolower((unsigned char)c);
        const char *sz = "220x36";
        if (t && !strcasecmp(t, "textarea")) sz = "320x72";
        else if (t && !strcasecmp(t, "select")) sz = "200x36";
        else if (ty == "checkbox" || ty == "radio") sz = "16x16";
        else if (ty == "submit" || ty == "button" || ty == "reset") sz = "96x36";
        else if (ty == "range") sz = "160x20";
        set_attr("src", (std::string("ppweb-input:") + sz).c_str());
        litehtml::el_image::parse_attributes();
    }
};
// b51: <canvas> - a replaced box whose picture is what the page drew ("ppweb-canvas:<data-ppcanvas>"), sized by its
// width / height attributes (300 x 150 by default) like a browser does
std::map<int, std::pair<int, int>> g_canvas_sizes;
class el_canvas : public litehtml::el_image {
  public:
    explicit el_canvas(const std::shared_ptr<litehtml::document> &doc) : litehtml::el_image(doc) {}
    void parse_attributes() override {
        const char *id = get_attr("data-ppcanvas");
        set_attr("src", (std::string("ppweb-canvas:") + (id ? id : "0")).c_str());
        const char *w = get_attr("width"), *h = get_attr("height");
        if (id) g_canvas_sizes[std::atoi(id)] = {w ? std::atoi(w) : 300, h ? std::atoi(h) : 150};
        litehtml::el_image::parse_attributes();
    }
};
// b51: <img> that draws with its object-fit (cover / contain / none / scale-down; fill is the default)
static std::string g_cur_fit, g_cur_pos;
static double g_cur_rot = 0;   // b51: degrees, clockwise
class el_img : public litehtml::el_image {
  public:
    explicit el_img(const std::shared_ptr<litehtml::document> &doc) : litehtml::el_image(doc) {}
    void draw(litehtml::uint_ptr hdc, litehtml::pixel_t x, litehtml::pixel_t y, const litehtml::position *clip, const std::shared_ptr<litehtml::render_item> &ri) override {
        static const litehtml::string_id k_of = litehtml::_id("--pp-of"), k_op = litehtml::_id("--pp-op");
        litehtml::css_token_vector v;
        g_cur_fit.clear(); g_cur_pos.clear();
        if (get_custom_property(k_of, v)) { for (auto &t : v) g_cur_fit += t.get_repr(); }
        v.clear();
        if (get_custom_property(k_op, v)) { for (auto &t : v) { g_cur_pos += t.get_repr(); g_cur_pos += ' '; } }
        for (char &c : g_cur_fit) c = (char)std::tolower((unsigned char)c);
        static const litehtml::string_id k_rot = litehtml::_id("--pp-rot");
        v.clear();
        g_cur_rot = 0;
        if (get_own_custom_property(k_rot, v)) { std::string t; for (auto &tk : v) t += tk.get_repr(); g_cur_rot = std::fmod(std::atof(t.c_str()), 360.0); }
        litehtml::el_image::draw(hdc, x, y, clip, ri);
        g_cur_fit.clear(); g_cur_pos.clear(); g_cur_rot = 0;
    }
};
class container : public litehtml::document_container {
public:
    Canvas canvas;
    FT_Library ft = nullptr;
    FT_Byte *font_data = nullptr;   // the default face (sans regular)
    long font_len = 0;
    // Fase 6: the face files by family kind (0 sans, 1 serif, 2 mono) and style (0 regular, 1 bold, 2 italic, 3 both)
    std::vector<unsigned char> faces[3][4];
    std::vector<unsigned char> extra_faces[3];   // b51: SC, KR, emoji
    std::map<std::string, std::vector<unsigned char>> webfonts;   // @font-face, by lower-case family
    std::set<std::string> webfonts_latin;   // b51: families whose regular Latin file is loaded
    int viewport_w = 1280, viewport_h = 1024;
    std::string base_url;
    std::vector<std::string> links;   // hrefs collected (for the UI's link-at)
    std::map<litehtml::uint_ptr, Font *> fonts;
    std::map<std::string, Img> images;   // url -> decoded RGBA
    std::map<std::string, std::string> css_cache;   // b51: fetched stylesheets, by url

    container() { FT_Init_FreeType(&ft); }
    ~container() override { for (auto &e : fonts) free_font(e.second); if (ft) FT_Done_FreeType(ft); }

    static bool read_file(const std::string &path, std::vector<unsigned char> &out) {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END); long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
        out.resize(n > 0 ? (std::size_t)n : 0);
        const bool ok = n > 0 && std::fread(out.data(), 1, (std::size_t)n, f) == (std::size_t)n;
        std::fclose(f);
        if (!ok) out.clear();
        return ok;
    }
    void set_font_dir(const std::string &dir) {   // DejaVu shipped in assets/browser_fonts
        static const char *names[3][4] = {
            {"DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "DejaVuSans-Oblique.ttf", "DejaVuSans-BoldOblique.ttf"},
            {"DejaVuSerif.ttf", "DejaVuSerif-Bold.ttf", "", ""},
            {"DejaVuSansMono.ttf", "DejaVuSansMono-Bold.ttf", "", ""}};
        for (int k = 0; k < 3; k++) for (int st = 0; st < 4; st++) if (names[k][st][0]) read_file(dir + "/" + names[k][st], faces[k][st]);
        // b51: what DejaVu lacks - Chinese + Japanese kana / kanji (Noto Sans SC), Korean (Noto Sans KR), colour emoji
        static const char *extra_names[3] = {"NotoSansSC-Regular.otf", "NotoSansKR-Regular.otf", "NotoColorEmoji.ttf"};
        for (int k = 0; k < 3; k++) read_file(dir + "/" + extra_names[k], extra_faces[k]);
    }
    void set_font_file(const char *path) {
        FILE *f = std::fopen(path, "rb");
        if (!f) return;
        std::fseek(f, 0, SEEK_END); font_len = std::ftell(f); std::fseek(f, 0, SEEK_SET);
        font_data = (FT_Byte *)std::malloc(font_len);
        if (font_data && std::fread(font_data, 1, font_len, f) != (size_t)font_len) { std::free(font_data); font_data = nullptr; }
        std::fclose(f);
    }

    litehtml::uint_ptr create_font(const litehtml::font_description &d, const litehtml::document *, litehtml::font_metrics *fm) override {
        Font *fo = new Font();
        fo->size = (int)d.size > 0 ? (int)d.size : 16;
        fo->underline = d.decoration_line & litehtml::text_decoration_line_underline;
        fo->strike = d.decoration_line & litehtml::text_decoration_line_line_through;
        const bool bold = d.weight >= 600, italic = d.style != litehtml::font_style_normal;
        // Fase 6: the face - a web font by name first, then the family kind (sans / serif / mono) and the style
        const std::vector<unsigned char> *data = nullptr;
        std::string fam = d.family;
        for (char &c : fam) c = (char)std::tolower((unsigned char)c);
        int kind = 0;
        std::size_t a = 0;
        while (a < fam.size() && !data) {
            std::size_t b = fam.find(',', a);
            std::string one = fam.substr(a, b == std::string::npos ? std::string::npos : b - a);
            while (!one.empty() && (one.front() == ' ' || one.front() == '"' || one.front() == '\'')) one.erase(0, 1);
            while (!one.empty() && (one.back() == ' ' || one.back() == '"' || one.back() == '\'')) one.pop_back();
            auto w = webfonts.find(one);
            if (w != webfonts.end() && !w->second.empty()) { data = &w->second; break; }
            if (one.find("mono") != std::string::npos || one == "courier" || one == "courier new" || one == "consolas" || one == "menlo") { kind = 2; break; }
            if (one == "serif" || one.find("times") != std::string::npos || one == "georgia" || one == "garamond") { kind = 1; break; }
            if (one == "sans-serif" || one == "arial" || one == "helvetica" || one.find("sans") != std::string::npos) { kind = 0; break; }
            if (b == std::string::npos) break;
            a = b + 1;
        }
        if (!data) {
            static const char *icon_fonts[] = {"material icons", "material symbols", "material-icons", "font awesome", "fontawesome", "icomoon",
                                               "glyphicons", "bootstrap-icons", "remixicon", "ionicons", "feather", "dashicons", nullptr};
            for (int k = 0; icon_fonts[k]; k++) if (fam.find(icon_fonts[k]) != std::string::npos) fo->invisible = true;
        }
        if (!data) {
            const int want = (bold ? 1 : 0) | (italic ? 2 : 0);
            if (!faces[kind][want].empty()) data = &faces[kind][want];
            else if (bold && !faces[kind][1].empty()) { data = &faces[kind][1]; fo->fake_italic = italic; }
            else if (!faces[kind][0].empty()) { data = &faces[kind][0]; fo->fake_bold = bold; fo->fake_italic = italic; }
            else if (!faces[0][0].empty()) { data = &faces[0][0]; fo->fake_bold = bold; fo->fake_italic = italic; }
        } else { fo->fake_bold = bold; fo->fake_italic = italic; }
        const FT_Byte *bytes = data ? data->data() : font_data;
        const long blen = data ? (long)data->size() : font_len;
        if (ft && bytes && blen > 0 && FT_New_Memory_Face(ft, bytes, blen, 0, &fo->face) == 0)
            FT_Set_Pixel_Sizes(fo->face, 0, fo->size);
        if (fo->face && fo->fake_italic) { FT_Matrix m{0x10000, 0x0366A, 0, 0x10000}; FT_Set_Transform(fo->face, &m, nullptr); }   // ~12 degrees
        if (fo->face) fo->hb = hb_ft_font_create_referenced(fo->face);   // b51
        if (data && fo->face && !faces[0][0].empty() && data != &faces[kind][0] && data != &faces[0][0]) {   // b51: a web font - DejaVu behind it
            Font *fb = new Font();
            fb->size = fo->size; fb->underline = fo->underline; fb->strike = fo->strike; fb->fake_bold = bold; fb->fake_italic = italic;
            const std::vector<unsigned char> &fd = !faces[kind][(bold ? 1 : 0) | (italic ? 2 : 0)].empty() ? faces[kind][(bold ? 1 : 0) | (italic ? 2 : 0)] : faces[0][0];
            if (&fd != &faces[0][0] || true) { if (FT_New_Memory_Face(ft, fd.data(), (long)fd.size(), 0, &fb->face) == 0) { FT_Set_Pixel_Sizes(fb->face, 0, fb->size); fb->hb = hb_ft_font_create_referenced(fb->face); fo->fallback = fb; } else delete fb; }
        }
        if (fm && fo->face) {
            fm->ascent = (int)(fo->face->size->metrics.ascender >> 6);
            fm->descent = (int)(-(fo->face->size->metrics.descender >> 6));
            fm->height = (int)(fo->face->size->metrics.height >> 6);
            fm->x_height = fo->size / 2;
        } else if (fm) { fm->ascent = fo->size * 4 / 5; fm->descent = fo->size / 5; fm->height = fo->size; fm->x_height = fo->size / 2; }
        auto h = (litehtml::uint_ptr)fo;
        fonts[h] = fo;
        return h;
    }
    static void free_font(Font *f) { if (!f) return; free_font(f->fallback); for (Font *x : f->extra) free_font(x); if (f->hb) hb_font_destroy(f->hb); if (f->face) FT_Done_Face(f->face); delete f; }
    // b51: the extra face k (0 SC, 1 KR, 2 emoji) at fo's size, made on first use
    Font *extra_font(Font *fo, int k) {
        if (fo->extra[k]) return fo->extra[k]->face ? fo->extra[k] : nullptr;
        Font *x = new Font();
        fo->extra[k] = x;
        x->size = fo->size; x->underline = fo->underline; x->strike = fo->strike;
        if (extra_faces[k].empty() || FT_New_Memory_Face(ft, extra_faces[k].data(), (long)extra_faces[k].size(), 0, &x->face) != 0) { x->face = nullptr; return nullptr; }
        if (k == 2) {   // colour bitmaps at fixed strikes: the first strike, scaled to the text size
            x->color = true;
            if (x->face->num_fixed_sizes > 0) { FT_Select_Size(x->face, 0); const int ppem = (int)(x->face->available_sizes[0].y_ppem >> 6); x->scale = ppem > 0 ? (double)fo->size / ppem : 1.0; }
        } else FT_Set_Pixel_Sizes(x->face, 0, fo->size);
        x->hb = hb_ft_font_create_referenced(x->face);
        return x;
    }
    // b51: which font draws this character: emoji presentation -> the emoji face; else the first of the chain that has it
    static bool is_emoji(unsigned c) {
        return (c >= 0x1F300 && c <= 0x1FAFF) || (c >= 0x1F000 && c <= 0x1F2FF) || (c >= 0x1F1E6 && c <= 0x1F1FF) || (c >= 0x2600 && c <= 0x27BF) ||
               (c >= 0x2B00 && c <= 0x2BFF) || c == 0x2122 || c == 0x2139 || (c >= 0x2194 && c <= 0x21AA) || (c >= 0x231A && c <= 0x23FF) || c == 0x00A9 || c == 0x00AE || c == 0x3030 || c == 0x303D;
    }
    static bool is_joiner(unsigned c) { return c == 0x200D || c == 0xFE0F || c == 0xFE0E || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F); }
    // b51: the text split into runs, each with the font that has its characters
    void runs(Font *fo, const char *text, std::vector<std::pair<Font *, std::string>> &out) {
        out.clear();
        Font *dv = fo->fallback;   // DejaVu behind a web font
        const unsigned char *p = (const unsigned char *)text;
        Font *cur = nullptr;
        std::string buf;
        while (*p) {
            const unsigned char *st = p;
            const unsigned c = utf8_next(p);
            Font *f = nullptr;
            if (is_joiner(c) || c == ' ' || c == 0xA0) f = cur ? cur : fo;   // stays with what it joins
            else {
                const bool want_emoji = is_emoji(c) && (c >= 0x1F000 || *p == 0xEF);   // 0x2600.. only with VS16 (EF B8 8F) after it
                if (want_emoji) f = extra_font(fo, 2);
                if (!f && fo->face && FT_Get_Char_Index(fo->face, c)) f = fo;
                if (!f && dv && dv->face && FT_Get_Char_Index(dv->face, c)) f = dv;
                for (int k = 0; k < 3 && !f; k++) { Font *x = extra_font(fo, k); if (x && FT_Get_Char_Index(x->face, c)) f = x; }
                if (!f) f = fo;
            }
            if (f != cur && !buf.empty()) { out.push_back({cur, buf}); buf.clear(); }
            cur = f;
            buf.append((const char *)st, (std::size_t)(p - st));
        }
        if (!buf.empty()) out.push_back({cur, buf});
    }
    void delete_font(litehtml::uint_ptr h) override { auto it = fonts.find(h); if (it != fonts.end()) { free_font(it->second); fonts.erase(it); } }
    // b51: does this font have a glyph for every character of the word? (else its fallback draws the word)
    static bool covers(Font *fo, const char *text) {
        if (!fo->face) return false;
        for (const unsigned char *p = (const unsigned char *)text; *p;) { const unsigned cp = utf8_next(p); if (cp > 32 && FT_Get_Char_Index(fo->face, cp) == 0) return false; }
        return true;
    }

    const Glyph *glyph(Font *fo, unsigned cp) {
        auto it = fo->glyphs.find(cp);
        if (it != fo->glyphs.end()) return &it->second;
        Glyph &g = fo->glyphs[cp];
        if (!fo->face) return &g;
        if (FT_Load_Char(fo->face, cp, FT_LOAD_DEFAULT) != 0 && FT_Load_Char(fo->face, 0xFFFD, FT_LOAD_DEFAULT) != 0) return &g;
        FT_GlyphSlot s = fo->face->glyph;
        if (fo->fake_bold) FT_Outline_Embolden(&s->outline, fo->size * 3);   // ~ 1/20 em in 26.6
        if (FT_Render_Glyph(s, FT_RENDER_MODE_NORMAL) != 0) return &g;
        g.w = (int)s->bitmap.width; g.h = (int)s->bitmap.rows; g.left = s->bitmap_left; g.top = s->bitmap_top;
        g.adv = (int)(s->advance.x >> 6) + (fo->fake_bold ? 1 : 0);
        g.a.resize((std::size_t)g.w * g.h);
        for (int y = 0; y < g.h; y++) std::memcpy(&g.a[(std::size_t)y * g.w], s->bitmap.buffer + y * s->bitmap.pitch, (std::size_t)g.w);
        return &g;
    }
    const Glyph *glyph_index(Font *fo, unsigned gid) {   // b51: a glyph by index (from the shaper)
        auto it = fo->gglyphs.find(gid);
        if (it != fo->gglyphs.end()) return &it->second;
        Glyph &g = fo->gglyphs[gid];
        if (fo->color) {   // b51: an emoji - BGRA bitmap at the strike size, scaled (box filter) to the text size
            if (!fo->face || FT_Load_Glyph(fo->face, gid, FT_LOAD_COLOR) != 0) return &g;
            FT_GlyphSlot sl = fo->face->glyph;
            if (sl->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA || !sl->bitmap.buffer) return &g;
            const int sw = (int)sl->bitmap.width, sh = (int)sl->bitmap.rows, pitch = sl->bitmap.pitch;
            const double k = fo->scale;
            g.w = std::max(1, (int)std::lround(sw * k)); g.h = std::max(1, (int)std::lround(sh * k));
            g.left = (int)std::lround(sl->bitmap_left * k); g.top = (int)std::lround(sl->bitmap_top * k);
            g.adv = (int)std::lround((sl->advance.x >> 6) * k);
            g.rgba.assign((std::size_t)g.w * g.h * 4, 0);
            for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) {
                const int x0 = x * sw / g.w, x1 = std::max(x0 + 1, (x + 1) * sw / g.w), y0 = y * sh / g.h, y1 = std::max(y0 + 1, (y + 1) * sh / g.h);
                unsigned acc[4] = {0, 0, 0, 0}, n = 0;
                for (int yy = y0; yy < y1 && yy < sh; yy++) for (int xx = x0; xx < x1 && xx < sw; xx++) {
                    const unsigned char *q = sl->bitmap.buffer + yy * pitch + xx * 4;   // premultiplied B G R A
                    acc[0] += q[2]; acc[1] += q[1]; acc[2] += q[0]; acc[3] += q[3]; n++;
                }
                if (!n) continue;
                unsigned char *o = &g.rgba[((std::size_t)y * g.w + x) * 4];
                const unsigned a = acc[3] / n;
                o[3] = (unsigned char)a;
                if (a) { o[0] = (unsigned char)std::min(255u, acc[0] / n * 255 / a); o[1] = (unsigned char)std::min(255u, acc[1] / n * 255 / a); o[2] = (unsigned char)std::min(255u, acc[2] / n * 255 / a); }
            }
            return &g;
        }
        if (!fo->face || FT_Load_Glyph(fo->face, gid, FT_LOAD_DEFAULT) != 0) return &g;
        FT_GlyphSlot s = fo->face->glyph;
        if (fo->fake_bold && s->format == FT_GLYPH_FORMAT_OUTLINE) FT_Outline_Embolden(&s->outline, fo->size * 3);
        if (FT_Render_Glyph(s, FT_RENDER_MODE_NORMAL) != 0) return &g;
        g.w = (int)s->bitmap.width; g.h = (int)s->bitmap.rows; g.left = s->bitmap_left; g.top = s->bitmap_top;
        g.adv = (int)(s->advance.x >> 6);
        g.a.resize((std::size_t)g.w * g.h);
        for (int y = 0; y < g.h; y++) std::memcpy(&g.a[(std::size_t)y * g.w], s->bitmap.buffer + y * s->bitmap.pitch, (std::size_t)g.w);
        return &g;
    }
    // b51: shape a run with HarfBuzz -> glyph indices and advances (26.6); false = no shaper for this font
    bool shape(Font *fo, const char *text, std::vector<std::pair<unsigned, int>> &out, std::vector<int> *xoff = nullptr) {
        if (!fo->hb) return false;
        hb_buffer_t *b = hb_buffer_create();
        hb_buffer_add_utf8(b, text, -1, 0, -1);
        hb_buffer_guess_segment_properties(b);
        hb_shape(fo->hb, b, nullptr, 0);
        unsigned n = 0;
        hb_glyph_info_t *gi = hb_buffer_get_glyph_infos(b, &n);
        hb_glyph_position_t *gp = hb_buffer_get_glyph_positions(b, &n);
        out.clear();
        if (xoff) xoff->clear();
        for (unsigned i = 0; i < n; i++) { out.push_back({gi[i].codepoint, gp[i].x_advance}); if (xoff) xoff->push_back(gp[i].x_offset); }
        hb_buffer_destroy(b);
        return true;
    }
    litehtml::pixel_t text_width(const char *text, litehtml::uint_ptr hf) override {
        {   // b51: shaped width per run (each with the font that has its characters), cached per word
            Font *fo = (Font *)hf;
            if (fo && fo->hb && !fo->invisible) {
                auto it = fo->widths.find(text);
                if (it != fo->widths.end()) return it->second;
                std::vector<std::pair<Font *, std::string>> rs;
                runs(fo, text, rs);
                double total = 0;
                for (auto &r : rs) {
                    Font *f = r.first;
                    if (!f || !f->hb) continue;
                    std::vector<std::pair<unsigned, int>> gl;
                    shape(f, r.second.c_str(), gl);
                    long w = 0;
                    for (auto &g : gl) w += g.second;
                    total += (w / 64.0) * (f->color ? f->scale : 1.0) + (f->fake_bold ? (double)gl.size() : 0);
                }
                const int px = (int)std::lround(total);
                if (fo->widths.size() > 20000) fo->widths.clear();
                fo->widths[text] = px;
                return px;
            }
        }
        Font *fo = (Font *)hf;
        if (fo && fo->invisible) return (litehtml::pixel_t)fo->size;   // b49: one icon wide
        if (!fo || !fo->face) { return (litehtml::pixel_t)(std::strlen(text) * (fo ? fo->size : 8) * 0.52f); }
        int w = 0;
        for (const unsigned char *p = (const unsigned char *)text; *p;) w += glyph(fo, utf8_next(p))->adv;   // Fase 6: UTF-8, cached
        return w;
    }
    void draw_text(litehtml::uint_ptr, const char *text, litehtml::uint_ptr hf, litehtml::web_color color, const litehtml::position &pos) override {
        Font *fo = (Font *)hf;
        if (!fo || !fo->face || fo->invisible) return;
        int penx = (int)pos.x, baseline = (int)pos.y + (int)(fo->face->size->metrics.ascender >> 6);
        if (baseline - fo->size > canvas.oy + canvas.h || baseline + fo->size < canvas.oy) return;   // off the window: skip the line
        if (fo->hb) {   // b51: shaped (kerning, ligatures), run by run with the font that has the characters (CJK, emoji...)
            std::vector<std::pair<Font *, std::string>> rs;
            runs(fo, text, rs);
            double pen = penx;
            for (auto &r : rs) {
                Font *f = r.first;
                if (!f || !f->hb) continue;
                std::vector<std::pair<unsigned, int>> gl;
                std::vector<int> xo;
                shape(f, r.second.c_str(), gl, &xo);
                const double k = f->color ? f->scale : 1.0;
                for (std::size_t i = 0; i < gl.size(); i++) {
                    const Glyph *g = glyph_index(f, gl[i].first);
                    const int ox = (int)std::lround(pen + xo[i] / 64.0 * k) + g->left;
                    if (f->color) {   // an emoji: its own colours (the text colour's alpha still applies)
                        const int oy = baseline - g->top;
                        for (int gy = 0; gy < g->h; gy++) for (int gx = 0; gx < g->w; gx++) {
                            const unsigned char *q = &g->rgba[((std::size_t)gy * g->w + gx) * 4];
                            if (q[3]) canvas.blend(ox + gx, oy + gy, litehtml::web_color(q[0], q[1], q[2]), q[3] * color.alpha / 255);
                        }
                    } else {
                        const int oy = baseline - g->top;
                        for (int gy = 0; gy < g->h; gy++)
                            for (int gx = 0; gx < g->w; gx++) {
                                const int a = g->a[(std::size_t)gy * g->w + gx];
                                if (a) canvas.blend(ox + gx, oy + gy, color, a * color.alpha / 255);
                            }
                    }
                    pen += gl[i].second / 64.0 * k + (f->fake_bold ? 1 : 0);
                }
            }
            penx = (int)std::lround(pen);
            if (fo->underline) canvas.fill_rect(litehtml::position((int)pos.x, baseline + 2, penx - (int)pos.x, std::max(1, fo->size / 14)), color);
            if (fo->strike) canvas.fill_rect(litehtml::position((int)pos.x, baseline - fo->size / 3, penx - (int)pos.x, std::max(1, fo->size / 14)), color);
            return;
        }
        for (const unsigned char *p = (const unsigned char *)text; *p;) {
            const Glyph *g = glyph(fo, utf8_next(p));
            const int ox = penx + g->left, oy = baseline - g->top;
            for (int gy = 0; gy < g->h; gy++)
                for (int gx = 0; gx < g->w; gx++) {
                    const int a = g->a[(std::size_t)gy * g->w + gx];
                    if (a) canvas.blend(ox + gx, oy + gy, color, a * color.alpha / 255);
                }
            penx += g->adv;
        }
        if (fo->underline) canvas.fill_rect(litehtml::position((int)pos.x, baseline + 2, penx - (int)pos.x, std::max(1, fo->size / 14)), color);
        if (fo->strike) canvas.fill_rect(litehtml::position((int)pos.x, baseline - fo->size / 3, penx - (int)pos.x, std::max(1, fo->size / 14)), color);
    }

    // Fase 5: rounded corners, clip, real gradients (linear, radial, conic)
    void draw_solid_fill(litehtml::uint_ptr, const litehtml::background_layer &layer, const litehtml::web_color &color) override {
        const auto &r = layer.border_radius;
        const bool rounded = (float)r.top_left_x > 0 || (float)r.top_right_x > 0 || (float)r.bottom_left_x > 0 || (float)r.bottom_right_x > 0;
        if (!rounded) {   // b47 opt: the common case - a plain rectangle, clipped
            litehtml::position b = layer.border_box;
            if ((float)layer.clip_box.width > 0 && (float)layer.clip_box.height > 0) {
                const float x0 = std::max((float)b.x, (float)layer.clip_box.x), y0 = std::max((float)b.y, (float)layer.clip_box.y);
                const float x1 = std::min((float)(b.x + b.width), (float)(layer.clip_box.x + layer.clip_box.width)), y1 = std::min((float)(b.y + b.height), (float)(layer.clip_box.y + layer.clip_box.height));
                b = litehtml::position((int)x0, (int)y0, (int)std::max(0.0f, x1 - x0), (int)std::max(0.0f, y1 - y0));
            }
            canvas.fill_rect(b, color);
            return;
        }
        canvas.fill_layer(layer, [&](float, float) { return color; });
    }
    void draw_linear_gradient(litehtml::uint_ptr, const litehtml::background_layer &layer, const litehtml::background_layer::linear_gradient &g) override {
        const float sx = g.start.x, sy = g.start.y, dx = g.end.x - sx, dy = g.end.y - sy, len2 = dx * dx + dy * dy;
        canvas.fill_layer(layer, [&](float x, float y) { const float t = len2 > 1e-6f ? ((x - sx) * dx + (y - sy) * dy) / len2 : 0.0f; return grad_at(g.color_points, t); });
    }
    void draw_radial_gradient(litehtml::uint_ptr, const litehtml::background_layer &layer, const litehtml::background_layer::radial_gradient &g) override {
        const float rx = g.radius.x > 0 ? g.radius.x : 1.0f, ry = g.radius.y > 0 ? g.radius.y : rx;
        canvas.fill_layer(layer, [&](float x, float y) { const float ux = (x - g.position.x) / rx, uy = (y - g.position.y) / ry; return grad_at(g.color_points, std::sqrt(ux * ux + uy * uy)); });
    }
    void draw_conic_gradient(litehtml::uint_ptr, const litehtml::background_layer &layer, const litehtml::background_layer::conic_gradient &g) override {
        canvas.fill_layer(layer, [&](float x, float y) {
            float a = std::atan2(x - g.position.x, -(y - g.position.y)) * 57.29578f - g.angle;   // 0 at the top, clockwise
            a = std::fmod(a + 720.0f, 360.0f);
            return grad_at(g.color_points, a / 360.0f);
        });
    }
    void draw_borders(litehtml::uint_ptr, const litehtml::borders &b, const litehtml::position &p, bool) override {
        auto line = [&](int x, int y, int w, int h, const litehtml::border &bd) { if ((int)bd.width > 0 && bd.style != litehtml::border_style_none) canvas.fill_rect(litehtml::position(x, y, w, h), bd.color); };
        line((int)p.x, (int)p.y, (int)p.width, (int)b.top.width, b.top);
        line((int)p.x, (int)(p.y + p.height - b.bottom.width), (int)p.width, (int)b.bottom.width, b.bottom);
        line((int)p.x, (int)p.y, (int)b.left.width, (int)p.height, b.left);
        line((int)(p.x + p.width - b.right.width), (int)p.y, (int)b.right.width, (int)p.height, b.right);
    }
    void draw_list_marker(litehtml::uint_ptr, const litehtml::list_marker &m) override { canvas.fill_rect(litehtml::position((int)m.pos.x, (int)(m.pos.y + m.pos.height / 2 - 2), 4, 4), m.color); }

    // images: the bridge downloads the bytes and calls ppweb_feed_image(url, bytes); here we decode + cache + draw.
    std::string resolve(const std::string &src, const std::string &base) {
        if (src.rfind("http", 0) == 0 || src.rfind("data:", 0) == 0 || src.rfind("ppweb-", 0) == 0) return src;   // b49: data: stays itself (b51: and our own pictures)
        std::string b = base.empty() ? base_url : base;
        if (src.rfind("//", 0) == 0) { std::string sch = b.substr(0, b.find(':')); return sch + ":" + src; }
        if (!src.empty() && src[0] == '/') { std::size_t p = b.find("://"); std::size_t s = p == std::string::npos ? std::string::npos : b.find('/', p + 3); return (s == std::string::npos ? b : b.substr(0, s)) + src; }
        std::size_t s = b.find_last_of('/'); return (s == std::string::npos ? b : b.substr(0, s + 1)) + src;
    }
    void load_image(const char *src, const char *base, bool) override {
        if (!src || !std::strncmp(src, "ppweb-input:", 12) || !std::strncmp(src, "ppweb-canvas:", 13)) return;   // b51: a form field's box / a canvas
        if (!std::strncmp(src, "data:", 5)) { load_data_image(src); return; }   // b49: inline pictures (base64 / svg)
        std::string url = resolve(src, base ? base : "");
        if (images.find(url) == images.end()) { images[url]; want_images_.push_back(url); }   // the bridge will fetch it
    }
    void get_image_size(const char *src, const char *base, litehtml::size &sz) override {
        if (src && !std::strncmp(src, "ppweb-input:", 12)) { int w = 220, h = 36; std::sscanf(src + 12, "%dx%d", &w, &h); sz.width = w; sz.height = h; return; }   // b51
        if (src && !std::strncmp(src, "ppweb-canvas:", 13)) { auto it = g_canvas_sizes.find(std::atoi(src + 13)); sz.width = it != g_canvas_sizes.end() ? it->second.first : 300; sz.height = it != g_canvas_sizes.end() ? it->second.second : 150; return; }
        auto it = src ? images.find(resolve(src, base ? base : "")) : images.end();
        if (it != images.end() && it->second.w > 0) { sz.width = it->second.ow ? it->second.ow : it->second.w; sz.height = it->second.oh ? it->second.oh : it->second.h; }
        else { sz.width = 0; sz.height = 0; }
    }
    void draw_image(litehtml::uint_ptr, const litehtml::background_layer &layer, const std::string &url_in, const std::string &base) override {
        if (url_in.rfind("ppweb-input:", 0) == 0) return;   // b51: the field's background / border are the page's CSS
        auto it = images.find(resolve(url_in, base));
        if (it == images.end() || it->second.w <= 0) { canvas.fill_rect(layer.border_box, litehtml::web_color(48, 49, 52)); return; }
        const Img &im = it->second;
        litehtml::position d = layer.border_box;
        int dw = (int)d.width, dh = (int)d.height;
        if (dw <= 0 || dh <= 0) return;
        int ox = (int)d.x, oy = (int)d.y;
        // b51: object-fit - the picture's rectangle inside the box; the box clips it
        const int bx0 = ox, by0 = oy, bx1 = ox + dw, by1 = oy + dh;
        bool fitted = false;
        if (!g_cur_fit.empty() && g_cur_fit.find("fill") == std::string::npos && im.w > 0 && im.h > 0) {
            const double iw = im.ow ? im.ow : im.w, ih = im.oh ? im.oh : im.h;
            double sc = 1.0;
            if (g_cur_fit.find("cover") != std::string::npos) sc = std::max(dw / iw, dh / ih);
            else if (g_cur_fit.find("contain") != std::string::npos) sc = std::min(dw / iw, dh / ih);
            else if (g_cur_fit.find("scale-down") != std::string::npos) sc = std::min(1.0, std::min(dw / iw, dh / ih));
            else if (g_cur_fit.find("none") != std::string::npos) sc = 1.0;
            const int nw = std::max(1, (int)std::lround(iw * sc)), nh = std::max(1, (int)std::lround(ih * sc));
            double fx = 0.5, fy = 0.5;   // object-position: center by default; left / right / top / bottom / N%
            if (g_cur_pos.find("left") != std::string::npos) fx = 0; else if (g_cur_pos.find("right") != std::string::npos) fx = 1;
            if (g_cur_pos.find("top") != std::string::npos) fy = 0; else if (g_cur_pos.find("bottom") != std::string::npos) fy = 1;
            ox = bx0 + (int)std::lround((dw - nw) * fx); oy = by0 + (int)std::lround((dh - nh) * fy);
            dw = nw; dh = nh;
            fitted = true;
        }
        if (std::fabs(g_cur_rot) > 0.01 && dw > 0 && dh > 0) {   // b51: rotate(...)
            const double a = -g_cur_rot * 3.14159265358979 / 180.0, ca = std::cos(a), sa = std::sin(a);
            const double cx = ox + dw / 2.0, cy = oy + dh / 2.0;
            const int R = (int)std::ceil(std::sqrt((double)dw * dw + (double)dh * dh) / 2.0) + 1;
            for (int y = (int)cy - R; y <= (int)cy + R; y++) {
                if (y < canvas.oy || y >= canvas.oy + canvas.h || y < canvas.cy0 || y >= canvas.cy1) continue;
                for (int x = (int)cx - R; x <= (int)cx + R; x++) {
                    const double rx = x + 0.5 - cx, ry = y + 0.5 - cy;
                    const double u = rx * ca - ry * sa + dw / 2.0, w2 = rx * sa + ry * ca + dh / 2.0;
                    if (u < 0 || w2 < 0 || u >= dw || w2 >= dh) continue;
                    const int sx = std::min(im.w - 1, (int)(u * im.w / dw)), sy = std::min(im.h - 1, (int)(w2 * im.h / dh));
                    const unsigned char *px = &im.rgba[((std::size_t)sy * im.w + sx) * 4];
                    canvas.blend(x, y, litehtml::web_color(px[0], px[1], px[2]), px[3]);
                }
            }
            return;
        }
        const int keep_ky0 = canvas.ky0, keep_ky1 = canvas.ky1, keep_kx0 = canvas.kx0, keep_kx1 = canvas.kx1;
        if (fitted) { canvas.kx0 = std::max(canvas.kx0, bx0); canvas.ky0 = std::max(canvas.ky0, by0); canvas.kx1 = std::min(canvas.kx1, bx1); canvas.ky1 = std::min(canvas.ky1, by1); }
        // b47 opt: the source column of every target column once; only rows inside the window / strip
        std::vector<int> col((std::size_t)dw);
        for (int x = 0; x < dw; x++) col[(std::size_t)x] = (int)((long long)im.w * x / dw);
        const int ya = std::max(0, std::max(canvas.cy0, canvas.oy) - oy), yb = std::min(dh, std::min(canvas.oy + canvas.h, canvas.cy1) - oy);
        const int xa = std::max(0, canvas.ox - ox), xb = std::min(dw, canvas.ox + canvas.w - ox);
        for (int y = ya; y < yb; y++) {
            const unsigned char *srow = &im.rgba[(std::size_t)((long long)im.h * y / dh) * im.w * 4];
            for (int x = xa; x < xb; x++) {
                const unsigned char *s = srow + (std::size_t)col[(std::size_t)x] * 4;
                canvas.blend(ox + x, oy + y, litehtml::web_color(s[0], s[1], s[2]), s[3]);
            }
        }
        canvas.ky0 = keep_ky0; canvas.ky1 = keep_ky1; canvas.kx0 = keep_kx0; canvas.kx1 = keep_kx1;
    }
    std::vector<std::string> want_images_;   // urls litehtml asked for, pending fetch by the bridge
    // b49: a data: URI picture - base64 or percent-encoded - decoded at once
    void load_data_image(const std::string &uri) {
        if (images.count(uri)) return;
        Img &im = images[uri];
        im.tried = true;
        const std::size_t comma = uri.find(',');
        if (comma == std::string::npos) return;
        const bool b64 = uri.rfind(";base64", comma) != std::string::npos;
        std::string raw;
        if (b64) {
            static const std::string tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            unsigned v = 0; int bits = 0;
            for (std::size_t i = comma + 1; i < uri.size(); i++) {
                const std::size_t k = tbl.find(uri[i]);
                if (k == std::string::npos) { if (uri[i] == '=') break; continue; }
                v = (v << 6) | (unsigned)k; bits += 6;
                if (bits >= 8) { bits -= 8; raw += (char)((v >> bits) & 0xFF); }
            }
        } else {
            for (std::size_t i = comma + 1; i < uri.size(); i++) {
                if (uri[i] == '%' && i + 2 < uri.size()) { raw += (char)std::strtol(uri.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
                else raw += uri[i];
            }
        }
        unsigned char *rgba = nullptr; int w = 0, h = 0;
        if (!raw.empty() && ppweb_decode_image((const unsigned char *)raw.data(), (int)raw.size(), &rgba, &w, &h) && rgba && w > 0) {
            im.w = w; im.h = h; im.ow = w; im.oh = h;
            int nw = 0, nh = 0; ppweb_last_natural(&nw, &nh); if (nw > 0 && nh > 0) { im.ow = nw; im.oh = nh; }
            im.rgba.assign(rgba, rgba + (std::size_t)w * h * 4);
            std::free(rgba);
        }
    }

    litehtml::pixel_t pt_to_px(float pt) const override { return (litehtml::pixel_t)std::round(pt * 96.0f / 72.0f); }
    litehtml::pixel_t get_default_font_size() const override { return 16; }
    const char *get_default_font_name() const override { return "sans-serif"; }

    litehtml::element::ptr create_element(const char *tag, const litehtml::string_map &, const std::shared_ptr<litehtml::document> &doc) override {
        if (tag && (!strcasecmp(tag, "video") || !strcasecmp(tag, "audio") || !strcasecmp(tag, "iframe") || !strcasecmp(tag, "embed")))
            return std::make_shared<el_media>(doc);   // Fase 8
        if (tag && (!strcasecmp(tag, "input") || !strcasecmp(tag, "textarea") || !strcasecmp(tag, "select")))
            return std::make_shared<el_input>(doc);   // b51
        if (tag && !strcasecmp(tag, "img")) return std::make_shared<el_img>(doc);   // b51: object-fit
        if (tag && !strcasecmp(tag, "canvas")) return std::make_shared<el_canvas>(doc);   // b51
        return nullptr;
    }
    std::string media_request;   // Fase 8: a url the player should open ("ppweb-youtube:<id>" for a YouTube embed)
    void set_caption(const char *) override {}
    void set_base_url(const char *b) override { base_url = b ? b : ""; }
    void link(const std::shared_ptr<litehtml::document> &, const litehtml::element::ptr &) override {}
    void on_anchor_click(const char *url, const litehtml::element::ptr &) override { if (url) links.push_back(url); }
    litehtml::element::ptr last_el;   // Fase 4: the element the last click landed on (focus for inputs)
    void on_mouse_event(const litehtml::element::ptr &el, litehtml::mouse_event) override { if (el) last_el = el; }
    void set_cursor(const char *) override {}
    // b51: text-transform (uppercase / lowercase / capitalize) - ASCII, Latin-1 and Latin Extended-A, Greek, Cyrillic
    static unsigned up(unsigned c) {
        if (c >= 'a' && c <= 'z') return c - 32;
        if ((c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 32;
        if (c >= 0x100 && c <= 0x17F && (c & 1) && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) return c - 1;
        if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 32;
        if (c >= 0x430 && c <= 0x44F) return c - 32;
        if (c >= 0x450 && c <= 0x45F) return c - 80;
        return c;
    }
    static unsigned low(unsigned c) {
        if (c >= 'A' && c <= 'Z') return c + 32;
        if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
        if (c >= 0x100 && c <= 0x17F && !(c & 1) && c != 0x130 && c != 0x138) return c + 1;
        if (c >= 0x391 && c <= 0x3A9) return c + 32;
        if (c >= 0x410 && c <= 0x42F) return c + 32;
        if (c >= 0x400 && c <= 0x40F) return c + 80;
        return c;
    }
    static void put8(std::string &o, unsigned c) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    void transform_text(std::string &text, litehtml::text_transform tt) override {
        if (tt == litehtml::text_transform_none) return;
        std::string o; o.reserve(text.size());
        bool start = true;
        for (const unsigned char *p = (const unsigned char *)text.c_str(); *p;) {
            const unsigned c = utf8_next(p);
            unsigned r = c;
            if (tt == litehtml::text_transform_uppercase) r = up(c);
            else if (tt == litehtml::text_transform_lowercase) r = low(c);
            else if (tt == litehtml::text_transform_capitalize) r = start ? up(c) : c;
            start = c == ' ' || c == '-' || c == '\t' || c == '\n' || c == '(' || c == '"';
            put8(o, r);
        }
        text.swap(o);
    }
    // b49: litehtml lays out no CSS grid; display:grid becomes a wrapping flex row (cards side by side again)
    // b51: object-fit / object-position - litehtml drops properties it does not know, but keeps custom ones: each
    // declaration gets a twin "--pp-of" / "--pp-op" that el_img reads when it draws
    static void object_fit_props(std::string &css) {
        for (const char *prop : {"object-fit", "object-position"}) {
            const std::string twin = std::string(prop) == "object-fit" ? "--pp-of" : "--pp-op";
            std::size_t p = 0;
            while ((p = css.find(prop, p)) != std::string::npos) {
                const std::size_t c = css.find(':', p);
                if (c == std::string::npos || c - p > std::strlen(prop) + 2) { p += 4; continue; }
                std::size_t e = css.find_first_of(";}", c); if (e == std::string::npos) e = css.size();
                std::string v = css.substr(c + 1, e - c - 1);
                std::size_t imp = v.find("!important"); if (imp != std::string::npos) v.erase(imp);
                const std::string add = ";" + twin + ":" + v;
                css.insert(e, add);
                p = e + add.size();
            }
        }
    }
    // b51: transform / opacity that HIDE an element (litehtml draws neither): off-screen translate (+-100%, 3d too),
    // scale(0), opacity:0 -> visibility:hidden; the values that show it again (none, translate(0), scale(1),
    // opacity > 0) -> visibility:visible - so a menu that slides in when the page changes its class appears, and an
    // off-canvas drawer no longer covers the page. A block with an animation is left alone (a fade-in would stay hidden).
    static int hide_state(const std::string &prop, std::string v) {   // 1 hidden, 2 shown, 0 unknown
        for (char &c : v) c = (char)std::tolower((unsigned char)c);
        std::string t; for (char c : v) if (!std::isspace((unsigned char)c)) t += c;
        if (prop == "opacity") { if (t.empty()) return 0; const double o = std::atof(t.c_str()); if (t[0] == '0' && o == 0 && t.find_first_not_of("0.!important") == std::string::npos) return 1; return o > 0 ? 2 : 0; }
        if (t.rfind("none", 0) == 0) return 2;
        if (t.find("scale(0)") != std::string::npos || t.find("scalex(0)") != std::string::npos || t.find("scaley(0)") != std::string::npos || t.find("scale(0,") != std::string::npos) return 1;
        for (const char *f : {"translatex(-100%)", "translatex(100%)", "translatey(-100%)", "translatey(100%)", "translate(-100%", "translate(100%", "translate3d(-100%", "translate3d(100%",
                              "translate(0,-100%)", "translate(0,100%)", "translate3d(0,-100%", "translate3d(0,100%", "translatex(-110%)", "translatex(-105%)"})
            if (t.find(f) != std::string::npos) return 1;
        if (t == "translate(0)" || t == "translate(0,0)" || t == "translatex(0)" || t == "translatey(0)" || t.rfind("translate3d(0,0,0)", 0) == 0 || t == "scale(1)" || t == "translate(0px,0px)" || t == "translatex(0px)") return 2;
        return 0;
    }
    static void hide_props(std::string &css) {
        for (const char *prop : {"transform", "opacity"}) {
            std::size_t p = 0;
            while ((p = css.find(prop, p)) != std::string::npos) {
                const std::size_t L = std::strlen(prop);
                const char before = p ? css[p - 1] : ';';
                std::size_t c = p + L; while (c < css.size() && std::isspace((unsigned char)css[c])) c++;
                if (!(before == ';' || before == '{' || before == '-' || std::isspace((unsigned char)before) || before == '"' || before == '\'') || c >= css.size() || css[c] != ':') { p += L; continue; }
                if (before == '-' && (p < 8 || css.compare(p - 8, 8, "-webkit-") != 0)) { p += L; continue; }   // text-transform, --x-transform
                std::size_t e = css.find_first_of(";}\"'", c); if (e == std::string::npos) e = css.size();
                const int st = hide_state(prop, css.substr(c + 1, e - c - 1));
                if (std::string(prop) == "opacity") {   // b51: a partial opacity is drawn (litehtml patch + the canvas factor)
                    std::string ov = css.substr(c + 1, e - c - 1);
                    const double o = std::atof(ov.c_str());
                    if (o > 0 && o < 1) { char add[48]; std::snprintf(add, sizeof add, ";--pp-op:%.3f", o); css.insert(e, add); e += std::strlen(add); }
                    else if (o >= 1) { css.insert(e, ";--pp-op:1"); e += 10; }
                }
                if (std::string(prop) == "transform") {   // b51: the translate part -> --pp-tx / --pp-ty (litehtml patch draws it)
                    std::string v = css.substr(c + 1, e - c - 1), tx = "0", ty = "0";
                    for (char &ch : v) ch = (char)std::tolower((unsigned char)ch);
                    auto args = [&](const char *fn) -> std::vector<std::string> {
                        std::vector<std::string> r; const std::size_t f = v.find(fn); if (f == std::string::npos) return r;
                        const std::size_t a0 = v.find('(', f) + 1, a1 = v.find(')', a0); if (a1 == std::string::npos) return r;
                        std::string in = v.substr(a0, a1 - a0); std::size_t k = 0;
                        while (k <= in.size()) { std::size_t cm = in.find(',', k); std::string one = in.substr(k, cm == std::string::npos ? std::string::npos : cm - k);
                            while (!one.empty() && std::isspace((unsigned char)one.front())) one.erase(0, 1); while (!one.empty() && std::isspace((unsigned char)one.back())) one.pop_back();
                            r.push_back(one); if (cm == std::string::npos) break; k = cm + 1; }
                        return r; };
                    bool any = false;
                    auto t3 = args("translate3d("); auto t2 = args("translate("); auto txx = args("translatex("); auto tyy = args("translatey(");
                    if (!t3.empty()) { tx = t3[0]; if (t3.size() > 1) ty = t3[1]; any = true; }
                    else if (!t2.empty()) { tx = t2[0]; if (t2.size() > 1) ty = t2[1]; any = true; }
                    if (!txx.empty()) { tx = txx[0]; any = true; }
                    if (!tyy.empty()) { ty = tyy[0]; any = true; }
                    if (any || v.find("none") != std::string::npos) {
                        const std::string add = ";--pp-tx:" + tx + ";--pp-ty:" + ty;
                        css.insert(e, add); e += add.size();
                    }
                    {   // b51: rotate(N deg / rad / turn / grad) -> --pp-rot in degrees (pictures and icons are drawn turned)
                        const std::size_t r = v.find("rotate(");
                        const std::size_t rz = v.find("rotatez(");
                        const std::size_t at = r != std::string::npos ? r + 7 : rz != std::string::npos ? rz + 8 : std::string::npos;
                        double deg = 0; bool rot = false;
                        if (at != std::string::npos) {
                            const double n = std::atof(v.c_str() + at);
                            const std::size_t close = v.find(')', at);
                            const std::string unit = v.substr(at, close == std::string::npos ? std::string::npos : close - at);
                            deg = unit.find("turn") != std::string::npos ? n * 360 : unit.find("grad") != std::string::npos ? n * 0.9 : unit.find("rad") != std::string::npos ? n * 57.29578 : n;
                            rot = true;
                        }
                        if (rot || v.find("none") != std::string::npos || any) {
                            char add[48]; std::snprintf(add, sizeof add, ";--pp-rot:%.2f", deg);
                            css.insert(e, add); e += std::strlen(add);
                        }
                        // b51: scale(a[, b]) / scaleX / scaleY -> --pp-sc "sx sy" (drawn by a transform layer)
                        double sx = 1, sy = 1; bool sc = false;
                        if (v.find("scale(") != std::string::npos) { auto a2 = args("scale("); if (!a2.empty()) { sx = std::atof(a2[0].c_str()); sy = a2.size() > 1 ? std::atof(a2[1].c_str()) : sx; sc = true; } }
                        if (v.find("scale3d(") != std::string::npos) { auto a2 = args("scale3d("); if (a2.size() > 1) { sx = std::atof(a2[0].c_str()); sy = std::atof(a2[1].c_str()); sc = true; } }
                        if (v.find("scalex(") != std::string::npos) { auto a2 = args("scalex("); if (!a2.empty()) { sx = std::atof(a2[0].c_str()); sc = true; } }
                        if (v.find("scaley(") != std::string::npos) { auto a2 = args("scaley("); if (!a2.empty()) { sy = std::atof(a2[0].c_str()); sc = true; } }
                        if ((sc && sx > 0 && sy > 0) || v.find("none") != std::string::npos || any || rot) {
                            char add[64]; std::snprintf(add, sizeof add, ";--pp-sc:%.3f %.3f", sc && sx > 0 ? sx : 1.0, sc && sy > 0 ? sy : 1.0);
                            css.insert(e, add); e += std::strlen(add);
                        }
                    }
                }
                if (st) {
                    const std::size_t bo = css.rfind('{', p), bc = css.find('}', p);
                    const std::string blk = css.substr(bo == std::string::npos ? 0 : bo, (bc == std::string::npos ? css.size() : bc) - (bo == std::string::npos ? 0 : bo));
                    if (blk.find("animation") == std::string::npos) {
                        const std::string add = st == 1 ? ";visibility:hidden" : ";visibility:visible";
                        css.insert(e, add);
                        e += add.size();
                    }
                }
                p = e;
            }
        }
    }
    static void sticky_props(std::string &css) {   // b51: position:sticky -> --pp-sticky: the block's top (px)
        std::size_t p = 0;
        while ((p = css.find("sticky", p)) != std::string::npos) {
            const std::size_t colon = css.rfind(':', p);
            const std::size_t pk = colon == std::string::npos ? std::string::npos : css.rfind("position", colon);
            if (pk == std::string::npos || colon - pk > 10 || p - colon > 3) { p += 6; continue; }
            const std::size_t bo = css.rfind('{', p), bc = css.find('}', p);
            std::string blk = css.substr(bo == std::string::npos ? 0 : bo, (bc == std::string::npos ? css.size() : bc) - (bo == std::string::npos ? 0 : bo));
            int top = 0;
            for (std::size_t q = blk.find("top"); q != std::string::npos; q = blk.find("top", q + 3)) {
                const char pre = q ? blk[q - 1] : ';';
                if (!(pre == ';' || pre == '{' || std::isspace((unsigned char)pre))) continue;
                std::size_t c2 = q + 3; while (c2 < blk.size() && std::isspace((unsigned char)blk[c2])) c2++;
                if (c2 < blk.size() && blk[c2] == ':') { top = std::atoi(blk.c_str() + c2 + 1); break; }
            }
            css.replace(p, 6, "relative");   // painted in the positioned layer, above the normal content (as a browser does)
            std::size_t e = css.find_first_of(";}\"", p); if (e == std::string::npos) e = css.size();
            const std::string add = ";--pp-sticky:" + std::to_string(top);
            css.insert(e, add);
            p = e + add.size();
        }
    }
    // b51: boxes that scroll on their own (overflow auto / scroll / overlay): the pad scrolls the page, so a box that
    // scrolls vertically grows to show everything (height:auto; max-height:none) and a horizontal one wraps its items
    // (flex-wrap / white-space); the overflow value stays (it still contains floats). html / body are left alone.
    static void overflow_props(std::string &css) {
        std::size_t p = 0;
        while ((p = css.find("overflow", p)) != std::string::npos) {
            const char before = p ? css[p - 1] : ';';
            std::size_t k = p + 8;
            int axis = 0;   // 0 both, 1 x, 2 y
            if (css.compare(k, 2, "-x") == 0) { axis = 1; k += 2; } else if (css.compare(k, 2, "-y") == 0) { axis = 2; k += 2; }
            else if (css.compare(k, 1, "-") == 0) { p = k; continue; }   // overflow-wrap, overflow-anchor...
            while (k < css.size() && std::isspace((unsigned char)css[k])) k++;
            if (k >= css.size() || css[k] != ':' || !(before == ';' || before == '{' || std::isspace((unsigned char)before) || before == '"')) { p += 8; continue; }
            std::size_t e = css.find_first_of(";}\"", k); if (e == std::string::npos) e = css.size();
            std::string v = css.substr(k + 1, e - k - 1);
            for (char &c : v) c = (char)std::tolower((unsigned char)c);
            const bool scrolls = v.find("auto") != std::string::npos || v.find("scroll") != std::string::npos || v.find("overlay") != std::string::npos;
            if (!scrolls) { p = e; continue; }
            // the selector of this block: html / body keep their scroll (it is the page's)
            const std::size_t bo = css.rfind('{', p);
            std::size_t s0 = bo == std::string::npos ? 0 : css.find_last_of("};", bo == 0 ? 0 : bo - 1);
            s0 = (s0 == std::string::npos || bo == std::string::npos) ? 0 : s0 + 1;
            std::string sel = bo == std::string::npos ? std::string() : css.substr(s0, bo - s0);
            for (char &c : sel) c = (char)std::tolower((unsigned char)c);
            while (!sel.empty() && std::isspace((unsigned char)sel.front())) sel.erase(0, 1);
            while (!sel.empty() && std::isspace((unsigned char)sel.back())) sel.pop_back();
            if (sel == "html" || sel == "body" || sel == "html,body" || sel == "html, body" || sel == ":root") { p = e; continue; }
            std::string add;
            if (axis != 1) add += ";height:auto;max-height:none";
            if (axis != 2) add += ";flex-wrap:wrap";   // the items wrap; white-space stays (a <pre> keeps its lines)
            css.insert(e, add);
            p = e + add.size();
        }
    }
    // b51: filter / backdrop-filter / clip-path -> --pp-flt / --pp-bdf / --pp-clip (a transform layer draws them)
    static void effect_props(std::string &css) {
        static const struct { const char *prop; const char *twin; } P[] = {{"backdrop-filter", "--pp-bdf"}, {"-webkit-backdrop-filter", "--pp-bdf"}, {"filter", "--pp-flt"}, {"clip-path", "--pp-clip"}, {"-webkit-clip-path", "--pp-clip"}};
        for (const auto &pp : P) {
            const std::size_t L = std::strlen(pp.prop);
            std::size_t p = 0;
            while ((p = css.find(pp.prop, p)) != std::string::npos) {
                const char before = p ? css[p - 1] : ';';
                std::size_t c = p + L; while (c < css.size() && std::isspace((unsigned char)css[c])) c++;
                const bool start_ok = before == ';' || before == '{' || before == '"' || std::isspace((unsigned char)before);
                if (!start_ok || c >= css.size() || css[c] != ':') { p += L; continue; }
                std::size_t e = c + 1; int depth = 0;
                while (e < css.size() && !((css[e] == ';' || css[e] == '}' || css[e] == '"') && depth == 0)) { if (css[e] == '(') depth++; else if (css[e] == ')') depth--; e++; }
                std::string v = css.substr(c + 1, e - c - 1);
                std::size_t imp = v.find("!important"); if (imp != std::string::npos) v.erase(imp);
                for (char &ch : v) if (ch == '"' || ch == '\'' || ch == ';') ch = ' ';
                const std::string add = std::string(";") + pp.twin + ":" + (v.find_first_not_of(" \t") == std::string::npos ? std::string("none") : v);
                css.insert(e, add);
                p = e + add.size();
            }
        }
    }
    // b51: animations show their final state: each @keyframes' last frame ("to" / "100%") is written into the rules that
    // use it (animation / animation-name) - an entrance animation ends where it would; nothing moves
    static void keyframes_final(std::string &css) {
        std::map<std::string, std::string> last;
        for (std::size_t k = css.find("keyframes"); k != std::string::npos; k = css.find("keyframes", k + 9)) {
            if (k == 0 || css[k - 1] != '@' && css[k - 1] != '-') continue;
            std::size_t n0 = k + 9; while (n0 < css.size() && std::isspace((unsigned char)css[n0])) n0++;
            std::size_t ob = css.find('{', n0); if (ob == std::string::npos) break;
            std::string name = css.substr(n0, ob - n0);
            while (!name.empty() && std::isspace((unsigned char)name.back())) name.pop_back();
            int depth = 0; std::size_t e = ob;
            for (; e < css.size(); e++) { if (css[e] == '{') depth++; else if (css[e] == '}' && --depth == 0) break; }
            const std::string body = css.substr(ob + 1, e > ob ? e - ob - 1 : 0);
            // the frame with the highest offset: "to" or the largest %
            double best = -1; std::string decl;
            std::size_t q = 0;
            while ((q = body.find('{', q)) != std::string::npos) {
                std::size_t s0 = body.rfind('}', q); s0 = s0 == std::string::npos ? 0 : s0 + 1;
                std::string sel = body.substr(s0, q - s0);
                const std::size_t qe = body.find('}', q);
                if (qe == std::string::npos) break;
                for (std::size_t i = 0; i < sel.size();) {   // "0%, 100%" / "to"
                    std::size_t c2 = sel.find(',', i); std::string one = sel.substr(i, c2 == std::string::npos ? std::string::npos : c2 - i);
                    double off = one.find("to") != std::string::npos ? 100 : one.find("from") != std::string::npos ? 0 : std::atof(one.c_str() + one.find_first_of("0123456789.") * (one.find_first_of("0123456789.") != std::string::npos));
                    if (off >= best) { best = off; decl = body.substr(q + 1, qe - q - 1); }
                    if (c2 == std::string::npos) break; i = c2 + 1;
                }
                q = qe + 1;
            }
            if (!name.empty() && !decl.empty()) last[name] = decl;
            k = e;
        }
        if (last.empty()) return;
        for (auto &kv : last) {
            for (std::size_t a = css.find(kv.first); a != std::string::npos; a = css.find(kv.first, a + kv.first.size())) {
                const std::size_t colon = css.rfind(':', a), semi = css.rfind(';', a), brace = css.rfind('{', a);
                if (colon == std::string::npos || (semi != std::string::npos && semi > colon) || (brace != std::string::npos && brace > colon)) continue;
                const std::size_t pk = css.rfind("animation", colon);
                if (pk == std::string::npos || colon - pk > 16) continue;
                if (css.compare(pk, 19, "animation-duration") == 0) continue;
                const std::size_t close = css.find('}', a);
                if (close == std::string::npos) break;
                const std::string add = ";" + kv.second + ";";
                css.insert(close, add);
                a = close + add.size();
            }
        }
    }
    static void shadow_props(std::string &css) {   // b51
        std::size_t p = 0;
        while ((p = css.find("box-shadow", p)) != std::string::npos) {
            const char before = p ? css[p - 1] : ';';
            std::size_t c = p + 10; while (c < css.size() && std::isspace((unsigned char)css[c])) c++;
            if (c >= css.size() || css[c] != ':' || !(before == ';' || before == '{' || before == '-' || std::isspace((unsigned char)before) || before == '"')) { p += 10; continue; }
            std::size_t e = c + 1; int depth = 0;
            while (e < css.size() && !((css[e] == ';' || css[e] == '}' || css[e] == '"') && depth == 0)) { if (css[e] == '(') depth++; else if (css[e] == ')') depth--; e++; }
            std::string v = css.substr(c + 1, e - c - 1);
            std::size_t imp = v.find("!important"); if (imp != std::string::npos) v.erase(imp);
            // the first shadow of the list that is not inset
            std::string first; depth = 0; std::size_t st = 0;
            for (std::size_t i = 0; i <= v.size(); i++) {
                if (i < v.size() && v[i] == '(') depth++; else if (i < v.size() && v[i] == ')') depth--;
                if (i == v.size() || (v[i] == ',' && depth == 0)) { std::string one = v.substr(st, i - st); if (one.find("inset") == std::string::npos) { first = one; break; } st = i + 1; }
            }
            for (char &ch : first) if (ch == '"' || ch == ';') ch = ' ';
            const std::string add = first.empty() || first.find("none") != std::string::npos ? ";--pp-sh:none" : ";--pp-sh:" + first;
            css.insert(e, add);
            p = e + add.size();
        }
    }
    static void grid_to_flex(std::string &css) {
        if (css.find("keyframes") != std::string::npos) keyframes_final(css);   // first: its declarations get the other rewrites
        if (css.find("filter") != std::string::npos || css.find("clip-path") != std::string::npos) effect_props(css);
        if (css.find("object-") != std::string::npos) object_fit_props(css);
        if (css.find("box-shadow") != std::string::npos) shadow_props(css);
        if (css.find("sticky") != std::string::npos) sticky_props(css);
        if (css.find("overflow") != std::string::npos) overflow_props(css);
        if (css.find("direction") != std::string::npos) {   // b51: direction:rtl / ltr -> --pp-dir (not flex-direction)
            for (std::size_t q = css.find("direction"); q != std::string::npos; q = css.find("direction", q + 9)) {
                if (q >= 5 && css.compare(q - 5, 5, "flex-") == 0) continue;
                std::size_t c = q + 9; while (c < css.size() && std::isspace((unsigned char)css[c])) c++;
                if (c >= css.size() || css[c] != ':') continue;
                std::size_t e = css.find_first_of(";}\"", c); if (e == std::string::npos) e = css.size();
                std::string v = css.substr(c + 1, e - c - 1);
                const bool r = v.find("rtl") != std::string::npos, l = v.find("ltr") != std::string::npos;
                if (r || l) { const std::string add = r ? ";--pp-dir:rtl" : ";--pp-dir:ltr"; css.insert(e, add); q = e + add.size(); }
            }
        }
        if (css.find("transform") != std::string::npos || css.find("opacity") != std::string::npos) hide_props(css);
        // b51: the column count matters - each rule with display:grid and grid-template-columns also gets a rule for its
        // children: N tracks (repeat(N, ...) or N listed) -> each child N-th of the width; repeat(auto-fill / auto-fit,
        // minmax(W, 1fr)) -> children at least W wide that share the row; a child's grid-column: span K / 1 / -1 widens it
        std::string extra;
        std::size_t p = 0;
        int rules = 0;
        while ((p = css.find("grid-template-columns", p)) != std::string::npos && rules < 400) {
            const std::size_t ob = css.rfind('{', p), cb = css.find('}', p);
            if (ob == std::string::npos || cb == std::string::npos) break;
            const std::size_t prev = css.rfind('}', p);
            if (prev != std::string::npos && prev > ob) { p += 21; continue; }   // not inside a plain rule
            std::size_t sel0 = css.rfind('}', ob); sel0 = sel0 == std::string::npos ? 0 : sel0 + 1;
            const std::size_t at = css.rfind('{', ob - 1);
            if (at != std::string::npos && at >= sel0) sel0 = at + 1;   // inside @media { ... }
            std::string sel = css.substr(sel0, ob - sel0);
            while (!sel.empty() && std::isspace((unsigned char)sel.front())) sel.erase(0, 1);
            while (!sel.empty() && std::isspace((unsigned char)sel.back())) sel.pop_back();
            const std::string body = css.substr(ob + 1, cb - ob - 1);
            p = cb;
            if (sel.empty() || sel[0] == '@' || body.find("grid") == std::string::npos) continue;
            const std::size_t v0 = body.find(':', body.find("grid-template-columns")) + 1;
            std::size_t v1 = body.find(';', v0); if (v1 == std::string::npos) v1 = body.size();
            std::string v = body.substr(v0, v1 - v0);
            for (char &c : v) c = (char)std::tolower((unsigned char)c);
            std::string child;
            const std::size_t rp = v.find("repeat(");
            if (rp != std::string::npos) {
                const std::string a = v.substr(rp + 7);
                if (a.rfind("auto-fill", 0) == 0 || a.rfind("auto-fit", 0) == 0 || a.find("auto-") < 3) {
                    const std::size_t mm = a.find("minmax(");
                    int w = 200;
                    if (mm != std::string::npos) w = std::max(40, std::atoi(a.c_str() + mm + 7));
                    child = "flex:1 1 " + std::to_string(w) + "px;min-width:" + std::to_string(w) + "px;max-width:" + std::to_string(w * 2 - 8) + "px";   // the last row does not stretch to the edge
                } else {
                    const int n = std::atoi(a.c_str());
                    if (n >= 1 && n <= 24) { char b2[96]; std::snprintf(b2, sizeof b2, "flex:0 0 auto;width:%.3f%%", 100.0 / n - (n > 1 ? 1.6 : 0)); child = b2; }   // litehtml takes a % width, not a % basis; a little room for the gaps / margins
                }
            } else {   // the tracks listed one by one
                int n = 0, depth = 0; bool tok = false;
                for (char c : v) {
                    if (c == '(') depth++; else if (c == ')') depth--;
                    if (depth == 0 && std::isspace((unsigned char)c)) { if (tok) n++; tok = false; }
                    else if (c != '!' ) tok = true;
                }
                if (tok) n++;
                if (v.find("!important") != std::string::npos) n--;
                if (n >= 2 && n <= 24) { char b2[96]; std::snprintf(b2, sizeof b2, "flex:0 0 auto;width:%.3f%%", 100.0 / n - 1.6); child = b2; }
            }
            if (child.empty()) continue;
            // every selector of the list gets its children rule
            std::size_t s0 = 0;
            while (s0 < sel.size()) {
                std::size_t s1 = sel.find(',', s0); if (s1 == std::string::npos) s1 = sel.size();
                std::string one = sel.substr(s0, s1 - s0);
                while (!one.empty() && std::isspace((unsigned char)one.front())) one.erase(0, 1);
                while (!one.empty() && std::isspace((unsigned char)one.back())) one.pop_back();
                if (!one.empty()) extra += one + ">*{" + child + ";box-sizing:border-box}\n";
                s0 = s1 + 1;
            }
            rules++;
        }
        static const char *from[] = {"display:grid", "display: grid", "display:inline-grid", "display: inline-grid", nullptr};
        static const char *to[] = {"display:flex;flex-wrap:wrap", "display:flex;flex-wrap:wrap", "display:inline-flex;flex-wrap:wrap", "display:inline-flex;flex-wrap:wrap"};
        for (int k = 0; from[k]; k++)
            for (std::size_t q = css.find(from[k]); q != std::string::npos; q = css.find(from[k], q + std::strlen(to[k])))
                css.replace(q, std::strlen(from[k]), to[k]);
        // spans: a child that covers the whole row
        extra += "[style*=\"grid-column: 1 / -1\"],[style*=\"grid-column:1/-1\"]{flex:0 0 auto;width:100%;max-width:100%}\n";
        if (!extra.empty()) css += "\n/* ppweb: grid columns */\n" + extra;
    }
    // Fase 6: @font-face { font-family: X; src: url(...) } -> download the TTF / OTF / WOFF (FreeType reads them; WOFF2
    // needs brotli and is skipped) and keep it under the family name for create_font
    void scan_font_faces(const std::string &css, const std::string &base) {
        if (!g_fetch) return;
        std::size_t p = 0;
        int n = 0;
        int scanned = 0;
        while ((p = css.find("@font-face", p)) != std::string::npos && n < 16 && scanned++ < 200) {
            const std::size_t ob = css.find('{', p), cb = ob == std::string::npos ? ob : css.find('}', ob);
            if (cb == std::string::npos) break;
            const std::string blk = css.substr(ob + 1, cb - ob - 1);
            p = cb + 1;
            std::string fam;
            std::size_t f = blk.find("font-family");
            if (f != std::string::npos) {
                std::size_t c = blk.find(':', f), e = blk.find(';', c);
                if (c != std::string::npos) fam = blk.substr(c + 1, e == std::string::npos ? std::string::npos : e - c - 1);
            }
            while (!fam.empty() && (fam.front() == ' ' || fam.front() == '"' || fam.front() == '\'')) fam.erase(0, 1);
            while (!fam.empty() && (fam.back() == ' ' || fam.back() == '"' || fam.back() == '\'')) fam.pop_back();
            { std::string u; for (std::size_t i = 0; i < fam.size(); i++) { if (fam[i] == '\\' && i + 1 < fam.size()) { u += fam[++i]; } else u += fam[i]; } fam = u; }   // b51: "Source Sans\ 3"
            for (char &c : fam) c = (char)std::tolower((unsigned char)c);
            if (fam.empty()) continue;
            // b51: unicode-range - sites split a family into one file per script (cyrillic, greek, latin...): the file
            // that covers Latin ("A", U+0041) is the one to keep; one without a range covers everything
            bool latin = true;
            {
                const std::size_t ur = blk.find("unicode-range");
                if (ur != std::string::npos) {
                    latin = false;
                    std::size_t q = blk.find(':', ur) + 1, e2 = blk.find(';', q); if (e2 == std::string::npos) e2 = blk.size();
                    std::string r = blk.substr(q, e2 - q);
                    for (char &c : r) c = (char)std::tolower((unsigned char)c);
                    std::size_t k = 0;
                    while ((k = r.find("u+", k)) != std::string::npos) {
                        k += 2;
                        std::string a = r.substr(k, r.find_first_of(",;", k) - k);
                        unsigned lo = 0, hi = 0;
                        const std::size_t dash = a.find('-');
                        if (a.find('?') != std::string::npos) { std::string l = a, h = a; for (char &c : l) if (c == '?') c = '0'; for (char &c : h) if (c == '?') c = 'f'; lo = std::strtoul(l.c_str(), nullptr, 16); hi = std::strtoul(h.c_str(), nullptr, 16); }
                        else if (dash != std::string::npos) { lo = std::strtoul(a.substr(0, dash).c_str(), nullptr, 16); hi = std::strtoul(a.substr(dash + 1).c_str(), nullptr, 16); }
                        else lo = hi = std::strtoul(a.c_str(), nullptr, 16);
                        if (lo <= 0x41 && hi >= 0x41) { latin = true; break; }
                    }
                }
                const bool bold_face = blk.find("font-weight:7") != std::string::npos || blk.find("font-weight: 7") != std::string::npos || blk.find("bold") != std::string::npos;
                const bool italic_face = blk.find("italic") != std::string::npos;
                if (!latin || bold_face || italic_face) {   // keep it only when nothing better is there (the regular Latin face wins)
                    if (webfonts.count(fam)) continue;
                    if (!latin) continue;
                }
                else if (webfonts_latin.count(fam)) continue;   // the regular Latin one is already in
            }
            std::string best;
            std::size_t u = 0;
            while ((u = blk.find("url(", u)) != std::string::npos) {
                std::size_t e = blk.find(')', u);
                if (e == std::string::npos) break;
                std::string link = blk.substr(u + 4, e - u - 4);
                u = e;
                while (!link.empty() && (link.front() == '"' || link.front() == '\'' || link.front() == ' ')) link.erase(0, 1);
                while (!link.empty() && (link.back() == '"' || link.back() == '\'' || link.back() == ' ')) link.pop_back();
                std::string low = link; for (char &c : low) c = (char)std::tolower((unsigned char)c);
                if (low.rfind("data:", 0) == 0) continue;
                if (low.find(".ttf") != std::string::npos || low.find(".otf") != std::string::npos) { best = link; break; }
                if (low.find(".woff2") != std::string::npos) { if (best.empty() || best.find(".woff2") == std::string::npos) best = link; continue; }   // b51: decoded below
                if (low.find(".woff") != std::string::npos && best.empty()) best = link;
            }
            if (best.empty()) continue;
            char *b = nullptr; int len = 0;
            if (g_fetch(resolve(best, base).c_str(), &b, &len) && b && len > 1000) {
                unsigned char *ttf = nullptr; int tl = 0;
                if (len > 4 && !std::memcmp(b, "wOF2", 4)) {   // b51: WOFF2 -> TrueType
                    if (ppweb_woff2_to_ttf((const unsigned char *)b, len, &ttf, &tl) && ttf) { webfonts[fam].assign(ttf, ttf + tl); n++; }
                    std::free(ttf);
                } else { webfonts[fam].assign(b, b + len); n++; }
                const bool regular = blk.find("italic") == std::string::npos && blk.find("font-weight:7") == std::string::npos && blk.find("font-weight: 7") == std::string::npos;
                if (latin && regular) webfonts_latin.insert(fam);
            }
            if (b) std::free(b);
        }
    }
    void import_css(std::string &text, const std::string &url, std::string &baseurl) override {
        // Fase 4: @import and <link rel=stylesheet> - fetched through PS Play's http client
        if (!g_fetch || url.empty()) return;
        const std::string u = resolve(url, baseurl);
        {   // b51: every re-layout re-creates the document and asks again: the text of each sheet is kept for the session
            auto it = css_cache.find(u);
            if (it != css_cache.end()) { text = it->second; baseurl = u; return; }
        }
        char *b = nullptr; int n = 0;
        if (g_fetch(u.c_str(), &b, &n) && b) { text.assign(b, n); baseurl = u; scan_font_faces(text, u); grid_to_flex(text);
            if (css_cache.size() > 200) css_cache.clear();
            css_cache[u] = text; }
        if (b) std::free(b);
    }
    void set_clip(const litehtml::position &p, const litehtml::border_radiuses &) override { canvas.clips.push_back(p); canvas.clip_recalc(); }   // b51
    void del_clip() override { if (!canvas.clips.empty()) canvas.clips.pop_back(); canvas.clip_recalc(); }
    void get_viewport(litehtml::position &v) const override { v.x = 0; v.y = 0; v.width = viewport_w; v.height = viewport_h; }
    void get_media_features(litehtml::media_features &m) const override { m.type = litehtml::media_type_screen; m.width = viewport_w; m.height = viewport_h; m.device_width = viewport_w; m.device_height = viewport_h; m.color = 8; m.resolution = 96; }
    void get_language(std::string &l, std::string &c) const override { l = "en"; c = ""; }
};

} // namespace ppweb

// C hooks the bridge calls (so ppweb_bridge.c stays plain C). One container + document, rendered on the engine thread.
extern "C" {
static ppweb::container *g_ct = nullptr;
static std::shared_ptr<litehtml::document> g_doc;

void ppweb_container_init(const char *font_path) {
    if (g_ct) return;
    g_ct = new ppweb::container();
    std::string p = font_path ? font_path : "";
    if (p.size() > 4 && (p.compare(p.size() - 4, 4, ".ttf") == 0 || p.compare(p.size() - 4, 4, ".otf") == 0)) g_ct->set_font_file(p.c_str());
    else {   // Fase 6: a folder with the DejaVu faces (assets/browser_fonts)
        g_ct->set_font_dir(p);
        if (!g_ct->faces[0][0].empty()) { g_ct->font_len = (long)g_ct->faces[0][0].size(); g_ct->font_data = g_ct->faces[0][0].data(); }
    }
}
static int g_last_w = 0;
static int g_c_scroll = 0;     // Fase 7: the scroll the frame holds
static bool g_c_valid = false;
extern "C" { int ppweb_sticky_seen = 0; }   // b51: set by the litehtml patch when it draws a sticky box

static const char *ci_find(const char *hay, const char *needle);
static const char *ci_strstr2(const char *hay, const char *needle) {
    if (!*needle) return hay;
    for (; *hay; hay++) { const char *h = hay, *n = needle; while (*h && *n && (*h | 32) == (*n | 32)) { h++; n++; } if (!*n) return hay; }
    return nullptr;
}
static void extract_scripts(const char *html, std::vector<std::string> &out) {
    const char *p = html;
    while ((p = ci_strstr2(p, "<script")) != nullptr) {
        const char *gt = std::strchr(p, '>'); if (!gt) break;
        std::string tag(p, gt - p);
        const char *end = ci_strstr2(gt + 1, "</script"); if (!end) break;
        const char *sp = ci_strstr2(tag.c_str(), " src");
        if (sp) {   // Fase 4: an external script - fetched through the bridge (in document order)
            std::string t2(sp + 4);
            std::size_t q = t2.find_first_of("\"'");
            std::string src;
            if (q != std::string::npos) { std::size_t e = t2.find(t2[q], q + 1); if (e != std::string::npos) src = t2.substr(q + 1, e - q - 1); }
            else { std::size_t eq = t2.find('='); if (eq != std::string::npos) { src = t2.substr(eq + 1); std::size_t sp2 = src.find_first_of(" >"); if (sp2 != std::string::npos) src.resize(sp2); } }
            const bool js = ci_strstr2(tag.c_str(), "type=") == nullptr || ci_strstr2(tag.c_str(), "javascript") || ci_strstr2(tag.c_str(), "module") == nullptr;
            if (!src.empty() && js && g_fetch && g_ct) {
                const std::string u = g_ct->resolve(src, g_ct->base_url);
                char *b = nullptr; int n = 0;
                if (g_fetch(u.c_str(), &b, &n) && b && n > 0 && n < (4 << 20)) out.emplace_back(b, n);
                if (b) std::free(b);
            }
        }
        else out.emplace_back(gt + 1, end - gt - 1);
        p = end + 8;
    }
}

// Fase 4: form controls - litehtml gives them no box of their own, so the master CSS sizes them and their value /
// label is painted over that box after the page is drawn.
static const char *kFormCss =
    "input,textarea,select,button{display:inline-block;border:1px solid #5f6368;background-color:#303134;color:#e8eaed;"
    "padding:4px 8px;margin:2px;font-size:15px}"
    "textarea{height:60px;width:320px}input[type=submit],input[type=button],button{width:auto;min-width:80px;background-color:#3c4043}"
    "input[type=hidden]{display:none}input[type=checkbox],input[type=radio]{width:14px;height:14px;padding:0}"
    // Fase 8: media and frames
    "video{display:inline-block;width:640px;height:360px;background-color:#000}"
    "audio{display:inline-block;width:320px;height:44px;background-color:#303134;border-radius:22px}audio:not([controls]){display:none}"
    "iframe,embed{display:inline-block;width:300px;height:150px;border:1px solid #5f6368;background-color:#28292c}"
    // b51: right-to-left (the litehtml patch mirrors the lines of a block with --pp-dir:rtl)
    "[dir=rtl],[dir=\"rtl\"]{--pp-dir:rtl}[dir=ltr],[dir=\"ltr\"]{--pp-dir:ltr}"
    // b51: text only for screen readers (sites hide it with clip / 1px boxes litehtml does not honour)
    ".sr-only,.visually-hidden,.visuallyhidden,.screen-reader-text,.screen-reader-only,.a11y-hidden,.u-hidden-visually,.offscreen,.hidden-visually,.vh,.sr-only-focusable:not(:focus),.assistive-text,.element-invisible,.show-for-sr{display:none}";
static void paint_form_values(int scroll) {
    if (!g_ct || !g_doc || !g_doc->root()) return;
    litehtml::elements_list ins;
    for (const char *t : {"input", "textarea", "button", "select"}) { auto l = g_doc->root()->select_all(t); ins.insert(ins.end(), l.begin(), l.end()); }
    litehtml::font_metrics fm;
    litehtml::font_description fd; fd.size = 15;
    litehtml::uint_ptr f = g_ct->create_font(fd, g_doc.get(), &fm);
    for (auto &e : ins) {
        litehtml::position p = e->get_placement();
        const char *ty = e->get_attr("type");
        const char *tag = e->get_tagName();
        std::string v;
        if (tag && !strcasecmp(tag, "button")) continue;   // b51: litehtml draws a <button>'s own content
        else if (ty && (!strcasecmp(ty, "submit") || !strcasecmp(ty, "button"))) v = e->get_attr("value") ? e->get_attr("value") : "Submit";
        else if (ty && (!strcasecmp(ty, "checkbox") || !strcasecmp(ty, "radio"))) v = e->get_attr("checked") ? "x" : "";
        else if (ty && !strcasecmp(ty, "password")) { const char *pv = e->get_attr("value"); v.assign(pv ? std::strlen(pv) : 0, '*'); }
        else if (ty && !strcasecmp(ty, "file")) { const char *fn = e->get_attr("data-ppfile"); v = fn ? std::string("\xF0\x9F\x93\x8E ") + fn : std::string("Choose a file..."); }   // b51
        else { const char *pv = e->get_attr("value"); v = pv ? pv : ""; if (v.empty() && e->get_attr("placeholder")) v = e->get_attr("placeholder"); }
        if (v.empty()) continue;
        litehtml::web_color c = (e->get_attr("value") || (tag && !strcasecmp(tag, "button"))) ? litehtml::web_color(232, 234, 237) : litehtml::web_color(154, 160, 166);
        litehtml::position tp((int)p.x + 8, (int)(p.y - scroll + (p.height - fm.height) / 2), (int)p.width - 16, (int)fm.height);
        if ((int)(tp.y + tp.height) < 0 || (int)tp.y > g_ct->canvas.h) continue;
        g_ct->draw_text(0, v.c_str(), f, c, tp);
    }
    g_ct->delete_font(f);
}
// Fase 8: the url of a media element (src, or the first <source>), resolved; YouTube embeds become "ppweb-youtube:<id>"
static std::string media_url(const litehtml::element::ptr &e) {
    std::string src = e->get_attr("src") ? e->get_attr("src") : "";
    if (src.empty()) for (auto &c : e->children()) if (c->get_tagName() && !strcasecmp(c->get_tagName(), "source") && c->get_attr("src")) { src = c->get_attr("src"); break; }
    if (src.empty() && e->get_attr("data")) src = e->get_attr("data");
    if (src.empty()) return src;
    src = g_ct->resolve(src, g_ct->base_url);
    std::size_t y = src.find("youtube.com/embed/");
    if (y == std::string::npos) y = src.find("youtube-nocookie.com/embed/");
    if (y != std::string::npos) { std::size_t a = src.find("/embed/", y) + 7; std::string id = src.substr(a, src.find_first_of("?&/#", a) - a); if (id.size() >= 10) return "ppweb-youtube:" + id; }
    return src;
}
static void paint_media(int scroll) {
    if (!g_ct || !g_doc || !g_doc->root()) return;
    litehtml::font_metrics fm;
    litehtml::font_description fd; fd.size = 16; fd.weight = 600;
    litehtml::uint_ptr f = g_ct->create_font(fd, g_doc.get(), &fm);
    for (const char *tag : {"video", "audio", "iframe", "embed"}) {
        for (auto &e : g_doc->root()->select_all(tag)) {
            litehtml::position p = e->get_placement();
            const int x = (int)p.x, y = (int)p.y - scroll, w = (int)p.width, h = (int)p.height;
            if (w <= 0 || h <= 0 || y + h < 0 || y > g_ct->canvas.h) continue;
            const bool frame = !strcasecmp(tag, "iframe") || !strcasecmp(tag, "embed");
            const std::string u = media_url(e);
            const bool yt = u.rfind("ppweb-youtube:", 0) == 0;
            if (!frame || yt) {
                // b51: a video playing in the page - its newest frame, fitted (contain) in the box; no play button while it plays
                if (const char *vid = e->get_attr("data-ppvideo")) {
                    auto vit = g_ct->images.find(std::string("ppweb-video:") + vid);
                    if (vit != g_ct->images.end() && vit->second.w > 0) {
                        const auto &im = vit->second;
                        const double sc = std::min((double)w / im.w, (double)h / im.h);
                        const int dw = std::max(1, (int)(im.w * sc)), dh = std::max(1, (int)(im.h * sc)), ox = x + (w - dw) / 2, oy = y + (h - dh) / 2;
                        for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) g_ct->canvas.blend(x + xx, y + yy, litehtml::web_color(0, 0, 0), 255);
                        for (int yy = 0; yy < dh; yy++) { const unsigned char *row = &im.rgba[(size_t)(im.h * yy / dh) * im.w * 4];
                            for (int xx = 0; xx < dw; xx++) { const unsigned char *s2 = row + (size_t)(im.w * xx / dw) * 4; g_ct->canvas.blend(ox + xx, oy + yy, litehtml::web_color(s2[0], s2[1], s2[2]), 255); } }
                        if (e->get_attr("data-ppplaying")) continue;
                    }
                }
                if (const char *poster = e->get_attr("poster")) {   // the poster image, when it is loaded
                    auto it = g_ct->images.find(g_ct->resolve(poster, g_ct->base_url));
                    if (it != g_ct->images.end() && it->second.w > 0)
                        for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
                            const unsigned char *s = &it->second.rgba[((std::size_t)(it->second.h * yy / h) * it->second.w + it->second.w * xx / w) * 4];
                            g_ct->canvas.blend(x + xx, y + yy, litehtml::web_color(s[0], s[1], s[2]), s[3]);
                        }
                }
                // the play button: a dark disc with a white triangle
                const int r = std::min(28, std::min(w, h) / 3), cx = x + w / 2, cy = y + h / 2;
                for (int yy = -r; yy <= r; yy++) for (int xx = -r; xx <= r; xx++) if (xx * xx + yy * yy <= r * r) g_ct->canvas.blend(cx + xx, cy + yy, litehtml::web_color(0, 0, 0), 170);
                for (int yy = -r / 2; yy <= r / 2; yy++) for (int xx = -r / 3; xx <= r / 2; xx++) if (xx + r / 3 <= (r / 2 - std::abs(yy)) * 5 / 3) g_ct->canvas.blend(cx + xx, cy + yy, litehtml::web_color(255, 255, 255), 255);
                const char *lbl = yt ? "YouTube - Cross: play in PS Play" : !strcasecmp(tag, "audio") ? "Audio - Cross: play" : "Video - Cross: play in PS Play";
                if (h >= 60) g_ct->draw_text(0, lbl, f, litehtml::web_color(232, 234, 237), litehtml::position(x + 12, y + h - (int)fm.height - 10, w - 24, (int)fm.height));
            } else {   // a frame: its page (rendered by ppweb_render_frame), else where it points
                const char *fid = e->get_attr("data-ppid");
                auto fit = fid ? g_ct->images.find(std::string("ppweb-frame:") + fid) : g_ct->images.end();
                if (fit != g_ct->images.end() && fit->second.w > 0) {
                    const auto &im = fit->second;
                    for (int yy = 0; yy < h && yy < im.h; yy++) for (int xx = 0; xx < w && xx < im.w; xx++) {
                        const unsigned char *s2 = &im.rgba[((std::size_t)yy * im.w + xx) * 4];
                        g_ct->canvas.blend(x + xx, y + yy, litehtml::web_color(s2[0], s2[1], s2[2]), s2[3]);
                    }
                    continue;
                }
                std::string host = u;
                std::size_t a = host.find("://"); if (a != std::string::npos) host = host.substr(a + 3); host = host.substr(0, host.find('/'));
                const std::string lbl = std::string("Frame: ") + (host.empty() ? "(empty)" : host) + " - Cross: open";
                g_ct->draw_text(0, lbl.c_str(), f, litehtml::web_color(154, 160, 166), litehtml::position(x + 12, y + h / 2 - (int)fm.height / 2, w - 24, (int)fm.height));
            }
        }
    }
    g_ct->delete_font(f);
}

// ---- b49: the page source prepared for litehtml ----
// * inline <svg> (logos, icons: most sites draw them so) -> <img src="data:image/svg+xml;base64,..."> with the svg's
//   class / style / width / height, so the picture is drawn by nanosvg and sized by the page's CSS
// * lazy pictures: <img> with no src (or a 1x1 placeholder) gets its data-src / data-lazy-src / data-original / the
//   first srcset candidate - the page's script that swaps them in does not run here
// * CSS grid -> wrapping flex in <style> and style="" (litehtml has no grid)
static const char *ci_find(const char *hay, const char *needle);
static std::string tag_attr_of(const std::string &tag, const char *name) {
    std::string low = tag; for (char &c : low) c = (char)std::tolower((unsigned char)c);
    const std::string key = std::string(" ") + name + "=";
    std::size_t p = low.find(key);
    if (p == std::string::npos) { std::string k2 = std::string("\n") + name + "="; p = low.find(k2); if (p == std::string::npos) return std::string(); }
    p += key.size();
    if (p >= tag.size()) return std::string();
    const char q = tag[p];
    if (q == '"' || q == '\'') { const std::size_t e = tag.find(q, p + 1); return e == std::string::npos ? std::string() : tag.substr(p + 1, e - p - 1); }
    const std::size_t e = tag.find_first_of(" >\t\n", p);
    return tag.substr(p, e == std::string::npos ? std::string::npos : e - p);
}
static std::string b64(const std::string &in) {
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; unsigned v = 0; int bits = 0;
    for (unsigned char c : in) { v = (v << 8) | c; bits += 8; while (bits >= 6) { bits -= 6; o += t[(v >> bits) & 63]; } }
    if (bits) o += t[(v << (6 - bits)) & 63];
    while (o.size() % 4) o += '=';
    return o;
}
static std::string prepare_html(const char *src) {
    std::string h = src ? src : "";
    // inline svg
    std::string out;
    out.reserve(h.size());
    std::size_t p = 0;
    int svgs = 0;
    for (;;) {
        const char *f = ci_find(h.c_str() + p, "<svg");
        if (!f || svgs > 400) { out.append(h, p, std::string::npos); break; }
        const std::size_t a = (std::size_t)(f - h.c_str());
        const char *ef = ci_find(h.c_str() + a, "</svg>");
        if (!ef) { out.append(h, p, std::string::npos); break; }
        const std::size_t e = (std::size_t)(ef - h.c_str()) + 6;
        const std::size_t gt = h.find('>', a);
        const std::string tag = gt != std::string::npos && gt < e ? h.substr(a, gt - a + 1) : std::string();
        std::string svg = h.substr(a, e - a);
        if (svg.find("xmlns") == std::string::npos) svg.insert(4, " xmlns=\"http://www.w3.org/2000/svg\"");
        std::string img = "<img src=\"data:image/svg+xml;base64," + b64(svg) + "\"";
        for (const char *at : {"class", "style", "width", "height", "id"}) {
            const std::string v = tag_attr_of(tag, at);
            if (!v.empty()) { std::string q = v; for (char &c : q) if (c == '"') c = '\''; img += std::string(" ") + at + "=\"" + q + "\""; }
        }
        img += ">";
        out.append(h, p, a - p);
        out += img;
        p = e;
        svgs++;
    }
    h.swap(out);
    // lazy images
    out.clear();
    p = 0;
    for (;;) {
        const char *f = ci_find(h.c_str() + p, "<img");
        if (!f) { out.append(h, p, std::string::npos); break; }
        const std::size_t a = (std::size_t)(f - h.c_str()), gt = h.find('>', a);
        if (gt == std::string::npos) { out.append(h, p, std::string::npos); break; }
        std::string tag = h.substr(a, gt - a + 1);
        const std::string cur = tag_attr_of(tag, "src");
        const bool placeholder = cur.empty() || (cur.rfind("data:image/gif", 0) == 0 && cur.size() < 200) || cur.find("blank.gif") != std::string::npos || cur.find("placeholder") != std::string::npos;
        if (placeholder) {
            std::string real;
            for (const char *at : {"data-src", "data-lazy-src", "data-original", "data-lazy", "data-url"}) { real = tag_attr_of(tag, at); if (!real.empty()) break; }
            if (real.empty()) {
                std::string ss = tag_attr_of(tag, "srcset"); if (ss.empty()) ss = tag_attr_of(tag, "data-srcset");
                if (!ss.empty()) { std::size_t sp = ss.find_first_of(" ,"); real = ss.substr(0, sp); }
            }
            if (!real.empty()) {
                if (!cur.empty()) { const std::size_t sp = tag.find(cur); tag.replace(sp, cur.size(), real); }
                else tag.insert(4, " src=\"" + real + "\"");
            }
        }
        out.append(h, p, a - p);
        out += tag;
        p = gt + 1;
    }
    h.swap(out);
    // grid in each <style> block (its children rules go inside that block); in style="" only the display changes
    out.clear();
    p = 0;
    for (;;) {
        const char *f = ci_find(h.c_str() + p, "<style");
        if (!f) { out.append(h, p, std::string::npos); break; }
        const std::size_t a = (std::size_t)(f - h.c_str()), gt = h.find('>', a);
        const char *ef = gt == std::string::npos ? nullptr : ci_find(h.c_str() + gt, "</style>");
        if (!ef) { out.append(h, p, std::string::npos); break; }
        const std::size_t e = (std::size_t)(ef - h.c_str());
        std::string css = h.substr(gt + 1, e - gt - 1);
        if (css.find("grid") != std::string::npos || css.find("object-") != std::string::npos || css.find("transform") != std::string::npos || css.find("opacity") != std::string::npos || css.find("box-shadow") != std::string::npos || css.find("sticky") != std::string::npos || css.find("overflow") != std::string::npos || css.find("direction") != std::string::npos || css.find("filter") != std::string::npos || css.find("clip-path") != std::string::npos || css.find("keyframes") != std::string::npos) ppweb::container::grid_to_flex(css);
        out.append(h, p, gt + 1 - p);
        out += css;
        p = e;
    }
    h.swap(out);
    for (const char *g : {"display:grid", "display: grid"})
        for (std::size_t q = h.find(g); q != std::string::npos; q = h.find(g, q + 20)) h.replace(q, std::strlen(g), "display:flex;flex-wrap:wrap");
    {   // b51: inline transform / opacity (style="..."), the same rule as the sheets
        std::string o2; o2.reserve(h.size());
        std::size_t q0 = 0;
        for (;;) {
            const std::size_t a = h.find(" style=\"", q0);
            if (a == std::string::npos) { o2.append(h, q0, std::string::npos); break; }
            const std::size_t v0 = a + 8, v1 = h.find('"', v0);
            if (v1 == std::string::npos) { o2.append(h, q0, std::string::npos); break; }
            std::string st = h.substr(v0, v1 - v0);
            if (st.find("transform") != std::string::npos || st.find("opacity") != std::string::npos) { st = ";" + st; ppweb::container::hide_props(st); st.erase(0, 1); }
            if (st.find("box-shadow") != std::string::npos) { st = ";" + st; ppweb::container::shadow_props(st); st.erase(0, 1); }
            if (st.find("sticky") != std::string::npos) { st = ";" + st; ppweb::container::sticky_props(st); st.erase(0, 1); }
            if (st.find("overflow") != std::string::npos) { st = "{" + st; ppweb::container::overflow_props(st); st.erase(0, 1); }
            if (st.find("filter") != std::string::npos || st.find("clip-path") != std::string::npos) { st = ";" + st; ppweb::container::effect_props(st); st.erase(0, 1); }
            o2.append(h, q0, v0 - q0); o2 += st; q0 = v1;
        }
        h.swap(o2);
    }
    for (const char *g : {"object-fit:", "object-fit: "})   // b51: inline object-fit
        for (std::size_t q = h.find(g); q != std::string::npos; q = h.find(g, q + 30)) {
            const std::size_t v0 = q + std::strlen(g), v1 = h.find_first_of(";\"'", v0);
            if (v1 == std::string::npos) break;
            const std::string add = ";--pp-of:" + h.substr(v0, v1 - v0);
            h.insert(v1, add);
            q = v1 + add.size() - 30 + 1;
        }
    return h;
}
void ppweb_render(const char *html, const char *base_url, unsigned char *rgba, int w, int h, const char *master_css) {
    if (!g_ct) return;
    g_ct->canvas.px = rgba; g_ct->canvas.w = w; g_ct->canvas.h = h;
    g_ct->canvas.clips.clear(); g_ct->canvas.clip_recalc();
    g_ct->viewport_w = w; g_ct->viewport_h = h;
    g_ct->base_url = base_url ? base_url : "";
    g_ct->links.clear();
    static const bool prof = std::getenv("PPWEB_PROFILE") != nullptr;   // b51: the time of each phase (stderr)
    auto T = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t0 = T();
    if (html) g_ct->scan_font_faces(html, g_ct->base_url);   // Fase 6: inline @font-face in <style>
    const double t1 = T();
    static std::string full_css = std::string(litehtml::master_css) + kFormCss;   // Fase 4: + form controls
    const std::string prepared = prepare_html(html);   // b49: inline svg, lazy pictures, grid
    const double t2 = T();
    ppweb_sticky_seen = 0;   // b51: the new document tells again
    g_doc = litehtml::document::createFromString(prepared, g_ct, master_css ? master_css : full_css.c_str());
    if (!g_doc) return;
    const double t3 = T();
    g_doc->render(w);
    g_last_w = w;
    const double t4 = T();
    litehtml::position clip(0, 0, w, h);
    g_doc->draw((litehtml::uint_ptr)0, 0, 0, &clip);
    if (prof) std::fprintf(stderr, "ppweb_render: fonts %.0f | prepare %.0f | parse+css %.0f | layout %.0f | draw %.0f ms (%zu bytes)\n", t1 - t0, t2 - t1, t3 - t2, t4 - t3, T() - t4, prepared.size());
    // b51 (ppweb v2): the page scripts run in the JS runtime (ppweb_js.cpp) on its own DOM; this is only the layout
    paint_form_values(0);
    paint_media(0);
    g_c_scroll = 0; g_c_valid = true;   // Fase 7
}
// Fase 7: incremental scrolling. The frame already holds the page at g_c_scroll: the rows that stay visible are moved,
// and only the strip the scroll exposed is painted (clip + canvas row limits). A page with position:fixed boxes, a
// width change or a jump of a whole screen paints everything.
static void paint_rows(unsigned char *rgba, int w, int h, int scroll, int y0, int y1) {
    if (y1 <= y0) return;
    for (int y = y0; y < y1; y++) { unsigned char *r = rgba + (std::size_t)y * w * 4; for (int x = 0; x < w; x++) { r[x * 4] = 0x20; r[x * 4 + 1] = 0x21; r[x * 4 + 2] = 0x24; r[x * 4 + 3] = 255; } }
    g_ct->canvas.cy0 = y0; g_ct->canvas.cy1 = y1;
    litehtml::position clip(0, y0, w, y1 - y0);
    g_doc->draw((litehtml::uint_ptr)0, 0, -scroll, &clip);
    paint_form_values(scroll);
    paint_media(scroll);
    g_ct->canvas.cy0 = 0; g_ct->canvas.cy1 = 1 << 30;
}
void ppweb_paint_scrolled(unsigned char *rgba, int w, int h, int scroll) {
    if (!g_ct || !g_doc) return;
    g_ct->canvas.px = rgba; g_ct->canvas.w = w; g_ct->canvas.h = h;
    bool full = !g_c_valid;
    if (w != g_last_w) { g_doc->render(w); g_last_w = w; full = true; }
    litehtml::position::vector fixed;
    g_doc->get_fixed_boxes(fixed);
    const int dy = scroll - g_c_scroll;
    if (!fixed.empty() || ppweb_sticky_seen || dy >= h || -dy >= h) full = true;   // b51: sticky boxes move with the scroll
    if (full) paint_rows(rgba, w, h, scroll, 0, h);
    else if (dy > 0) {   // content moves up: keep rows dy..h at 0..h-dy, paint the bottom strip
        std::memmove(rgba, rgba + (std::size_t)dy * w * 4, (std::size_t)(h - dy) * w * 4);
        paint_rows(rgba, w, h, scroll, h - dy, h);
    } else if (dy < 0) {
        std::memmove(rgba + (std::size_t)(-dy) * w * 4, rgba, (std::size_t)(h + dy) * w * 4);
        paint_rows(rgba, w, h, scroll, 0, -dy);
    }
    g_c_scroll = scroll;
    g_c_valid = true;
}
int ppweb_doc_height(void) { return g_doc ? (int)g_doc->height() : 0; }
/* the bridge calls these: take the next url litehtml wants, and deliver its bytes once downloaded */
int ppweb_next_image(char *url, int cap) {
    if (!g_ct || g_ct->want_images_.empty()) return 0;
    std::snprintf(url, cap, "%s", g_ct->want_images_.front().c_str());
    g_ct->want_images_.erase(g_ct->want_images_.begin());
    return 1;
}
// b51: a picture decoded (and shrunk) on a download thread; installed in the cache later by the engine thread
struct PreparedImg { std::vector<unsigned char> rgba; int w = 0, h = 0, ow = 0, oh = 0; };
extern "C" void *ppweb_image_prepare(const unsigned char *bytes, int len) {
    unsigned char *rgba = nullptr; int w = 0, h = 0;
    if (!bytes || len <= 0 || !ppweb_decode_image(bytes, len, &rgba, &w, &h) || !rgba || w <= 0 || h <= 0) { std::free(rgba); return nullptr; }
    PreparedImg *p = new PreparedImg();
    p->ow = w; p->oh = h;
    { int nw = 0, nh = 0; ppweb_last_natural(&nw, &nh); if (nw > 0 && nh > 0) { p->ow = nw; p->oh = nh; } }
    if (w > 1600) {
        const int f = (w + 1599) / 1600, nw = w / f, nh = std::max(1, h / f);
        p->rgba.assign((std::size_t)nw * nh * 4, 0);
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                unsigned acc[4] = {0, 0, 0, 0};
                for (int yy = 0; yy < f; yy++) for (int xx = 0; xx < f; xx++) { const unsigned char *s2 = rgba + ((std::size_t)(y * f + yy) * w + x * f + xx) * 4; for (int k = 0; k < 4; k++) acc[k] += s2[k]; }
                for (int k = 0; k < 4; k++) p->rgba[((std::size_t)y * nw + x) * 4 + k] = (unsigned char)(acc[k] / (f * f));
            }
        p->w = nw; p->h = nh;
    } else { p->w = w; p->h = h; p->rgba.assign(rgba, rgba + (size_t)w * h * 4); }
    std::free(rgba);
    return p;
}
extern "C" void ppweb_image_install(const char *url, void *prepared) {
    PreparedImg *p = static_cast<PreparedImg *>(prepared);
    if (g_ct && url) {
        ppweb::Img &im = g_ct->images[url];
        im.tried = true;
        if (p) { im.w = p->w; im.h = p->h; im.ow = p->ow; im.oh = p->oh; im.rgba.swap(p->rgba); }
    }
    delete p;
}
extern "C" void ppweb_image_discard(void *prepared) { delete static_cast<PreparedImg *>(prepared); }
void ppweb_feed_image(const char *url, const unsigned char *bytes, int len) {
    if (!g_ct || !url) return;
    ppweb::Img &im = g_ct->images[url];
    im.tried = true;
    unsigned char *rgba = nullptr; int w = 0, h = 0;
    if (bytes && len > 0 && ppweb_decode_image(bytes, len, &rgba, &w, &h) && rgba && w > 0 && h > 0) {
        im.ow = w; im.oh = h;   // the page lays it out at its natural size; the pixels kept may be fewer
        { int nw = 0, nh = 0; ppweb_last_natural(&nw, &nh); if (nw > 0 && nh > 0) { im.ow = nw; im.oh = nh; } }   // b49: SVG
        if (w > 1600) {   // b47 opt: box-downscale big pictures (the page frame is 1280 wide)
            const int f = (w + 1599) / 1600, nw = w / f, nh = std::max(1, h / f);
            im.rgba.assign((std::size_t)nw * nh * 4, 0);
            for (int y = 0; y < nh; y++)
                for (int x = 0; x < nw; x++) {
                    unsigned acc[4] = {0, 0, 0, 0};
                    for (int yy = 0; yy < f; yy++) for (int xx = 0; xx < f; xx++) { const unsigned char *s = rgba + ((std::size_t)(y * f + yy) * w + x * f + xx) * 4; for (int k = 0; k < 4; k++) acc[k] += s[k]; }
                    for (int k = 0; k < 4; k++) im.rgba[((std::size_t)y * nw + x) * 4 + k] = (unsigned char)(acc[k] / (f * f));
                }
            im.w = nw; im.h = nh;
        } else { im.w = w; im.h = h; im.rgba.assign(rgba, rgba + (size_t)w * h * 4); }
        std::free(rgba);
    }
}
/* click: litehtml routes the hit test and fires on_anchor_click into g_ct->links. For link_at we do a down+up and read
   the last collected href (then clear it), which is how a click resolves an anchor in litehtml. */
int ppweb_click(int x, int y, char *out, int cap) {
    if (!g_doc) { if (out && cap) out[0] = 0; return 0; }
    g_ct->links.clear();
    auto nop = [](const litehtml::position &){};
    g_doc->on_mouse_over(x, y, x, y, nop);   // Fase 4: the element under the point (inputs take the focus)
    if (auto over = g_doc->get_over_element()) g_ct->last_el = std::const_pointer_cast<litehtml::element>(over);

    for (auto e = g_ct->last_el; e; e = e->parent()) {   // Fase 8
        const char *tg = e->get_tagName();
        if (!tg) continue;
        if (!strcasecmp(tg, "video") || !strcasecmp(tg, "audio") || !strcasecmp(tg, "iframe") || !strcasecmp(tg, "embed")) {
            const std::string u = media_url(e);
            if (u.empty()) break;
            const bool frame = (!strcasecmp(tg, "iframe") || !strcasecmp(tg, "embed")) && u.rfind("ppweb-youtube:", 0) != 0;
            if (frame) { if (out && cap) std::snprintf(out, cap, "%s", u.c_str()); return 1; }   // the frame's page, as a link
            g_ct->media_request = u;
            if (out && cap) out[0] = 0;
            return 0;
        }
    }
    g_doc->on_lbutton_down(x, y, x, y, nop);
    g_doc->on_lbutton_up(x, y, x, y, nop);
    if (!g_ct->links.empty()) { if (out && cap) std::snprintf(out, cap, "%s", g_ct->links.back().c_str()); return 1; }
    if (out && cap) out[0] = 0;
    return 0;
}
int ppweb_link_at(int x, int y, char *out, int cap) { return ppweb_click(x, y, out, cap); }
}

namespace ppweb { std::shared_ptr<litehtml::document> &dom_document() { return g_doc; } }

// ---------------- Fase 4: fetch hook, re-layout after scripts, forms ----------------
extern "C" {
void ppweb_set_fetch(ppweb_fetch_fn fn) { g_fetch = fn; }
// the DOM changed (a timer / fetch callback): lay out again at the same width and paint the scrolled window
int ppweb_take_dirty(void) { const int d = g_dom_dirty; g_dom_dirty = 0; return d; }
void ppweb_relayout(unsigned char *rgba, int w, int h, int scroll) {
    if (!g_ct || !g_doc) return;
    g_ct->canvas.px = rgba; g_ct->canvas.w = w; g_ct->canvas.h = h;
    g_doc->restyle_and_rebuild();   // Fase 5: the DOM changed (timers, handlers): restyle + rebuild the render tree
    g_doc->render(w);
    g_last_w = w;
    litehtml::position clip(0, 0, w, h);
    g_doc->draw((litehtml::uint_ptr)0, 0, -scroll, &clip);
    paint_form_values(scroll);
    paint_media(scroll);
    g_c_scroll = scroll; g_c_valid = true;   // Fase 7
}
// the focused element after a click: 1 if it is a text field (tag input/textarea), its current value in *value
int ppweb_focus(char *value, int cap) {
    if (value && cap) value[0] = 0;
    if (!g_ct || !g_ct->last_el) return 0;
    litehtml::element::ptr el = g_ct->last_el;
    const char *tag = el->get_tagName();
    if (!tag) return 0;
    std::string t = tag;
    for (char &c : t) c = (char)std::tolower((unsigned char)c);
    if (t != "input" && t != "textarea") return 0;
    const char *ty = el->get_attr("type");
    if (ty) { std::string y = ty; for (char &c : y) c = (char)std::tolower((unsigned char)c); if (y == "submit" || y == "button" || y == "checkbox" || y == "radio" || y == "hidden" || y == "image") return 0; }
    const char *v = el->get_attr("value");
    if (v && value && cap) std::snprintf(value, cap, "%s", v);
    return 1;
}
// type into the focused field; with submit, build the form's GET url (action?name=value&...) into nav (returns 1)
static std::string url_enc(const std::string &in) {
    static const char hx[] = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else if (c == ' ') o += '+';
        else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; }
    }
    return o;
}
int ppweb_fill(const char *text, int submit, char *nav, int cap, char *post_body, int pcap) {   // 1 GET, 2 POST (body in post_body)
    if (nav && cap) nav[0] = 0;
    if (post_body && pcap) post_body[0] = 0;
    if (!g_ct || !g_ct->last_el || !g_doc) return 0;
    litehtml::element::ptr el = g_ct->last_el;
    el->set_attr("value", text ? text : "");
    // Fase 6: the page hears it - input + change on the field
    if (ppweb_dom_event(el.get(), "input", nullptr) & 2) g_dom_dirty = 1;
    if (ppweb_dom_event(el.get(), "change", nullptr) & 2) g_dom_dirty = 1;
    if (!submit) return 0;
    litehtml::element::ptr form;   // the enclosing <form>
    for (auto e = el->parent(); e; e = e->parent()) { const char *tg = e->get_tagName(); if (tg && !strcasecmp(tg, "form")) { form = e; break; } }
    if (form) {   // Fase 6: 'submit' first - a page that handles it itself (preventDefault) stays put
        const int r = ppweb_dom_event(form.get(), "submit", nullptr);
        if (r & 2) g_dom_dirty = 1;
        if (r & 1) return 0;
    }
    std::string action = form && form->get_attr("action") ? form->get_attr("action") : std::string();
    std::string method = form && form->get_attr("method") ? form->get_attr("method") : std::string("get");
    std::string q;
    litehtml::elements_list ins;
    for (const char *t : {"input", "textarea", "select"}) { auto l = (form ? form : g_doc->root())->select_all(t); ins.insert(ins.end(), l.begin(), l.end()); }
    for (auto &i : ins) {
        const char *nm = i->get_attr("name");
        if (!nm || !nm[0]) continue;
        const char *ty = i->get_attr("type");
        if (ty && (!strcasecmp(ty, "submit") || !strcasecmp(ty, "button") || !strcasecmp(ty, "image"))) continue;
        if (ty && (!strcasecmp(ty, "checkbox") || !strcasecmp(ty, "radio")) && !i->get_attr("checked")) continue;
        const char *v = i->get_attr("value");
        q += (q.empty() ? "" : "&") + url_enc(nm) + "=" + url_enc(v ? v : "");
    }
    std::string base = action.empty() ? g_ct->base_url : g_ct->resolve(action, g_ct->base_url);
    if (!strcasecmp(method.c_str(), "post")) {   // Fase 5: a real POST, the fields as the urlencoded body
        if (nav && cap) std::snprintf(nav, cap, "%s", base.c_str());
        if (post_body && pcap) std::snprintf(post_body, pcap, "%s", q.c_str());
        return 2;
    }
    { std::size_t qm = base.find('?'); if (qm != std::string::npos && action.empty()) base.resize(qm); base += "?" + q; }
    if (nav && cap) std::snprintf(nav, cap, "%s", base.c_str());
    return 1;
}
}

// Fase 6: a key from the pad / keyboard -> keydown + keyup on the focused element (or the document); 1 if the DOM changed
extern "C" int ppweb_key(const char *key) {
    void *el = g_ct && g_ct->last_el ? (void *)g_ct->last_el.get() : nullptr;
    int r = ppweb_dom_event(el, "keydown", key);
    r |= ppweb_dom_event(el, "keyup", key);
    return (r & 2) ? 1 : 0;
}

// Fase 8: the media a click / play() asked for (the bridge hands it to PS Play's player)
extern "C" int ppweb_take_media(char *url, int cap) {
    if (!g_ct || g_ct->media_request.empty()) return 0;
    std::snprintf(url, cap, "%s", g_ct->media_request.c_str());
    g_ct->media_request.clear();
    return 1;
}
extern "C" void ppweb_media_play(void *element) {   // HTMLMediaElement.play() from a script
    if (!g_ct || !g_doc || !element) return;
    std::vector<litehtml::element::ptr> st{g_doc->root()};
    while (!st.empty()) { auto e = st.back(); st.pop_back(); if (!e) continue; if (e.get() == element) { const std::string u = media_url(e); if (!u.empty()) g_ct->media_request = u; return; } for (auto &c : e->children()) st.push_back(c); }
}

// b48: the link under a point WITHOUT a click (hover / the pointer's label): litehtml's hover test, then the nearest
// ancestor with an href; no page handler runs
extern "C" int ppweb_hover(int x, int y, char *out, int cap) {
    if (out && cap) out[0] = 0;
    if (!g_ct || !g_doc) return 0;
    auto nop = [](const litehtml::position &) {};
    g_doc->on_mouse_over(x, y, x, y, nop);
    for (auto e = std::const_pointer_cast<litehtml::element>(g_doc->get_over_element()); e; e = e->parent()) {
        const char *h = e->get_attr("href");
        if (h && h[0]) { if (out && cap) std::snprintf(out, cap, "%s", h); return 1; }
    }
    return 0;
}

static const char *ci_find(const char *hay, const char *needle) {   // b49
    if (!*needle) return hay;
    for (; *hay; hay++) { const char *h = hay, *n = needle; while (*h && *n && (*h | 32) == (*n | 32)) { h++; n++; } if (!*n) return hay; }
    return nullptr;
}

// b51 (ppweb v2): the element under a point -> the data-ppid the JS runtime gave it (0 = none)
extern "C" int ppweb_hit(int x, int y) {
    if (!g_ct || !g_doc) return 0;
    auto nop = [](const litehtml::position &) {};
    g_doc->on_mouse_over(x, y, x, y, nop);
    for (auto e = std::const_pointer_cast<litehtml::element>(g_doc->get_over_element()); e; e = e->parent()) {
        const char *id = e->get_attr("data-ppid");
        if (id && id[0]) return std::atoi(id);
    }
    return 0;
}

// b51 (ppweb v2, geometry): where litehtml put every element of the page, for the JS runtime -
// "id:x,y,w,h;" per element that has a data-ppid (malloc'd), page coordinates (not scrolled)
extern "C" char *ppweb_geometry(void) {
    if (!g_doc || !g_doc->root()) return nullptr;
    std::string out;
    out.reserve(1 << 16);
    std::vector<litehtml::element::ptr> st{g_doc->root()};
    char b[96];
    while (!st.empty()) {
        litehtml::element::ptr e = st.back();
        st.pop_back();
        if (!e) continue;
        if (const char *id = e->get_attr("data-ppid")) {
            const litehtml::position p = e->get_placement();
            std::snprintf(b, sizeof b, "%s:%d,%d,%d,%d;", id, (int)p.x, (int)p.y, (int)p.width, (int)p.height);
            out += b;
        }
        for (auto &c : e->children()) if (c && !c->is_text()) st.push_back(c);
    }
    char *r = static_cast<char *>(std::malloc(out.size() + 1));
    if (r) std::memcpy(r, out.c_str(), out.size() + 1);
    return r;
}

// b51: what the pad can move to - links, buttons, fields, anything clickable - with its place (page coordinates)
extern "C" int ppweb_focusables(int *xs, int *ys, int *ws, int *hs, int cap) {
    if (!g_doc || !g_doc->root()) return 0;
    int n = 0;
    std::vector<litehtml::element::ptr> st{g_doc->root()};
    while (!st.empty() && n < cap) {
        litehtml::element::ptr e = st.back();
        st.pop_back();
        if (!e) continue;
        const char *tag = e->get_tagName();
        bool f = false;
        if (tag) {
            if (!strcasecmp(tag, "a")) f = e->get_attr("href") != nullptr;
            else if (!strcasecmp(tag, "button") || !strcasecmp(tag, "select") || !strcasecmp(tag, "textarea") || !strcasecmp(tag, "summary")) f = true;
            else if (!strcasecmp(tag, "input")) { const char *t = e->get_attr("type"); f = !t || strcasecmp(t, "hidden"); }
            if (!f) {
                const char *r = e->get_attr("role");
                f = e->get_attr("onclick") || (e->get_attr("tabindex") && std::atoi(e->get_attr("tabindex")) >= 0) ||
                    (r && (!strcasecmp(r, "button") || !strcasecmp(r, "link") || !strcasecmp(r, "tab") || !strcasecmp(r, "menuitem") || !strcasecmp(r, "checkbox") || !strcasecmp(r, "option") || !strcasecmp(r, "switch")));
            }
        }
        if (f) {
            const litehtml::position p = e->get_placement();
            if ((int)p.width >= 4 && (int)p.height >= 4) { xs[n] = (int)p.x; ys[n] = (int)p.y; ws[n] = (int)p.width; hs[n] = (int)p.height; n++; }
            continue;   // what is inside a link is the link
        }
        for (auto &c : e->children()) if (c && !c->is_text()) st.push_back(c);
    }
    return n;
}

// b51: a canvas's pixels (from ppweb_canvas.cpp) become the picture its <canvas> box draws
extern "C" void ppweb_canvas_publish(int id, const unsigned char *rgba, int w, int h) {
    if (!g_ct) return;
    ppweb::Img &im = g_ct->images[std::string("ppweb-canvas:") + std::to_string(id)];
    im.w = w; im.h = h; im.ow = 0; im.oh = 0; im.tried = true;
    im.rgba.assign(rgba, rgba + (std::size_t)w * h * 4);
}
// b51: a loaded picture's pixels (canvas drawImage)
extern "C" int ppweb_image_rgba(const char *url, const unsigned char **rgba, int *w, int *h) {
    if (!g_ct || !url) return 0;
    auto it = g_ct->images.find(url);
    if (it == g_ct->images.end() || it->second.w <= 0) return 0;
    *rgba = it->second.rgba.data(); *w = it->second.w; *h = it->second.h;
    return 1;
}

// b51: opacity layers and box shadows, called by the litehtml patch while it draws (engine thread)
extern "C" void ppweb_alpha_push(float a) {
    if (!g_ct) return;
    g_ct->canvas.alphas.push_back(g_ct->canvas.alpha);
    g_ct->canvas.alpha = (int)(g_ct->canvas.alpha * std::max(0.0f, std::min(1.0f, a)));
}
extern "C" void ppweb_alpha_pop(void) {
    if (!g_ct || g_ct->canvas.alphas.empty()) return;
    g_ct->canvas.alpha = g_ct->canvas.alphas.back();
    g_ct->canvas.alphas.pop_back();
}
// "ox oy [blur [spread]] colour" -> a soft shadow: the blur as rings of falling alpha around the (offset, spread) box
extern "C" void ppweb_shadow(int x, int y, int w, int h, int radius, const char *spec) {
    if (!g_ct || !spec || w <= 0 || h <= 0) return;
    std::string sp = spec;
    if (sp.find("none") != std::string::npos) return;
    // the colour: rgb()/rgba()/#hex/name; the rest numbers
    litehtml::web_color col(0, 0, 0, 64);
    std::string nums;
    {
        std::size_t k = sp.find("rgb"); if (k == std::string::npos) k = sp.find('#');
        std::string cs;
        if (k != std::string::npos) { std::size_t e = sp[k] == '#' ? sp.find(' ', k) : sp.find(')', k) + 1; if (e == std::string::npos || e == 0) e = sp.size(); cs = sp.substr(k, e - k); nums = sp.substr(0, k) + " " + sp.substr(e); }
        else nums = sp;
        // rgb / rgba with spaces from the token repr: "rgba ( 0 , 0 , 0 , 0.2 )"
        std::string t; for (char ch : cs) if (!std::isspace((unsigned char)ch)) t += ch;
        if (t.rfind("rgb", 0) == 0) { double r = 0, g = 0, b = 0, a = 1; std::string in = t.substr(t.find('(') + 1); for (char &ch : in) if (ch == ',' || ch == '/' || ch == ')') ch = ' '; std::sscanf(in.c_str(), "%lf %lf %lf %lf", &r, &g, &b, &a); if (in.find('%') != std::string::npos) a = a; col = litehtml::web_color((unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)std::max(0.0, std::min(255.0, a <= 1 ? a * 255 : a))); }
        else if (!t.empty() && t[0] == '#') { std::string hx = t.substr(1); if (hx.size() == 3 || hx.size() == 4) { std::string f; for (char ch : hx) { f += ch; f += ch; } hx = f; } unsigned v = (unsigned)std::strtoul(hx.substr(0, 6).c_str(), nullptr, 16);
            col = litehtml::web_color((unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v, hx.size() >= 8 ? (unsigned char)std::strtoul(hx.substr(6, 2).c_str(), nullptr, 16) : 255); }
    }
    double v[4] = {0, 0, 0, 0}; int n = 0;
    { std::string t = nums; for (char &ch : t) if (ch == ',') ch = ' '; const char *p = t.c_str(); while (*p && n < 4) { char *e2 = nullptr; const double d = std::strtod(p, &e2); if (e2 == p) { p++; continue; } v[n++] = d; p = e2; } }
    if (n < 2) return;
    const int ox = (int)v[0], oy = (int)v[1], blur = std::max(0, (int)v[2]), spread = (int)v[3];
    if (col.alpha == 0) return;
    const int bx = x + ox - spread, by = y + oy - spread, bw = w + 2 * spread, bh = h + 2 * spread;
    const int steps = std::min(12, std::max(1, blur / 2));
    litehtml::border_radiuses br; br.top_left_x = br.top_left_y = br.top_right_x = br.top_right_y = br.bottom_left_x = br.bottom_left_y = br.bottom_right_x = br.bottom_right_y = radius + spread;
    // outer rings first, lighter; the core at the shadow's alpha
    for (int i = steps; i >= 0; i--) {
        const int g = blur ? blur * i / steps : 0;
        litehtml::background_layer L;
        L.border_box = litehtml::position(bx - g / 2, by - g / 2, bw + g, bh + g);
        L.clip_box = L.border_box;
        litehtml::border_radiuses r2 = br; r2.top_left_x = r2.top_left_y = r2.top_right_x = r2.top_right_y = r2.bottom_left_x = r2.bottom_left_y = r2.bottom_right_x = r2.bottom_right_y = radius + spread + g / 2;
        L.border_radius = r2;
        litehtml::web_color c2 = col;
        c2.alpha = (unsigned char)(col.alpha / (steps + 1));
        g_ct->canvas.fill_layer(L, [&](float, float) { return c2; });
    }
}

// ---- b51: iframes - the frames of the page ("ppid\tsrc\tw\th\n" per frame, malloc'd); the bridge fetches each and
// renders it with ppweb_render_frame (a second litehtml document, no scripts) into the picture "ppweb-frame:<ppid>"
extern "C" char *ppweb_frames(void) {
    if (!g_doc || !g_doc->root()) return nullptr;
    std::string out;
    for (auto &e : g_doc->root()->select_all("iframe")) {
        const char *id = e->get_attr("data-ppid");
        const std::string u = media_url(e);
        if (!id || u.empty() || u.rfind("ppweb-", 0) == 0 || u.rfind("about:", 0) == 0 || u.rfind("javascript:", 0) == 0) continue;
        const litehtml::position p = e->get_placement();
        if ((int)p.width < 40 || (int)p.height < 30) continue;   // tracking pixels
        out += std::string(id) + "\t" + u + "\t" + std::to_string((int)p.width) + "\t" + std::to_string((int)p.height) + "\n";
        if (out.size() > 60000) break;
    }
    char *r = static_cast<char *>(std::malloc(out.size() + 1));
    if (r) std::memcpy(r, out.c_str(), out.size() + 1);
    return r;
}
// b51: the frames' documents are kept (by the <iframe>'s ppid) - a click in a frame is hit-tested in its own document
static std::map<int, std::shared_ptr<litehtml::document>> g_frame_docs;
extern "C" void ppweb_frames_forget(void) { g_frame_docs.clear(); }
extern "C" void ppweb_render_frame(int ppid, const char *html, const char *base_url, int w, int h) {
    if (!g_ct || !html || w <= 0 || h <= 0 || w > 2048 || h > 4096) return;
    // the page's document and canvas are kept aside; the frame draws into its own pixels
    auto saved_doc = g_doc;
    auto saved_canvas = g_ct->canvas;
    const std::string saved_base = g_ct->base_url;
    const bool saved_valid = g_c_valid;
    std::vector<unsigned char> px((std::size_t)w * h * 4, 0);
    for (std::size_t i = 0; i < px.size(); i += 4) { px[i] = 255; px[i + 1] = 255; px[i + 2] = 255; px[i + 3] = 255; }   // a frame's default background is white
    g_ct->canvas.px = px.data(); g_ct->canvas.w = w; g_ct->canvas.h = h; g_ct->canvas.cy0 = 0; g_ct->canvas.cy1 = 1 << 30;
    g_ct->canvas.clips.clear(); g_ct->canvas.clip_recalc(); g_ct->canvas.alpha = 256; g_ct->canvas.alphas.clear();
    g_ct->base_url = base_url ? base_url : "";
    const int sv_w = g_ct->viewport_w, sv_h = g_ct->viewport_h;
    g_ct->viewport_w = w; g_ct->viewport_h = h;
    {
        std::string prepared = prepare_html(html);
        static const std::string frame_css = std::string(litehtml::master_css) + kFormCss;
        auto doc = litehtml::document::createFromString(prepared, g_ct, frame_css.c_str());
        if (doc) {
            doc->render(w);
            litehtml::position clip(0, 0, w, h);
            doc->draw(0, 0, 0, &clip);
            g_frame_docs[ppid] = doc;   // b51: kept for the frame's hit tests
        }
    }
    g_ct->viewport_w = sv_w; g_ct->viewport_h = sv_h;
    g_ct->base_url = saved_base;
    g_ct->canvas = saved_canvas;
    g_doc = saved_doc;
    g_c_valid = saved_valid;
    ppweb::Img &im = g_ct->images[std::string("ppweb-frame:") + std::to_string(ppid)];
    im.w = w; im.h = h; im.ow = 0; im.oh = 0; im.tried = true;
    im.rgba.swap(px);
}

// b51: transform layers - an element (and its subtree) with rotate / scale is drawn into its own transparent pixels,
// then composited turned / scaled around its centre (the litehtml patch calls push before it, pop after)
struct SavedCanvas { ppweb::Canvas c; std::vector<unsigned char> buf; int x, y, w, h; };
static std::vector<SavedCanvas> g_layers;
extern "C" int ppweb_layer_push(int x, int y, int w, int h) {
    if (!g_ct || w <= 0 || h <= 0 || w > 2048 || h > 2048 || g_layers.size() > 8) return 0;
    SavedCanvas sv;
    sv.c = g_ct->canvas; sv.x = x; sv.y = y; sv.w = w; sv.h = h;
    g_layers.push_back(std::move(sv));
    SavedCanvas &L = g_layers.back();
    L.buf.assign((std::size_t)w * h * 4, 0);
    ppweb::Canvas &c = g_ct->canvas;
    c.px = L.buf.data(); c.w = w; c.h = h; c.ox = x; c.oy = y; c.layer = true;
    c.cy0 = -(1 << 30); c.cy1 = 1 << 30;
    c.clips.clear(); c.clip_recalc();
    return 1;
}
// b51: CSS filter functions on RGBA pixels ("grayscale(1) brightness(.8) blur(4px)...")
static void apply_filters(std::vector<unsigned char> &px, int w, int h, const std::string &spec) {
    std::string t; for (char ch : spec) t += (char)std::tolower((unsigned char)ch);
    std::size_t p = 0;
    while ((p = t.find('(', p)) != std::string::npos) {
        std::size_t n0 = p; while (n0 > 0 && (std::isalpha((unsigned char)t[n0 - 1]) || t[n0 - 1] == '-')) n0--;
        const std::string fn = t.substr(n0, p - n0);
        const std::size_t e = t.find(')', p); if (e == std::string::npos) break;
        std::string a = t.substr(p + 1, e - p - 1);
        double v = std::atof(a.c_str()); if (a.find('%') != std::string::npos) v /= 100.0;
        if (a.find_first_of("0123456789.") == std::string::npos) v = fn == "blur" || fn == "hue-rotate" ? 0 : 1;
        if (fn == "blur") {   // a box blur, three passes ~ gaussian
            int r = std::max(1, (int)(v / 2)); if (a.find("px") == std::string::npos && a.find("em") != std::string::npos) r = (int)(v * 8);
            r = std::min(r, 24);
            std::vector<unsigned char> tmp(px.size());
            for (int pass = 0; pass < 3; pass++) {
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int s4[4] = {0, 0, 0, 0}, n = 0; for (int k = -r; k <= r; k++) { const int xx = std::min(w - 1, std::max(0, x + k)); const unsigned char *q = &px[((std::size_t)y * w + xx) * 4]; for (int c = 0; c < 4; c++) s4[c] += q[c]; n++; } unsigned char *o = &tmp[((std::size_t)y * w + x) * 4]; for (int c = 0; c < 4; c++) o[c] = (unsigned char)(s4[c] / n); }
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int s4[4] = {0, 0, 0, 0}, n = 0; for (int k = -r; k <= r; k++) { const int yy = std::min(h - 1, std::max(0, y + k)); const unsigned char *q = &tmp[((std::size_t)yy * w + x) * 4]; for (int c = 0; c < 4; c++) s4[c] += q[c]; n++; } unsigned char *o = &px[((std::size_t)y * w + x) * 4]; for (int c = 0; c < 4; c++) o[c] = (unsigned char)(s4[c] / n); }
            }
        } else {
            for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
                double r = px[i], g = px[i + 1], b = px[i + 2], al = px[i + 3];
                if (fn == "grayscale") { const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b; r += (l - r) * v; g += (l - g) * v; b += (l - b) * v; }
                else if (fn == "brightness") { r *= v; g *= v; b *= v; }
                else if (fn == "contrast") { r = (r - 128) * v + 128; g = (g - 128) * v + 128; b = (b - 128) * v + 128; }
                else if (fn == "invert") { r += (255 - 2 * r) * v; g += (255 - 2 * g) * v; b += (255 - 2 * b) * v; }
                else if (fn == "sepia") { const double nr = 0.393 * r + 0.769 * g + 0.189 * b, ng = 0.349 * r + 0.686 * g + 0.168 * b, nb = 0.272 * r + 0.534 * g + 0.131 * b; r += (nr - r) * v; g += (ng - g) * v; b += (nb - b) * v; }
                else if (fn == "saturate") { const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b; r = l + (r - l) * v; g = l + (g - l) * v; b = l + (b - l) * v; }
                else if (fn == "opacity") al *= v;
                else if (fn == "hue-rotate") {
                    double deg = std::atof(a.c_str()); if (a.find("turn") != std::string::npos) deg *= 360; else if (a.find("rad") != std::string::npos) deg *= 57.29578;
                    const double c = std::cos(deg * 3.14159265 / 180), sn = std::sin(deg * 3.14159265 / 180);
                    const double nr = r * (0.213 + c * 0.787 - sn * 0.213) + g * (0.715 - c * 0.715 - sn * 0.715) + b * (0.072 - c * 0.072 + sn * 0.928);
                    const double ng = r * (0.213 - c * 0.213 + sn * 0.143) + g * (0.715 + c * 0.285 + sn * 0.140) + b * (0.072 - c * 0.072 - sn * 0.283);
                    const double nb = r * (0.213 - c * 0.213 - sn * 0.787) + g * (0.715 - c * 0.715 + sn * 0.715) + b * (0.072 + c * 0.928 + sn * 0.072);
                    r = nr; g = ng; b = nb;
                }
                px[i] = (unsigned char)std::max(0.0, std::min(255.0, r)); px[i + 1] = (unsigned char)std::max(0.0, std::min(255.0, g));
                px[i + 2] = (unsigned char)std::max(0.0, std::min(255.0, b)); px[i + 3] = (unsigned char)std::max(0.0, std::min(255.0, al));
            }
        }
        p = e;
    }
}
// b51: is the layer pixel (x, y) inside the clip-path shape (circle / ellipse / inset / polygon; % or px of the box)?
struct ClipShape { int kind = 0; double cx, cy, rx, ry, t, r, b, l; std::vector<std::pair<double, double>> pts; };
static double clip_len(const std::string &v, double size) { const double n = std::atof(v.c_str()); return v.find('%') != std::string::npos ? n * size / 100.0 : n; }
static ClipShape parse_clip(const std::string &spec, int w, int h) {
    ClipShape c;
    std::string t; for (char ch : spec) t += (char)std::tolower((unsigned char)ch);
    auto inner = [&](const char *fn) -> std::string { const std::size_t f = t.find(fn); if (f == std::string::npos) return std::string(); const std::size_t a = t.find('(', f) + 1, e = t.rfind(')'); return e == std::string::npos || e < a ? std::string() : t.substr(a, e - a); };
    auto words = [](const std::string &s2) { std::vector<std::string> r; std::string cur; for (char ch : s2) { if (std::isspace((unsigned char)ch) || ch == ',') { if (!cur.empty()) r.push_back(cur); cur.clear(); } else cur += ch; } if (!cur.empty()) r.push_back(cur); return r; };
    if (t.find("circle(") != std::string::npos || t.find("ellipse(") != std::string::npos) {
        const bool circ = t.find("circle(") != std::string::npos;
        std::string in = inner(circ ? "circle(" : "ellipse(");
        const std::size_t at = in.find("at");
        std::vector<std::string> rad = words(at == std::string::npos ? in : in.substr(0, at)), ctr = at == std::string::npos ? std::vector<std::string>() : words(in.substr(at + 2));
        c.kind = 1;
        const double diag = std::sqrt((double)w * w + (double)h * h) / std::sqrt(2.0);
        c.rx = rad.empty() || rad[0] == "closest-side" ? std::min(w, h) / 2.0 : circ ? clip_len(rad[0], diag) : clip_len(rad[0], w);
        c.ry = circ ? c.rx : (rad.size() > 1 ? clip_len(rad[1], h) : c.rx);
        c.cx = ctr.size() > 0 ? (ctr[0] == "center" ? w / 2.0 : ctr[0] == "left" ? 0 : ctr[0] == "right" ? w : clip_len(ctr[0], w)) : w / 2.0;
        c.cy = ctr.size() > 1 ? (ctr[1] == "center" ? h / 2.0 : ctr[1] == "top" ? 0 : ctr[1] == "bottom" ? h : clip_len(ctr[1], h)) : h / 2.0;
    } else if (t.find("inset(") != std::string::npos) {
        std::vector<std::string> v = words(inner("inset("));
        std::vector<std::string> d;
        for (auto &x : v) { if (x == "round") break; d.push_back(x); }
        c.kind = 2;
        const std::string T = d.size() > 0 ? d[0] : "0", R = d.size() > 1 ? d[1] : T, B = d.size() > 2 ? d[2] : T, L2 = d.size() > 3 ? d[3] : R;
        c.t = clip_len(T, h); c.r = clip_len(R, w); c.b = clip_len(B, h); c.l = clip_len(L2, w);
    } else if (t.find("polygon(") != std::string::npos) {
        std::string in = inner("polygon(");
        std::size_t i = 0;
        while (i < in.size()) { std::size_t cm = in.find(',', i); std::vector<std::string> xy = words(in.substr(i, cm == std::string::npos ? std::string::npos : cm - i));
            if (xy.size() >= 2 && xy[0] != "nonzero" && xy[0] != "evenodd") c.pts.push_back({clip_len(xy[0], w), clip_len(xy[1], h)});
            if (cm == std::string::npos) break; i = cm + 1; }
        if (c.pts.size() >= 3) c.kind = 3;
    }
    return c;
}
static bool in_clip(const ClipShape &c, double x, double y) {
    switch (c.kind) {
    case 1: { const double dx = (x - c.cx) / std::max(0.001, c.rx), dy = (y - c.cy) / std::max(0.001, c.ry); return dx * dx + dy * dy <= 1; }
    case 2: return false;   // handled by its rectangle
    case 3: { bool in = false; for (std::size_t i = 0, j = c.pts.size() - 1; i < c.pts.size(); j = i++) { const auto &a = c.pts[i], &b = c.pts[j];
              if (((a.second > y) != (b.second > y)) && (x < (b.first - a.first) * (y - a.second) / (b.second - a.second + 1e-12) + a.first)) in = !in; } return in; }
    default: return true;
    }
}
static std::string g_layer_filter, g_layer_clip;   // set by ppweb_layer_effects for the next pop
extern "C" void ppweb_layer_effects(const char *filter, const char *clip) { g_layer_filter = filter ? filter : ""; g_layer_clip = clip ? clip : ""; }
// b51: backdrop-filter - what is already painted under the box gets the filter (a frosted bar / dialog)
extern "C" void ppweb_backdrop(int x, int y, int w, int h, const char *spec) {
    if (!g_ct || !spec || w <= 0 || h <= 0 || w > 2048 || h > 2048) return;
    ppweb::Canvas &c = g_ct->canvas;
    const int x0 = std::max(x, c.ox), y0 = std::max(std::max(y, c.oy), c.cy0), x1 = std::min(x + w, c.ox + c.w), y1 = std::min(std::min(y + h, c.oy + c.h), c.cy1);
    if (x1 <= x0 || y1 <= y0) return;
    const int bw = x1 - x0, bh = y1 - y0;
    std::vector<unsigned char> px((std::size_t)bw * bh * 4);
    for (int yy = 0; yy < bh; yy++) std::memcpy(&px[(std::size_t)yy * bw * 4], c.px + ((std::size_t)(y0 - c.oy + yy) * c.w + (x0 - c.ox)) * 4, (std::size_t)bw * 4);
    apply_filters(px, bw, bh, spec);
    for (int yy = 0; yy < bh; yy++) std::memcpy(c.px + ((std::size_t)(y0 - c.oy + yy) * c.w + (x0 - c.ox)) * 4, &px[(std::size_t)yy * bw * 4], (std::size_t)bw * 4);
}
extern "C" void ppweb_layer_pop(float deg, float sx, float sy) {
    if (!g_ct || g_layers.empty()) return;
    SavedCanvas L = std::move(g_layers.back());
    g_layers.pop_back();
    g_ct->canvas = L.c;   // the page (or the layer below) again
    const std::string flt = g_layer_filter, clp = g_layer_clip;
    g_layer_filter.clear(); g_layer_clip.clear();
    if (!flt.empty() && flt.find("none") == std::string::npos) apply_filters(L.buf, L.w, L.h, flt);
    ClipShape cs; if (!clp.empty() && clp.find("none") == std::string::npos) cs = parse_clip(clp, L.w, L.h);
    if (sx <= 0.001f) sx = 1; if (sy <= 0.001f) sy = 1;
    const double a = deg * 3.14159265358979 / 180.0, ca = std::cos(a), sa = std::sin(a);
    const double cx = L.x + L.w / 2.0, cy = L.y + L.h / 2.0;
    // the transformed box's bounds
    double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
    for (int k = 0; k < 4; k++) {
        const double u = ((k & 1) ? L.w : 0) - L.w / 2.0, v = ((k & 2) ? L.h : 0) - L.h / 2.0;
        const double X = cx + u * sx * ca - v * sy * sa, Y = cy + u * sx * sa + v * sy * ca;
        minx = std::min(minx, X); maxx = std::max(maxx, X); miny = std::min(miny, Y); maxy = std::max(maxy, Y);
    }
    for (int y = (int)std::floor(miny); y <= (int)std::ceil(maxy); y++)
        for (int x = (int)std::floor(minx); x <= (int)std::ceil(maxx); x++) {
            const double rx = x + 0.5 - cx, ry = y + 0.5 - cy;
            const double u = (rx * ca + ry * sa) / sx + L.w / 2.0, v = (-rx * sa + ry * ca) / sy + L.h / 2.0;
            if (u < 0 || v < 0 || u >= L.w || v >= L.h) continue;
            if (cs.kind == 2 && (u < cs.l || v < cs.t || u >= L.w - cs.r || v >= L.h - cs.b)) continue;
            if (cs.kind && cs.kind != 2 && !in_clip(cs, u, v)) continue;
            const unsigned char *q = &L.buf[((std::size_t)(int)v * L.w + (int)u) * 4];
            if (q[3]) g_ct->canvas.blend(x, y, litehtml::web_color(q[0], q[1], q[2]), q[3]);
        }
}

// b51: a <video>'s newest frame (ppweb_media.cpp, through the engine thread's ppmedia_pump)
extern "C" void ppweb_video_publish(int id, const unsigned char *rgba, int w, int h) {
    if (!g_ct || !rgba || w <= 0 || h <= 0) return;
    ppweb::Img &im = g_ct->images[std::string("ppweb-video:") + std::to_string(id)];
    im.w = w; im.h = h; im.ow = 0; im.oh = 0; im.tried = true;
    im.rgba.assign(rgba, rgba + (std::size_t)w * h * 4);
}
// b51: the next ppweb_paint_scrolled repaints the whole frame (a video frame changed, nothing moved)
extern "C" void ppweb_invalidate(void) { g_c_valid = false; }

// b51: interactive iframes - where the <iframe> with this ppid is on the page (page coordinates; 0 = not there)
extern "C" int ppweb_frame_box(int ppid, int *x, int *y, int *w, int *h) {
    if (!g_doc || !g_doc->root()) return 0;
    const std::string want = std::to_string(ppid);
    for (auto &e : g_doc->root()->select_all("iframe")) {
        const char *id = e->get_attr("data-ppid");
        if (!id || want != id) continue;
        const litehtml::position p = e->get_placement();
        *x = (int)p.x; *y = (int)p.y; *w = (int)p.width; *h = (int)p.height;
        return 1;
    }
    return 0;
}
// the element of the frame's document under (x, y) in the frame -> its data-ppid (0 = none)
extern "C" int ppweb_frame_hit(int ppid, int x, int y) {
    auto it = g_frame_docs.find(ppid);
    if (it == g_frame_docs.end() || !it->second) return 0;
    auto nop = [](const litehtml::position &) {};
    it->second->on_mouse_over(x, y, x, y, nop);
    for (auto e = std::const_pointer_cast<litehtml::element>(it->second->get_over_element()); e; e = e->parent()) {
        const char *id = e->get_attr("data-ppid");
        if (id && id[0]) return std::atoi(id);
    }
    return 0;
}
