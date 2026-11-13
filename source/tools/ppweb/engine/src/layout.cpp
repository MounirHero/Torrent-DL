// ppengine - box tree, block layout with margin collapsing, inline layout with line boxes.
#include "layout.hpp"
#include <cmath>
#include <cwctype>
#include <clocale>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <functional>
#include <set>
#include <unordered_map>

namespace ppe { namespace layout {
using namespace css;

namespace {
struct Ids {
    int display, position, flt, width, height, minw, minh, maxw, maxh, mt, mr, mb, ml, pt, pr, pb, pl, btw, brw, bbw, blw,
        boxsizing, fontfam, fontsize, fontweight, fontstyle, lineheight, textalign, wscollapse, wrapmode, valign, direction,
        top, left, right, bottom, overflowx, overflowy, textindent, letterspacing, wordspacing;
    Ids() {
        display = prop_id("display"); position = prop_id("position"); flt = prop_id("float"); width = prop_id("width"); height = prop_id("height");
        minw = prop_id("min-width"); minh = prop_id("min-height"); maxw = prop_id("max-width"); maxh = prop_id("max-height");
        mt = prop_id("margin-top"); mr = prop_id("margin-right"); mb = prop_id("margin-bottom"); ml = prop_id("margin-left");
        pt = prop_id("padding-top"); pr = prop_id("padding-right"); pb = prop_id("padding-bottom"); pl = prop_id("padding-left");
        btw = prop_id("border-top-width"); brw = prop_id("border-right-width"); bbw = prop_id("border-bottom-width"); blw = prop_id("border-left-width");
        boxsizing = prop_id("box-sizing"); fontfam = prop_id("font-family"); fontsize = prop_id("font-size"); fontweight = prop_id("font-weight");
        fontstyle = prop_id("font-style"); lineheight = prop_id("line-height"); textalign = prop_id("text-align");
        wscollapse = prop_id("white-space-collapse"); wrapmode = prop_id("text-wrap-mode"); valign = prop_id("vertical-align");
        direction = prop_id("direction"); top = prop_id("top"); left = prop_id("left"); right = prop_id("right"); bottom = prop_id("bottom");
        overflowx = prop_id("overflow-x"); overflowy = prop_id("overflow-y"); textindent = prop_id("text-indent");
        letterspacing = prop_id("letter-spacing"); wordspacing = prop_id("word-spacing");
    }
};
const Ids &I() { static Ids i; return i; }
const double kNaN = std::numeric_limits<double>::quiet_NaN();
bool defined(double v) { return !std::isnan(v); }
const CValue &V(const Box *b, int id) { return b->style->v[static_cast<size_t>(id)]; }
std::string kw(const Box *b, int id) { const CValue &v = V(b, id); return v.type == CValue::Keyword ? v.kw : std::string(); }
// a <length-percentage> against a basis; NaN for auto / keywords / an unresolvable percentage
double len(const Box *b, int id, double basis) {
    const CValue &v = V(b, id);
    if (v.type != CValue::Length) return kNaN;
    if ((v.len.has_pct || v.len.tree) && !defined(basis)) return kNaN;
    return v.len.resolve(defined(basis) ? basis : 0);
}
double len0(const Box *b, int id, double basis) { const double x = len(b, id, basis); return defined(x) ? x : 0; }
FontPtr font_of(const Box *b) {
    const CValue &fam = V(b, I().fontfam);
    const std::string st = V(b, I().fontstyle).raw;
    const bool italic = st.find("italic") != std::string::npos || st.find("oblique") != std::string::npos;
    return FontManager::get().font(fam.type == CValue::Raw ? fam.raw : std::string("serif"), V(b, I().fontweight).num, italic, V(b, I().fontsize).len.px);
}
// the used line-height (px)
double line_height(const Box *b, const FontMetrics &m) {
    const CValue &v = V(b, I().lineheight);
    if (v.type == CValue::Number) return v.num * V(b, I().fontsize).len.px;
    if (v.type == CValue::Length) return v.len.px;
    return m.ascent + m.descent + m.line_gap;
}
// text-transform (CSS Text 3): applied to the text before it is measured, laid out and painted
std::string text_transform(const Box *owner, const std::string &in) {
    static const int TT = prop_id("text-transform");
    const CValue &v = owner->style->v[static_cast<size_t>(TT)];
    if (v.type != CValue::Keyword || v.kw == "none") return in;
    static bool loc = (setlocale(LC_CTYPE, "C.UTF-8") != nullptr) || (setlocale(LC_CTYPE, "en_US.UTF-8") != nullptr);
    (void)loc;
    std::u32string u = decode_utf8(in), o;
    bool word_start = true;
    for (char32_t c : u) {
        const bool letter = std::iswalpha(static_cast<wint_t>(c)) != 0;
        char32_t r = c;
        if (v.kw == "uppercase") r = static_cast<char32_t>(std::towupper(static_cast<wint_t>(c)));
        else if (v.kw == "lowercase") r = static_cast<char32_t>(std::towlower(static_cast<wint_t>(c)));
        else if (v.kw == "capitalize" && word_start && letter) r = static_cast<char32_t>(std::towupper(static_cast<wint_t>(c)));
        if (letter || std::iswdigit(static_cast<wint_t>(c))) word_start = false; else if (c == ' ' || c == '\t' || c == '\n' || c == '-') word_start = true;
        o += r;
    }
    return encode_utf8(o);
}
bool is_block_level(const Box *b) { return b->kind == Box::Block || b->kind == Box::AnonBlock; }
bool is_inline_level(const Box *b) { return !is_block_level(b); }

// ---------------------------------------------------------------- box tree
struct Builder {
    LayoutTree &t;
    const StyleContext *sc = nullptr;
    // ::before / ::after (CSS Pseudo 4, CSS Content 3): the generated box and its text
    void pseudo(const Element *e, const ComputedStyle *s, Box *b, const char *which) {
        if (!sc) return;
        auto ps = std::make_unique<ComputedStyle>();
        if (!compute_pseudo_style(e, which, *s, *sc, *ps)) return;
        std::string text;
        {
            const std::u32string src = decode_utf8(ps->v[static_cast<size_t>(prop_id("content"))].raw);
            Parser p(tokenize(src));
            for (const auto &cv : p.parse_component_value_list()) {
                if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Delim && cv.token.delim == '/') break;   // the alt text follows
                if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::String) text += cv.token.value;
                else if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Ident) {
                    std::string id = cv.token.value; for (auto &ch : id) ch = static_cast<char>(tolower(ch));
                    if (id == "open-quote") text += "\xE2\x80\x9C"; else if (id == "close-quote") text += "\xE2\x80\x9D";
                } else if (cv.kind == ComponentValue::Func) {
                    std::string fn = cv.token.value; for (auto &ch : fn) ch = static_cast<char>(tolower(ch));
                    if (fn == "attr") { for (const auto &x : cv.values) if (x.kind == ComponentValue::Preserved && x.token.type == Token::Ident) { const std::string *v = e->attr(x.token.value); if (v) text += *v; break; } }
                }
            }
        }
        const std::string d = ps->v[static_cast<size_t>(I().display)].kw;
        Box::Kind k = d == "inline" ? Box::Inline : (d == "inline-block" || d == "inline-flex" || d == "inline-grid" || d == "inline-table") ? Box::InlineBlock : Box::Block;
        Box *pb = make(k, nullptr, ps.get(), b);
        pb->el = e;   // styled as part of its element (it is not that element's box)
        pb->flex = d == "flex" || d == "inline-flex"; pb->grid = d == "grid" || d == "inline-grid";
        { const std::string pos = ps->v[static_cast<size_t>(I().position)].kw; pb->abspos = pos == "absolute" || pos == "fixed";
          pb->floated = !pb->abspos && ps->v[static_cast<size_t>(I().flt)].kw != "none"; }
        if (!text.empty()) { Box *tb = make(Box::Text, nullptr, ps.get(), pb); tb->text = text; }
        t.pseudo_styles.push_back(std::move(ps));
    }
    Box *make(Box::Kind k, const Element *e, const ComputedStyle *s, Box *parent) {
        t.boxes.emplace_back(new Box());
        Box *b = t.boxes.back().get(); b->kind = k; b->el = e; b->style = s; b->parent = parent;
        if (parent) parent->kids.push_back(b);
        if (e) t.box_of[e] = b;
        return b;
    }
    void children(const Element *e, Box *into) {
        for (Node *c = e->first_child; c; c = c->next) {
            if (c->type == NodeType::Text) {
                if (c->data.empty()) continue;
                Box *tb = make(Box::Text, nullptr, into->style, into); tb->text = c->data;
            } else if (c->is_element()) element(c->as_element(), into);
        }
    }
    void element(const Element *e, Box *parent) {
        auto it = t.styles.find(e);
        if (it == t.styles.end()) return;
        const ComputedStyle *s = it->second.get();
        const std::string d = s->v[static_cast<size_t>(I().display)].kw;
        if (d == "none") return;
        if (d == "contents") { children(e, parent); return; }
        const std::string &n = e->local_name;
        if (e->ns == NS::HTML && n == "br") { make(Box::LineBreak, e, s, parent); return; }
        const bool replaced = e->ns == NS::HTML && (n == "img" || n == "video" || n == "canvas" || n == "iframe" || n == "embed" || n == "object" ||
                                                     (n == "input" && !(e->attr("type") && (*e->attr("type") == "hidden"))) || n == "textarea" || n == "select" || n == "svg");
        // an <img> whose image is not available (HTML 15.4.2): alt="" represents nothing (an empty inline); a non-empty
        // alt without given dimensions renders as its text; with dimensions it keeps a box of that size
        if (e->ns == NS::HTML && n == "img" && e->attr("src") && !e->attr("src")->empty() && !t.image_available(e)) {
            const std::string *alt = e->attr("alt");
            const bool dims = e->attr("width") || e->attr("height");
            if (alt && alt->empty()) { make(Box::Inline, e, s, parent); return; }
            if (alt && !dims) { Box *ib = make(Box::Inline, e, s, parent); Box *tb = make(Box::Text, nullptr, s, ib); tb->text = *alt; return; }
        }
        if (e->ns == NS::HTML && n == "input") {
            std::string ty = e->attr("type") ? *e->attr("type") : std::string("text"); for (auto &ch : ty) ch = static_cast<char>(tolower(ch));
            if (ty == "submit" || ty == "button" || ty == "reset") {
                Box *b = make(Box::InlineBlock, e, s, parent);
                Box *tb = make(Box::Text, nullptr, s, b);
                tb->text = e->attr("value") ? *e->attr("value") : (ty == "submit" ? std::string("Submit") : ty == "reset" ? std::string("Reset") : std::string());
                if (tb->text.empty()) tb->text = "\xC2\xA0";
                return;
            }
        }
        if (replaced || (e->ns == NS::SVG && n == "svg")) {
            Box *b = make(Box::Replaced, e, s, parent);
            if (n == "iframe" || n == "canvas" || n == "video" || n == "embed" || n == "object" || n == "svg") { b->intrinsic_w = 300; b->intrinsic_h = 150; }
            if (n == "svg") {
                // the viewBox gives the intrinsic ratio (and, with one dimension known, the other)
                if (const std::string *vb = e->attr("viewBox")) { double x, y, w, h; if (sscanf(vb->c_str(), "%lf%*[ ,]%lf%*[ ,]%lf%*[ ,]%lf", &x, &y, &w, &h) == 4 && w > 0 && h > 0) {
                    b->intrinsic_h = b->intrinsic_w * h / w;
                    if (!e->attr("width") && !e->attr("height")) b->ratio = h / w;   // no size of its own: it fills the available width
                } }
            }
            if (n == "img" || (n == "input" && e->attr("type") && *e->attr("type") == "image")) {   // the decoded image's size
                b->intrinsic_w = 0; b->intrinsic_h = 0;
                if (t.image_for) if (ImagePtr im = t.image_for(e)) {
                    b->image = im;
                    b->intrinsic_w = im->vector_svg ? im->svg_w : im->w; b->intrinsic_h = im->vector_svg ? im->svg_h : im->h;
                }
            }
            if (n == "input" || n == "textarea" || n == "select") {
                FontPtr f = font_of(b); const FontMetrics m = FontManager::get().metrics(f);
                const double lh = m.ascent + m.descent + m.line_gap;
                std::string ty = e->attr("type") ? *e->attr("type") : std::string("text"); for (auto &ch : ty) ch = static_cast<char>(tolower(ch));
                auto num_attr = [&](const char *a, long d) { const std::string *v = e->attr(a); long x = v ? strtol(v->c_str(), nullptr, 10) : d; return x > 0 ? x : d; };
                if (n == "textarea") { b->intrinsic_w = static_cast<double>(num_attr("cols", 20)) * m.avg; b->intrinsic_h = static_cast<double>(num_attr("rows", 2)) * lh; }
                else if (n == "select") {
                    double w = 0; std::function<void(const Node *)> opts = [&](const Node *x) { for (const Node *c = x->first_child; c; c = c->next) { if (c->is_element() && c->as_element()->is_html("option")) { std::string tx; for (const Node *q = c->first_child; q; q = q->next) if (q->type == NodeType::Text) tx += q->data; w = std::max(w, FontManager::get().measure(f, tx)); } else if (c->is_element()) opts(c); } };
                    opts(e); b->intrinsic_w = w + 24; b->intrinsic_h = lh;
                }
                else if (ty == "checkbox" || ty == "radio") { b->intrinsic_w = b->intrinsic_h = 13; }
                else if (ty == "range") { b->intrinsic_w = 129; b->intrinsic_h = 16; }
                else if (ty == "color") { b->intrinsic_w = 44; b->intrinsic_h = 23; }
                else if (ty == "file") { b->intrinsic_w = FontManager::get().measure(f, "Choose File No file chosen") + 8; b->intrinsic_h = lh; }
                else { b->intrinsic_w = static_cast<double>(num_attr("size", 20)) * m.avg; b->intrinsic_h = lh; }
            }
            if (d.find("block") != std::string::npos && d != "inline-block") b->kind = Box::Replaced;   // block-level replaced: handled in layout
            return;
        }
        Box::Kind k = Box::Block;
        if (d == "inline" || d == "ruby") k = Box::Inline;
        else if (d == "inline-block" || d == "inline-flex" || d == "inline-grid" || d == "inline-table" || d == "inline flow-root" || d == "-webkit-inline-box") k = Box::InlineBlock;
        Box *b = make(k, e, s, parent);
        { const std::string pos = s->v[static_cast<size_t>(I().position)].kw; b->abspos = pos == "absolute" || pos == "fixed";
          b->floated = !b->abspos && s->v[static_cast<size_t>(I().flt)].kw != "none"; }
        b->flex = d == "flex" || d == "inline-flex";
        b->grid = d == "grid" || d == "inline-grid";
        b->table = d == "table" || d == "inline-table";
        pseudo(e, s, b, "before");
        children(e, b);
        pseudo(e, s, b, "after");
    }
    // anonymous block boxes (CSS2 9.2.1.1): a block container holds either only block-level or only inline-level boxes
    void fixup(Box *b) {
        for (Box *k : b->kids) fixup(k);
        if (b->kind == Box::Inline) {
            // a block inside an inline: the inline's children are lifted (the inline's rect becomes the union of theirs)
            bool has_block = false; for (Box *k : b->kids) if (is_block_level(k) && !k->floated && !k->abspos) has_block = true;
            if (has_block) b->kind = Box::AnonBlock;   // treated as a block wrapper keeping its element (rect = its block box)
            return;
        }
        if (!(b->kind == Box::Block || b->kind == Box::AnonBlock || b->kind == Box::InlineBlock)) return;
        {
            const std::string bd = b->style ? b->style->v[static_cast<size_t>(I().display)].kw : std::string();
            if (b->table || bd == "table-row-group" || bd == "table-header-group" || bd == "table-footer-group" || bd == "table-row") {
                std::vector<Box *> out;
                for (Box *k : b->kids) { if (k->kind == Box::Text && only_space(k->text)) continue; out.push_back(k); }
                b->kids = out;
                return;
            }
        }
        if (b->flex || b->grid) {
            // every in-flow child is a flex / grid item; a run of text / inline content becomes one anonymous item
            std::vector<Box *> out; Box *anon = nullptr;
            for (Box *k : b->kids) {
                const bool inl = k->kind == Box::Text || k->kind == Box::Inline || k->kind == Box::LineBreak;
                if (!inl) { anon = nullptr; (b->grid ? k->grid_item : k->flex_item) = true; out.push_back(k); continue; }
                if (k->kind == Box::Text && only_space(k->text) && !anon) continue;
                if (!anon) { t.boxes.emplace_back(new Box()); anon = t.boxes.back().get(); anon->kind = Box::AnonBlock; anon->style = b->style; anon->parent = b; (b->grid ? anon->grid_item : anon->flex_item) = true; out.push_back(anon); }
                anon->kids.push_back(k); k->parent = anon;
            }
            b->kids = out;
            return;
        }
        // floats and absolutely positioned boxes are out of flow: they do not make a block container block-level
        auto oof = [](const Box *k) { return k->floated || k->abspos; };
        bool any_block = false, any_inline = false;
        for (Box *k : b->kids) { if (oof(k)) continue; if (is_block_level(k) || (k->kind == Box::Replaced && is_block_replaced(k))) any_block = true; else if (!(k->kind == Box::Text && only_space(k->text))) any_inline = true; }
        if (!any_block) return;
        std::vector<Box *> out; Box *anon = nullptr;
        for (Box *k : b->kids) {
            const bool blk = (is_block_level(k) || (k->kind == Box::Replaced && is_block_replaced(k))) && !(oof(k) && anon);
            if (blk) { anon = nullptr; out.push_back(k); continue; }
            if (!any_inline) continue;   // whitespace-only text between blocks: dropped
            if (!anon) { t.boxes.emplace_back(new Box()); anon = t.boxes.back().get(); anon->kind = Box::AnonBlock; anon->style = b->style; anon->parent = b; out.push_back(anon); }
            anon->kids.push_back(k); k->parent = anon;
        }
        // an anonymous block of only collapsible white space generates nothing
        std::vector<Box *> keep;
        for (Box *k : out) {
            if (k->kind == Box::AnonBlock && !k->el) { bool sp = true; for (Box *x : k->kids) if (!(x->kind == Box::Text && only_space(x->text))) sp = false; if (sp) continue; }
            keep.push_back(k);
        }
        b->kids = keep;
    }
    static bool only_space(const std::string &s) { for (char c : s) if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f')) return false; return true; }
    static bool is_block_replaced(const Box *k) { const std::string d = k->style->v[static_cast<size_t>(I().display)].kw; return d == "block" || d == "flex" || d == "grid" || d == "table" || d == "list-item" || d == "flow-root"; }
};

// ---------------------------------------------------------------- shared geometry helpers
void translate(Box *b, double dx, double dy) {
    b->rect.x += dx; b->rect.y += dy; b->sx += dx; b->sy += dy;
    for (auto &r : b->runs) { r.x += dx; r.y += dy; }
    for (auto &f : b->frags) { f.x += dx; f.y += dy; }
    for (Box *k : b->kids) translate(k, dx, dy);
}
void resolve_edges(Box *b, double cbw) {
    const Ids &i = I();
    if (b->kind == Box::AnonBlock && !b->el) { for (int k = 0; k < 4; ++k) b->m[k] = b->b[k] = b->p[k] = 0; return; }
    b->b[0] = V(b, i.btw).len.px; b->b[1] = V(b, i.brw).len.px; b->b[2] = V(b, i.bbw).len.px; b->b[3] = V(b, i.blw).len.px;
    b->p[0] = len0(b, i.pt, cbw); b->p[1] = len0(b, i.pr, cbw); b->p[2] = len0(b, i.pb, cbw); b->p[3] = len0(b, i.pl, cbw);
    b->m[0] = len0(b, i.mt, cbw); b->m[1] = len0(b, i.mr, cbw); b->m[2] = len0(b, i.mb, cbw); b->m[3] = len0(b, i.ml, cbw);
    if (b->bover) for (int k = 0; k < 4; ++k) b->b[k] = b->bo[k];
    if (b->nopad) for (int k = 0; k < 4; ++k) b->p[k] = 0;
}
struct Margin {   // a set of adjoining margins: the largest positive plus the most negative
    double pos = 0, neg = 0;
    void add(double m) { if (m > 0) pos = std::max(pos, m); else neg = std::min(neg, m); }
    void add(const Margin &o) { pos = std::max(pos, o.pos); neg = std::min(neg, o.neg); }
    double value() const { return pos + neg; }
};

// floats of one block formatting context (CSS2 9.5)
struct FloatCtx {
    std::vector<Box *> fl;
    static double mx0(const Box *f) { return f->rect.x - f->m[3]; } static double mx1(const Box *f) { return f->rect.x + f->rect.w + f->m[1]; }
    static double my0(const Box *f) { return f->rect.y - f->m[0]; } static double my1(const Box *f) { return f->rect.y + f->rect.h + f->m[2]; }
    bool left(const Box *f) const { const std::string v = f->style->v[static_cast<size_t>(I().flt)].kw; const bool rtl = f->style->v[static_cast<size_t>(I().direction)].kw == "rtl"; return v == "left" || (v == "inline-start" && !rtl) || (v == "inline-end" && rtl); }
    // the free band [L, R) between the floats overlapping [y0, y1)
    void band(double y0, double y1, double cx, double cw, double &L, double &R) const {
        L = cx; R = cx + cw;
        if (y1 <= y0) y1 = y0 + 0.01;
        for (const Box *f : fl) { if (my1(f) <= y0 || my0(f) >= y1 || my1(f) <= my0(f)) continue; if (left(f)) L = std::max(L, mx1(f)); else R = std::min(R, mx0(f)); }
    }
    double clear_y(const std::string &side) const {
        double y = -1e18;
        for (const Box *f : fl) { const bool l = left(f); if (side == "both" || (side == "left" && l) || (side == "right" && !l) || side == "inline-start" || side == "inline-end") y = std::max(y, my1(f)); }
        return y;
    }
    double bottom() const { double y = -1e18; for (const Box *f : fl) y = std::max(y, my1(f)); return y; }
    // place a laid-out float (its rect at 0,0) as high as possible from ymin
    void place(Box *f, double ymin, double cx, double cw) {
        const double w = f->rect.w + f->m[1] + f->m[3], h = f->rect.h + f->m[0] + f->m[2];
        double y = ymin;
        for (const Box *o : fl) y = std::max(y, my0(o));   // not above an earlier float
        for (int guard = 0; guard < 1000; ++guard) {
            double L, R; band(y, y + std::max(h, 0.01), cx, cw, L, R);
            bool any = false; double next = 1e18;
            for (const Box *o : fl) if (my1(o) > y && my0(o) < y + std::max(h, 0.01)) { any = true; next = std::min(next, my1(o)); }
            if (!any || R - L >= w - 0.01) { const double x = left(f) ? L : R - w; translate(f, x + f->m[3] - f->rect.x, y + f->m[0] - f->rect.y); break; }
            y = next;
        }
        fl.push_back(f);
    }
};
struct Layout;
struct BlockResult { Margin mt, mb; bool empty = false; double baseline = -1; };

struct Layout {
    LayoutTree &t;
    double vw, vh;
    FloatCtx *fctx = nullptr;
    std::unordered_map<const Box *, double> maxc_memo, minc_memo;
    std::map<std::pair<const Box *, long long>, double> h_memo;
    std::vector<Box *> abs_boxes;                    // absolutely positioned boxes, laid out after the flow
    void layout_abs(Box *k);
    BlockResult block(Box *b, double cb_x, double cb_w, double cb_h, double y, bool root = false);
    // the content box: x, width, and the children's layout; returns the content height and the last line's baseline
    double contents(Box *b, double cx, double cw, double ch_definite, double cy, Margin &first_mt, Margin &last_mb, bool &collapsed_top, bool &collapsed_bottom, bool &empty, double &baseline);
    double inline_content(Box *b, double cx, double cw, double cy, double &baseline, bool &any_line);
    void atomic(Box *b, double cb_w, double cb_h);   // inline-block / replaced: sized, laid out at (0, 0), placed by the line
    double shrink_to_fit(Box *b, double avail);
    double max_content(Box *b);
    double max_content_uncached(Box *b);
    double min_content_uncached(Box *b);
    double flex(Box *b, double cx, double cw, double ch, double cy, double &baseline);   // CSS Flexbox 9; returns the content height
    double item_height(Box *k, double content_w);   // an item's content height for a content-box width
    double grid(Box *b, double cx, double cw, double ch, double cy, double &baseline);   // CSS Grid; returns the content height
    double table(Box *b, double cx, double cw, double ch, double cy, double &baseline);  // CSS 2.1 tables; returns the content height
    struct TableGrid;
    void table_build(Box *b, TableGrid &g);
    void table_columns(Box *b, TableGrid &g, double avail_border_box, double &used_border_box, double forced = -1);
    double table_used_width(Box *b, double avail);
    void table_prepare(Box *b);
    double table_intrinsic(Box *b, bool max);
    double grid_max_content(Box *b);
    double min_content(Box *b);
};

bool bfc_root(const Box *b) {
    if (b->flex_item || b->flex || b->grid_item || b->grid || b->table) return true;
    if (b->style && b->style->v[static_cast<size_t>(I().display)].kw == "table-cell") return true;
    if (!b->el) return false;
    const Ids &i = I();
    const std::string d = kw(b, i.display), ox = kw(b, i.overflowx), pos = kw(b, i.position), fl = kw(b, i.flt);
    return d == "flow-root" || d == "flex" || d == "grid" || d == "table" || d == "inline-block" || (ox != "visible" && ox != "clip") ||
           pos == "absolute" || pos == "fixed" || fl != "none" || b->kind == Box::InlineBlock;
}

double Layout::shrink_to_fit(Box *b, double avail) {
    const double pref = max_content(b), minw = min_content(b);
    return std::min(std::max(minw, avail), pref);
}

// ---------------------------------------------------------------- block layout
BlockResult Layout::block(Box *b, double cb_x, double cb_w, double cb_h, double y, bool root) {
    const Ids &i = I();
    BlockResult r;
    if (b->table && !b->bover && kw(b, prop_id("border-collapse")) == "collapse") table_prepare(b);
    resolve_edges(b, cb_w);
    const bool anon = b->kind == Box::AnonBlock && !b->el;
    const bool border_box = !anon && kw(b, i.boxsizing) == "border-box";
    const double hpad = b->p[1] + b->p[3] + b->b[1] + b->b[3], vpad = b->p[0] + b->p[2] + b->b[0] + b->b[2];
    // width (CSS2 10.3.3)
    double w = anon ? kNaN : len(b, i.width, cb_w);
    if (b->force_w >= 0) w = b->force_w;
    const bool auto_ml = !anon && V(b, i.ml).type == CValue::Keyword, auto_mr = !anon && V(b, i.mr).type == CValue::Keyword;
    if (defined(w) && border_box && b->force_w < 0) w = std::max(0.0, w - hpad);
    auto clamp_w = [&](double x) {
        if (b->force_w >= 0) return x;
        if (anon) return x;
        double mx = len(b, i.maxw, cb_w), mn = len(b, i.minw, cb_w);
        if (defined(mx)) { if (border_box) mx -= hpad; x = std::min(x, mx); }
        if (defined(mn)) { if (border_box) mn -= hpad; x = std::max(x, mn); }
        return std::max(0.0, x);
    };
    if (b->kind == Box::Replaced) {
        // block-level replaced: the used width / height from the intrinsic size
        if (!defined(w)) w = b->ratio > 0 ? std::max(0.0, cb_w - b->m[1] - b->m[3] - hpad) : b->intrinsic_w;
    }
    if (b->table && b->force_w < 0) {
        w = table_used_width(b, std::max(0.0, cb_w - b->m[1] - b->m[3])) - hpad;
        if (V(b, i.ml).type == CValue::Keyword || V(b, i.mr).type == CValue::Keyword) { /* auto margins center it below */ }
    }
    if (!defined(w)) {
        w = cb_w - b->m[1] - b->m[3] - hpad;
        if (w < 0) w = 0;
        w = clamp_w(w);
    } else if (b->flex_item || b->grid_item || b->abspos || b->floated) {
        w = clamp_w(w);
        if (auto_ml) b->m[3] = 0; if (auto_mr) b->m[1] = 0;
    } else {
        w = clamp_w(w);
        const double rest = cb_w - w - hpad;
        if (auto_ml && auto_mr) { b->m[3] = b->m[1] = std::max(0.0, rest / 2); }
        else if (auto_ml) b->m[3] = rest - b->m[1];
        else if (auto_mr) b->m[1] = rest - b->m[3];
        else {   // over-constrained: the end margin gives way (ltr: the right margin)
            if (kw(b, i.direction) == "rtl") b->m[3] = rest - b->m[1]; else b->m[1] = rest - b->m[3];
        }
    }
    b->rect.x = cb_x + b->m[3];
    b->rect.w = w + hpad;
    b->establishes_bfc = root || bfc_root(b);
    const double cx = b->rect.x + b->b[3] + b->p[3];
    // height known in advance? (percentages need a definite containing block height)
    double spec_h = anon ? kNaN : len(b, i.height, cb_h);
    if (defined(spec_h) && border_box) spec_h = std::max(0.0, spec_h - vpad);
    if (b->force_h >= 0) spec_h = b->force_h;
    // provisional vertical position: the border box at y (the parent moves it once margins are known)
    b->rect.y = y;
    const double cy = y + b->b[0] + b->p[0];
    Margin first_mt, last_mb; bool collapsed_top = false, collapsed_bottom = false, empty = false; double baseline = -1;
    double ch = 0;
    if (b->kind == Box::Replaced) { ch = defined(spec_h) ? spec_h : (b->ratio > 0 ? w * b->ratio : b->intrinsic_h); empty = false; }
    else {
        FloatCtx own, *saved = fctx;
        if (b->establishes_bfc || !fctx) fctx = &own;
        ch = contents(b, cx, w, spec_h, cy, first_mt, last_mb, collapsed_top, collapsed_bottom, empty, baseline);
        if (fctx == &own && !own.fl.empty()) { const double fb = own.bottom() - cy; if (fb > ch) { ch = fb; empty = false; } }
        fctx = saved;
    }
    // the box's own margins plus what collapsed through its edges
    r.mt.add(b->m[0]); r.mb.add(b->m[2]);
    const bool no_top_edge = b->b[0] == 0 && b->p[0] == 0 && !b->establishes_bfc;
    const bool no_bottom_edge = b->b[2] == 0 && b->p[2] == 0 && !b->establishes_bfc && !defined(spec_h);
    double height = defined(spec_h) ? spec_h : ch;
    if (!anon && b->force_h < 0) {
        double mx = len(b, i.maxh, cb_h), mn = len(b, i.minh, cb_h);
        if (defined(mx)) { if (border_box) mx -= vpad; height = std::min(height, mx); }
        if (defined(mn)) { if (border_box) mn -= vpad; height = std::max(height, mn); }
    }
    height = std::max(0.0, height);
    if (no_top_edge && collapsed_top) r.mt.add(first_mt);
    if (no_bottom_edge && collapsed_bottom) r.mb.add(last_mb);
    // an empty block: its top and bottom margins collapse through it
    if (empty && no_top_edge && no_bottom_edge && height == 0 && !(V(b, i.minh).type == CValue::Length && V(b, i.minh).len.px > 0)) { r.empty = true; r.mt.add(r.mb); r.mb = r.mt; }
    b->rect.h = height + vpad;
    if (baseline >= 0) r.baseline = baseline - b->rect.y;
    b->baseline = r.baseline;
    // position: relative - the offset is applied after the flow is laid out (it does not move anything else)
    if (!anon && kw(b, i.position) == "relative") {
        const double l = len(b, i.left, cb_w), rr = len(b, i.right, cb_w), tp = len(b, i.top, cb_h), bt = len(b, i.bottom, cb_h);
        b->rel_dx = defined(l) ? l : defined(rr) ? -rr : 0;
        b->rel_dy = defined(tp) ? tp : defined(bt) ? -bt : 0;
    }
    return r;
}
double Layout::contents(Box *b, double cx, double cw, double ch_definite, double cy, Margin &first_mt, Margin &last_mb, bool &collapsed_top, bool &collapsed_bottom, bool &empty, double &baseline) {
    if (b->flex) { empty = false; return flex(b, cx, cw, ch_definite, cy, baseline); }
    if (b->grid) { empty = false; return grid(b, cx, cw, ch_definite, cy, baseline); }
    if (b->table) { empty = false; return table(b, cx, cw, ch_definite, cy, baseline); }
    bool any_block = false;
    for (Box *k : b->kids) if (is_block_level(k) && !k->floated && !k->abspos) any_block = true;
    if (!any_block) {
        bool any_line = false;
        const double h = inline_content(b, cx, cw, cy, baseline, any_line);
        empty = !any_line;
        return h;
    }
    // block children with margin collapsing (CSS2 8.3.1)
    const bool parent_top_open = b->b[0] == 0 && b->p[0] == 0 && !b->establishes_bfc;
    double cursor = cy;
    Margin pending; bool first = true;
    empty = true;
    for (Box *k : b->kids) {
        if (!is_block_level(k) && !(k->kind == Box::Replaced) && !k->abspos && !k->floated) continue;
        if (k->abspos) {   // out of flow: remember the static position, laid out once the flow is done
            k->rect = Rect{cx, cursor + ((first && parent_top_open) ? 0 : pending.value()), 0, 0}; k->sx = cx; k->sy = k->rect.y;
            abs_boxes.push_back(k);
            continue;
        }
        if (k->floated) {
            atomic(k, cw, ch_definite);
            fctx->place(k, cursor + ((first && parent_top_open) ? 0 : pending.value()), cx, cw);
            continue;
        }
        // the estimated position (margins collapsing through k's first child may still move it)
        const double own_mt = len0(k, I().mt, cw);
        Margin est = pending; est.add(own_mt);
        double y_est = (first && parent_top_open) ? cursor : cursor + est.value();
        // clearance (CSS2 9.5.2)
        bool cleared = false;
        const std::string clr = k->el ? kw(k, prop_id("clear")) : std::string("none");
        if (clr != "none" && fctx) { const double cy2 = fctx->clear_y(clr); if (cy2 > y_est) { y_est = cy2; cleared = true; } }
        // a BFC root is not overlapped by floats: it sits in the free band beside them
        double bx = cx, bw = cw;
        if (fctx && !fctx->fl.empty() && bfc_root(k)) { double L, R; fctx->band(y_est, y_est + 1, cx, cw, L, R); bx = L; bw = std::max(0.0, R - L); }
        BlockResult kr = block(k, bx, bw, ch_definite, y_est);
        if (kr.empty) {
            Margin m = pending; m.add(kr.mt);
            // an empty box sits where its top border would be
            translate(k, 0, cursor + ((first && parent_top_open) ? 0 : m.value()) - k->rect.y);
            pending.add(kr.mt);
            if (first && parent_top_open) { first_mt.add(kr.mt); collapsed_top = true; }
            continue;
        }
        Margin m = pending; m.add(kr.mt);
        double top;
        if (cleared) { top = y_est; }
        else if (first && parent_top_open) { first_mt.add(m); collapsed_top = true; top = cursor; }
        else top = cursor + m.value();
        translate(k, 0, top - k->rect.y);
        cursor = k->rect.y + k->rect.h;
        pending = kr.mb;
        first = false; empty = false;
        if (kr.baseline >= 0) baseline = k->rect.y + kr.baseline;
    }
    // the last child's bottom margin collapses with the parent's when nothing separates them
    const bool parent_bottom_open = b->b[2] == 0 && b->p[2] == 0 && !b->establishes_bfc && !defined(ch_definite);
    if (parent_bottom_open && !first) { last_mb.add(pending); collapsed_bottom = true; return cursor - cy; }
    if (first) {   // every child was empty: their margins pass through (or stay inside a closed box)
        if (parent_top_open) { collapsed_bottom = parent_bottom_open; if (parent_bottom_open) last_mb.add(pending); return 0; }
        return std::max(0.0, pending.value());
    }
    return cursor + pending.value() - cy;
}

// ---------------------------------------------------------------- inline layout
struct Item {
    enum T { Word, Space, Open, Close, Atomic, Break, Float, Abs } t;
    Box *box = nullptr;      // the text's inline container (Open / Close: the inline box; Atomic: the box)
    std::string text;
    double w = 0;
};
void collect(Box *b, std::vector<Item> &out, bool &last_space, bool collapse_parent) {
    for (Box *k : b->kids) {
        if (k->kind == Box::Text) {
            const Box *owner = k->parent;
            const std::string coll = owner->style->v[static_cast<size_t>(I().wscollapse)].kw;
            const std::string ktext = text_transform(owner, k->text);
            const bool collapse = coll == "collapse" || coll == "preserve-breaks";
            const bool keep_breaks = coll != "collapse";
            std::string word;
            auto flush = [&]() { if (!word.empty()) { Item it{Item::Word, const_cast<Box *>(owner), word}; out.push_back(it); word.clear(); } };
            for (char c : ktext) {
                const bool nl = c == '\n' || c == '\r';
                if (nl && keep_breaks) { flush(); out.push_back({Item::Break, const_cast<Box *>(owner), ""}); last_space = true; continue; }
                const bool sp = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
                if (sp && collapse) {
                    flush();
                    if (!last_space) { out.push_back({Item::Space, const_cast<Box *>(owner), " "}); last_space = true; }
                    continue;
                }
                if (sp) { flush(); out.push_back({Item::Space, const_cast<Box *>(owner), std::string(1, c == '\t' ? ' ' : c)}); last_space = false; continue; }
                word += c; last_space = false;
            }
            flush();
            (void)collapse_parent;
        } else if (k->kind == Box::Inline) {
            out.push_back({Item::Open, k, ""});
            collect(k, out, last_space, collapse_parent);
            out.push_back({Item::Close, k, ""});
        } else if (k->kind == Box::LineBreak) {
            out.push_back({Item::Break, k, ""}); last_space = true;
        } else if (k->floated) { out.push_back({Item::Float, k, ""});
        } else if (k->abspos) { out.push_back({Item::Abs, k, ""});
        } else {   // atomic inline (inline-block, replaced)
            out.push_back({Item::Atomic, k, ""}); last_space = false;
        }
    }
}
struct Metrics { double asc, desc, lh; };
Metrics box_metrics(const Box *b) {
    FontPtr f = font_of(b);
    FontMetrics m = FontManager::get().metrics(f);
    return {m.ascent, m.descent, line_height(b, m)};
}
double Layout::inline_content(Box *b, double cx, double cw, double cy, double &baseline, bool &any_line) {
    const Ids &i = I();
    std::vector<Item> items;
    bool last_space = true;
    { std::function<void(Box *)> clear = [&](Box *x) { for (Box *k : x->kids) if (k->kind == Box::Inline || k->kind == Box::LineBreak) { k->frags.clear(); clear(k); } }; clear(b); }
    b->runs.clear();
    collect(b, items, last_space, true);
    // measure
    for (auto &it : items) {
        if (it.t == Item::Word || it.t == Item::Space) {
            FontPtr f = font_of(it.box);
            it.w = FontManager::get().measure(f, it.text);
            const CValue &ls = V(it.box, i.letterspacing);
            if (ls.type == CValue::Length) it.w += ls.len.px * static_cast<double>(it.text.size());
            if (it.t == Item::Space) { const CValue &ws = V(it.box, i.wordspacing); if (ws.type == CValue::Length) it.w += ws.len.px; }
        } else if (it.t == Item::Open || it.t == Item::Close) {
            resolve_edges(it.box, cw);
            it.w = it.t == Item::Open ? it.box->m[3] + it.box->b[3] + it.box->p[3] : it.box->m[1] + it.box->b[1] + it.box->p[1];
        } else if (it.t == Item::Float) {
            atomic(it.box, cw, kNaN); it.w = 0;
        } else if (it.t == Item::Atomic) {
            atomic(it.box, cw, kNaN);
            it.w = it.box->m[3] + it.box->rect.w + it.box->m[1];
        }
    }
    const bool nowrap = kw(b, i.wrapmode) == "nowrap";
    // greedy line breaking: lines of item ranges
    struct Line { size_t a, b; double w; };
    std::vector<Line> lines;
    const Metrics strut0 = box_metrics(b);
    double est_y = cy;   // the estimated top of the line being filled (floats narrow it)
    auto avail = [&](double y0) { if (!fctx || fctx->fl.empty()) return cw; double L, R; fctx->band(y0, y0 + strut0.lh, cx, cw, L, R); return std::max(0.0, R - L); };
    {
        size_t start = 0; double x = 0; size_t last_break = std::string::npos; double w_at_break = 0;
        const double indent = len0(b, i.textindent, cw);
        x = indent;
        double line_avail = avail(est_y);
        auto new_line = [&]() { est_y += strut0.lh; line_avail = avail(est_y); };
        for (size_t k = 0; k < items.size(); ++k) {
            const Item &it = items[k];
            if (it.t == Item::Float) {
                // a float goes on the current line if it fits beside its content, else below it
                const double fw = it.box->rect.w + it.box->m[1] + it.box->m[3];
                fctx->place(it.box, (x + fw <= line_avail + 0.01 || x == 0) ? est_y : est_y + strut0.lh, cx, cw);
                line_avail = avail(est_y);
                continue;
            }
            if (it.t == Item::Abs) {
                const std::string od = it.box->style->original_display;
                const bool block_level = !(od == "inline" || od.rfind("inline-", 0) == 0 || od.rfind("inline ", 0) == 0);
                double sxp = cx + x, syp = est_y;
                if (block_level) { sxp = cx; bool content = false; for (size_t q = start; q < k; ++q) if (items[q].t == Item::Word || items[q].t == Item::Atomic) content = true; if (content) syp = est_y + strut0.lh; }
                it.box->rect = Rect{sxp, syp, 0, 0}; it.box->sx = sxp; it.box->sy = syp; abs_boxes.push_back(it.box); continue;
            }
            if (it.t == Item::Break) { lines.push_back({start, k + 1, x}); start = k + 1; x = 0; last_break = std::string::npos; new_line(); continue; }
            if (it.t == Item::Space) { last_break = k; w_at_break = x; x += it.w; continue; }
            if (!nowrap && x + it.w > line_avail + 0.01 && last_break != std::string::npos && last_break >= start) {
                lines.push_back({start, last_break + 1, w_at_break});
                start = last_break + 1;
                new_line();
                // the width of what moved to the new line
                x = 0; for (size_t q = start; q < k; ++q) x += items[q].w;
                last_break = std::string::npos;
            }
            x += it.w;
            if (!nowrap && (it.t == Item::Atomic) && k + 1 < items.size()) { last_break = k; w_at_break = x; }   // break after atomic inlines
        }
        if (start < items.size()) lines.push_back({start, items.size(), x});
    }
    {
        static const int LC = prop_id("-webkit-line-clamp");
        const CValue &lc = V(b, LC);
        const std::string disp = kw(b, i.display);
        long clamp = 0;
        if (lc.type == CValue::Raw && (disp == "-webkit-box" || disp == "-webkit-inline-box")) clamp = strtol(lc.raw.c_str(), nullptr, 10);
        if (clamp > 0 && static_cast<long>(lines.size()) > clamp) {
            lines.resize(static_cast<size_t>(clamp));
            Line &L = lines.back();
            size_t last = std::string::npos;
            for (size_t k = L.a; k < L.b; ++k) if (items[k].t == Item::Word) last = k;
            if (last != std::string::npos) {
                FontPtr f = font_of(items[last].box);
                const double ew = FontManager::get().measure(f, "\xE2\x80\xA6");
                double w = 0; for (size_t k = L.a; k <= last; ++k) w += items[k].w;
                while (w + ew > cw && last > L.a) {
                    w -= items[last].w; items[last].t = Item::Space; items[last].w = 0; items[last].text.clear();
                    const size_t q = last; last = std::string::npos; for (size_t k = L.a; k < q; ++k) if (items[k].t == Item::Word) last = k;
                    if (last == std::string::npos) break;
                }
                if (last != std::string::npos) { items[last].text += "\xE2\x80\xA6"; items[last].w = FontManager::get().measure(f, items[last].text); L.b = last + 1; }
            }
        }
    }
    // lay out each line: positions, then the line box (baseline alignment), then text-align
    const Metrics strut = box_metrics(b);
    std::string ta = kw(b, i.textalign);
    const bool rtl = kw(b, i.direction) == "rtl";
    if (ta == "start") ta = rtl ? "right" : "left"; else if (ta == "end") ta = rtl ? "left" : "right";
    if (ta == "-webkit-center") ta = "center"; else if (ta == "-webkit-left") ta = "left"; else if (ta == "-webkit-right") ta = "right";
    double y = cy;
    std::vector<Box *> open_stack;
    // inline boxes open at the start of a line continue there
    any_line = false;
    for (size_t li = 0; li < lines.size(); ++li) {
        Line &L = lines[li];
        // collapsible spaces at the line's start and end are removed
        size_t a = L.a, e = L.b;
        auto collapsible = [&](const Item &it) { const std::string c = V(it.box, i.wscollapse).kw; return it.t == Item::Space && (c == "collapse" || c == "preserve-breaks"); };
        while (a < e && collapsible(items[a])) ++a;
        size_t e2 = e; while (e2 > a && (items[e2 - 1].t == Item::Close || items[e2 - 1].t == Item::Break || collapsible(items[e2 - 1]))) { if (collapsible(items[e2 - 1])) { items[e2 - 1].w = 0; } --e2; }
        // horizontal positions
        double x = li == 0 ? len0(b, i.textindent, cw) : 0;
        struct Pos { double x; };
        std::vector<double> px(items.size(), 0);
        bool has_content = false;
        for (size_t k = L.a; k < L.b; ++k) {
            Item &it = items[k];
            if (k < a && it.t == Item::Space) { px[k] = x; continue; }
            px[k] = x;
            if (it.t == Item::Word || it.t == Item::Atomic) has_content = true;
            if (it.t == Item::Open || it.t == Item::Close) { if (it.box->m[1] + it.box->b[1] + it.box->p[1] + it.box->m[3] + it.box->b[3] + it.box->p[3] > 0) has_content = true; }
            x += it.w;
        }
        double line_w = x;
        // trailing spaces (already zeroed) do not count
        // vertical alignment (CSS2 10.8.1): every inline box, text and atomic sits at a baseline shift (up = positive)
        // relative to the line's root baseline; shifts accumulate through nested inline boxes
        auto half = [](const Metrics &m, double &A, double &D) { const double content = m.asc + m.desc; const double lead = m.lh - content; const double top = std::floor(lead / 2); A = m.asc + top; D = m.lh - A; };
        std::map<const Box *, double> shift;   // inline boxes: their baseline shift
        std::function<double(const Box *)> shift_of;
        auto own_shift = [&](const Box *x, double A, double D, const Box *par) -> double {
            const CValue &va = V(x, i.valign);
            const Box *pb = par ? par : b;
            FontMetrics pm = FontManager::get().metrics(font_of(pb));
            const double pfs = V(pb, i.fontsize).len.px;
            if (va.type == CValue::Length) {
                if (va.len.has_pct || va.len.tree) { Metrics m = box_metrics(x); return va.len.resolve(m.lh); }
                return va.len.px;
            }
            const std::string k = va.kw;
            if (k == "middle") return pm.x_height / 2 - (A - D) / 2;
            if (k == "sub") return -(std::floor(pfs / 5) + 1);
            if (k == "super") return std::floor(pfs / 3) + 1;
            if (k == "text-top") return pm.ascent - A;
            if (k == "text-bottom") return D - pm.descent;
            return 0;   // baseline (top / bottom are placed against the line box below)
        };
        shift_of = [&](const Box *x) -> double {
            if (!x || x == b || x->kind != Box::Inline) return 0;
            auto it = shift.find(x); if (it != shift.end()) return it->second;
            const Box *par = x->parent && x->parent->kind == Box::Inline ? x->parent : nullptr;
            Metrics m = box_metrics(x); double A, D; half(m, A, D);
            const double sft = shift_of(par) + own_shift(x, A, D, par);
            shift[x] = sft;
            return sft;
        };
        auto is_tb = [&](const Box *x) { const CValue &va = V(x, i.valign); return va.type == CValue::Keyword && (va.kw == "top" || va.kw == "bottom"); };
        // the inline-box ancestor (within the line) that is top / bottom aligned, if any: its subtree moves with it
        auto tb_root = [&](const Box *x) -> const Box * { const Box *r = nullptr; for (const Box *y = x; y && y != b && y->kind == Box::Inline; y = y->parent) if (is_tb(y)) r = y; return r; };
        double Amax, Dmax; half(strut, Amax, Dmax);
        struct TB { const Box *root; double A, D; };
        std::map<const Box *, TB> tbs;   // top / bottom aligned subtrees: their extent relative to their own baseline
        auto extent = [&](const Box *x, double A, double D, double sft) {
            const Box *r = tb_root(x);
            if (r) { const double rs = shift_of(r); auto &e = tbs[r]; e.root = r; e.A = std::max(e.A, A + sft - rs); e.D = std::max(e.D, D - (sft - rs)); return; }
            Amax = std::max(Amax, A + sft); Dmax = std::max(Dmax, D - sft);
        };
        std::vector<Box *> on_line(open_stack);
        for (size_t k = L.a; k < L.b; ++k) if (items[k].t == Item::Open) on_line.push_back(items[k].box);
        for (Box *ib : on_line) { Metrics m = box_metrics(ib); double A, D; half(m, A, D); extent(ib, A, D, shift_of(ib)); }
        for (size_t k = L.a; k < L.b; ++k) if (items[k].t == Item::Word || items[k].t == Item::Space) { Metrics m = box_metrics(items[k].box); double A, D; half(m, A, D); extent(items[k].box, A, D, shift_of(items[k].box)); }
        std::map<Box *, double> atomic_shift;
        for (size_t k = L.a; k < L.b; ++k) {
            Item &it = items[k];
            if (it.t != Item::Atomic) continue;
            Box *ab = it.box;
            const double mh = ab->rect.h + ab->m[0] + ab->m[2];
            double bl = ab->baseline >= 0 ? ab->m[0] + ab->baseline : mh;   // replaced / no line: the bottom margin edge
            if (kw(ab, i.overflowx) != "visible" && ab->kind == Box::InlineBlock) bl = mh;
            const Box *par = ab->parent && ab->parent->kind == Box::Inline ? ab->parent : nullptr;
            double sft = shift_of(par);
            if (!is_tb(ab)) {
                const CValue &va = V(ab, i.valign);
                if (va.type == CValue::Keyword && va.kw == "middle") { FontMetrics pm = FontManager::get().metrics(font_of(par ? par : b)); sft += pm.x_height / 2 + mh / 2 - bl; }
                else if (va.type == CValue::Length && (va.len.has_pct || va.len.tree)) { sft += va.len.resolve(mh); }
                else sft += own_shift(ab, bl, mh - bl, par);
                atomic_shift[ab] = sft;
                extent(ab, bl, mh - bl, sft);
            } else { auto &e = tbs[ab]; e.root = ab; e.A = std::max(e.A, bl); e.D = std::max(e.D, mh - bl); atomic_shift[ab] = 0; }
        }
        // an empty line (only collapsed spaces, no inline box with edges) has no height
        const bool phantom = !has_content && on_line.empty();
        const bool only_break = L.b > L.a && items[L.b - 1].t == Item::Break;
        // top / bottom aligned subtrees may make the line taller
        double lh = Amax + Dmax;
        for (auto &kv : tbs) { const double H = kv.second.A + kv.second.D; if (H > lh) { if (V(kv.first, i.valign).kw == "top") Dmax += H - lh; else Amax += H - lh; lh = H; } }
        if (phantom && !only_break) lh = 0;
        const double base = y + Amax;
        // the baseline of a top / bottom aligned subtree
        std::map<const Box *, double> tb_base;
        for (auto &kv : tbs) tb_base[kv.first] = V(kv.first, i.valign).kw == "top" ? y + kv.second.A : y + lh - kv.second.D;
        auto baseline_of = [&](const Box *x) -> double {   // the absolute baseline y of an inline box / text owner
            const Box *r = tb_root(x);
            if (r) return tb_base[r] - (shift_of(x) - shift_of(r));
            return base - shift_of(x);
        };
        // text-align offset
        double off = 0;
        double lx = cx, lw = cw;
        if (fctx && !fctx->fl.empty()) { double L, R; fctx->band(y, y + std::max(lh, 0.01), cx, cw, L, R); lx = L; lw = std::max(0.0, R - L); }
        off = lx - cx;
        if (ta == "right") off += lw - line_w; else if (ta == "center") off += (lw - line_w) / 2;
        if (ta == "justify" && li + 1 < lines.size() && !(L.b > L.a && items[L.b - 1].t == Item::Break)) {
            int spaces = 0; for (size_t k = a; k < e2; ++k) if (items[k].t == Item::Space) ++spaces;
            if (spaces > 0) { const double extra = (lw - line_w) / spaces; double acc = 0; for (size_t k = L.a; k < L.b; ++k) { px[k] += acc; if (k >= a && k < e2 && items[k].t == Item::Space) acc += extra; } }
        }
        // place atomics and inline-box fragments
        std::map<Box *, double> frag_start;
        for (Box *ib : open_stack) frag_start[ib] = 0;
        for (size_t k = L.a; k < L.b; ++k) {
            Item &it = items[k];
            const double X = cx + off + px[k];
            if (it.t == Item::Break && it.box->kind == Box::LineBreak) {
                Metrics m = box_metrics(it.box);
                it.box->frags.push_back(Rect{X, baseline_of(it.box->parent) - m.asc, 0, m.asc + m.desc});
            }
            if ((it.t == Item::Word || (it.t == Item::Space && it.w > 0)) && !it.text.empty()) b->runs.push_back({X, baseline_of(it.box), it.text, it.box});
            if (it.t == Item::Open) { frag_start[it.box] = px[k] + it.box->m[3]; open_stack.push_back(it.box); }
            else if (it.t == Item::Close) {
                Box *ib = it.box;
                const double x0 = frag_start.count(ib) ? frag_start[ib] : 0, x1 = px[k] + ib->b[1] + ib->p[1];
                Metrics m = box_metrics(ib);
                const double bl = baseline_of(ib);
                Rect fr; fr.x = cx + off + x0; fr.w = x1 - x0; fr.y = bl - m.asc - ib->p[0] - ib->b[0]; fr.h = m.asc + m.desc + ib->p[0] + ib->p[2] + ib->b[0] + ib->b[2];
                ib->frags.push_back(fr);
                if (kw(ib, i.position) == "relative") { const double l = len(ib, i.left, cw), rr = len(ib, i.right, cw), tp = len(ib, i.top, kNaN), bt = len(ib, i.bottom, kNaN); ib->rel_dx = defined(l) ? l : defined(rr) ? -rr : 0; ib->rel_dy = defined(tp) ? tp : defined(bt) ? -bt : 0; }
                frag_start.erase(ib);
                open_stack.erase(std::remove(open_stack.begin(), open_stack.end(), ib), open_stack.end());
            } else if (it.t == Item::Atomic) {
                Box *ab = it.box;
                const double mh = ab->rect.h + ab->m[0] + ab->m[2];
                double bl = ab->baseline >= 0 ? ab->m[0] + ab->baseline : mh;
                if (kw(ab, i.overflowx) != "visible" && ab->kind == Box::InlineBlock) bl = mh;
                double by;
                if (is_tb(ab)) by = V(ab, i.valign).kw == "top" ? y + bl : y + lh - (mh - bl);
                else { const Box *par = ab->parent && ab->parent->kind == Box::Inline ? ab->parent : nullptr; const Box *r = par ? tb_root(par) : nullptr;
                       by = r ? tb_base[r] - (atomic_shift[ab] - shift_of(r)) : base - atomic_shift[ab]; }
                translate(ab, X + ab->m[3] - ab->rect.x, by - bl + ab->m[0] - ab->rect.y);
            }
        }
        // inline boxes still open at the end of the line: a fragment up to the line end
        for (Box *ib : open_stack) {
            if (!frag_start.count(ib)) continue;
            Metrics m = box_metrics(ib);
            Rect fr; fr.x = cx + off + frag_start[ib]; fr.w = line_w - frag_start[ib]; fr.y = baseline_of(ib) - m.asc - ib->p[0] - ib->b[0]; fr.h = m.asc + m.desc + ib->p[0] + ib->p[2] + ib->b[0] + ib->b[2];
            ib->frags.push_back(fr);
        }
        if (lh > 0) { any_line = true; baseline = base; }
        y += lh;
    }
    return y - cy;
}
void Layout::atomic(Box *b, double cb_w, double cb_h) {
    const Ids &i = I();
    resolve_edges(b, cb_w);
    const bool border_box = kw(b, i.boxsizing) == "border-box";
    const double hpad = b->p[1] + b->p[3] + b->b[1] + b->b[3], vpad = b->p[0] + b->p[2] + b->b[0] + b->b[2];
    if (V(b, i.ml).type == CValue::Keyword) b->m[3] = 0;
    if (V(b, i.mr).type == CValue::Keyword) b->m[1] = 0;
    double w = len(b, i.width, cb_w), h = len(b, i.height, cb_h);
    if (defined(w) && border_box) w = std::max(0.0, w - hpad);
    if (defined(h) && border_box) h = std::max(0.0, h - vpad);
    if (b->kind == Box::Replaced) {
        const double iw = b->intrinsic_w, ih = b->intrinsic_h;
        if (b->ratio > 0 && !defined(w) && !defined(h)) { w = std::max(0.0, cb_w - b->m[1] - b->m[3] - hpad); h = w * b->ratio; }
        else if (b->ratio > 0 && defined(w) && !defined(h)) h = w * b->ratio;
        else if (b->ratio > 0 && defined(h) && !defined(w)) w = h / b->ratio;
        if (!defined(w) && !defined(h)) { w = iw; h = ih; }
        else if (!defined(w)) w = ih > 0 ? h * iw / ih : iw;
        else if (!defined(h)) h = iw > 0 ? w * ih / iw : ih;
        b->rect = {0, 0, w + hpad, h + vpad};
        b->baseline = -1;
        return;
    }
    // inline-block: shrink-to-fit width, then a block layout inside
    if (!defined(w)) w = shrink_to_fit(b, std::max(0.0, cb_w - b->m[1] - b->m[3] - hpad));
    b->rect.x = 0; b->rect.y = 0; b->rect.w = w + hpad;
    b->establishes_bfc = true;
    Margin fm, lm; bool ct = false, cbm = false, empty = false; double baseline = -1;
    const double ch = contents(b, b->b[3] + b->p[3], w, h, b->b[0] + b->p[0], fm, lm, ct, cbm, empty, baseline);
    b->rect.h = (defined(h) ? h : ch) + vpad;
    b->baseline = baseline >= 0 ? baseline : -1;
}
// intrinsic widths (CSS Sizing 3): max-content = no wrapping; min-content = the longest unbreakable piece
double Layout::max_content(Box *b) {
    auto mm = maxc_memo.find(b);
    if (mm != maxc_memo.end()) return mm->second;
    const double r = max_content_uncached(b);
    maxc_memo[b] = r;
    return r;
}
double Layout::max_content_uncached(Box *b) {
    const Ids &i = I();
    if (b->table) return table_intrinsic(b, true);
    if (b->grid) { const double sw = b->force_w; const double r = grid_max_content(b); b->force_w = sw; return r; }
    if (b->flex) {
        static const int FD = prop_id("flex-direction"), CG = prop_id("column-gap");
        const std::string d = kw(b, FD); const bool row = d == "row" || d == "row-reverse";
        double sum = 0, mx = 0; int n = 0;
        for (Box *k : b->kids) { resolve_edges(k, 0); double w = k->el ? len(k, i.width, kNaN) : kNaN; if (!defined(w)) w = max_content(k); else if (kw(k, i.boxsizing) == "border-box") w -= k->p[1] + k->p[3] + k->b[1] + k->b[3];
            const double outer = w + k->m[1] + k->m[3] + k->b[1] + k->b[3] + k->p[1] + k->p[3]; sum += outer; mx = std::max(mx, outer); ++n; }
        return row ? sum + len0(b, CG, kNaN) * std::max(0, n - 1) : mx;
    }
    // the widest line with no soft wrapping; collapsible spaces at a line's start and end do not count
    double best = 0, line = 0, pending_space = 0; bool line_empty = true, last_sp = true;
    auto end_line = [&]() { best = std::max(best, line); line = 0; pending_space = 0; line_empty = true; last_sp = true; };
    std::function<void(Box *)> walk = [&](Box *k) {
        for (Box *c : k->kids) {
            if (c->kind == Box::Text) {
                FontPtr f = font_of(c->parent);
                const std::string coll = V(c->parent, i.wscollapse).kw;
                const bool collapse = coll == "collapse" || coll == "preserve-breaks";
                std::string word;
                const CValue &lsv = V(c->parent, i.letterspacing), &wsv = V(c->parent, i.wordspacing);
                const double ls = lsv.type == CValue::Length ? lsv.len.px : 0, wsp = wsv.type == CValue::Length ? wsv.len.px : 0;
                auto flush = [&]() { if (word.empty()) return; line += pending_space; pending_space = 0; line += FontManager::get().measure(f, word) + ls * static_cast<double>(word.size()); word.clear(); line_empty = false; };
                for (char ch : text_transform(c->parent, c->text)) {
                    const bool nl = ch == '\n' || ch == '\r';
                    if (nl && !collapse) { flush(); end_line(); continue; }
                    const bool w = ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r' || ch == '\f';
                    if (w && collapse) { flush(); if (!last_sp && !line_empty) pending_space += FontManager::get().measure(f, " ") + ls + wsp; last_sp = true; continue; }
                    word += w ? ' ' : ch; last_sp = false;
                }
                flush();
            } else if (c->kind == Box::Inline) { resolve_edges(c, 0); line += pending_space; pending_space = 0; line += c->m[3] + c->b[3] + c->p[3]; walk(c); line += c->m[1] + c->b[1] + c->p[1]; }
            else if (c->kind == Box::LineBreak) end_line();
            else if (c->kind == Box::Block || c->kind == Box::AnonBlock) {
                end_line(); resolve_edges(c, 0);
                double w = c->el ? len(c, i.width, kNaN) : kNaN;
                if (defined(w) && c->el && kw(c, i.boxsizing) == "border-box") w -= c->b[1] + c->b[3] + c->p[1] + c->p[3];
                best = std::max(best, (defined(w) ? w : max_content(c)) + c->m[1] + c->m[3] + c->b[1] + c->b[3] + c->p[1] + c->p[3]);
            }
            else { atomic(c, 0, kNaN); line += pending_space; pending_space = 0; line += c->rect.w + c->m[1] + c->m[3]; line_empty = false; last_sp = false; }
        }
    };
    walk(b);
    end_line();
    return best;
}
double Layout::min_content(Box *b) {
    auto mm = minc_memo.find(b);
    if (mm != minc_memo.end()) return mm->second;
    const double r = min_content_uncached(b);
    minc_memo[b] = r;
    return r;
}
double Layout::min_content_uncached(Box *b) {
    double best = 0;
    if (b->table) return table_intrinsic(b, false);
    if (b->flex) {
        static const int FD = prop_id("flex-direction"), FW = prop_id("flex-wrap");
        const std::string d = kw(b, FD); const bool row = d == "row" || d == "row-reverse"; const bool nowrap = kw(b, FW) == "nowrap";
        double sum = 0;
        for (Box *k : b->kids) { resolve_edges(k, 0); const double o = min_content(k) + k->m[1] + k->m[3] + k->b[1] + k->b[3] + k->p[1] + k->p[3]; sum += o; best = std::max(best, o); }
        return row && nowrap ? sum : best;
    }
    std::function<void(Box *)> walk = [&](Box *k) {
        for (Box *c : k->kids) {
            if (c->kind == Box::Text) {
                std::string word;
                const CValue &lsv = V(c->parent, I().letterspacing); const double ls = lsv.type == CValue::Length ? lsv.len.px : 0;
                auto flush = [&]() { if (!word.empty()) best = std::max(best, FontManager::get().measure(font_of(c->parent), word) + ls * static_cast<double>(word.size())); word.clear(); };
                for (char ch : text_transform(c->parent, c->text)) { if (ch == ' ' || ch == '\n' || ch == '\t') flush(); else word += ch; }
                flush();
            } else if (c->kind == Box::Inline || c->kind == Box::Block || c->kind == Box::AnonBlock) walk(c);
            else if (c->kind != Box::LineBreak) { atomic(c, 0, kNaN); best = std::max(best, c->rect.w + c->m[1] + c->m[3]); }
        }
    };
    walk(b);
    return best;
}

// ---------------------------------------------------------------- CSS Flexbox, section 9
double Layout::item_height(Box *k, double content_w) {
    const auto key = std::make_pair(static_cast<const Box *>(k), static_cast<long long>(std::llround(content_w * 64)));
    auto hm = h_memo.find(key);
    if (hm != h_memo.end()) return hm->second;
    const double sw = k->force_w, sh = k->force_h;
    k->force_w = content_w; k->force_h = -1;
    block(k, 0, content_w + 100000, kNaN, 0);
    const double h = k->rect.h - (k->b[0] + k->b[2] + k->p[0] + k->p[2]);
    k->force_w = sw; k->force_h = sh;
    h_memo[key] = h;
    return h;
}
double Layout::flex(Box *c, double cx, double cw, double ch, double cy, double &baseline) {
    static const int FD = prop_id("flex-direction"), FW = prop_id("flex-wrap"), FG = prop_id("flex-grow"), FS = prop_id("flex-shrink"),
        FB = prop_id("flex-basis"), ORD = prop_id("order"), JC = prop_id("justify-content"), AI = prop_id("align-items"), AS = prop_id("align-self"),
        AC = prop_id("align-content"), RG = prop_id("row-gap"), CG = prop_id("column-gap");
    const Ids &i = I();
    const std::string dir = kw(c, FD), wrap = kw(c, FW);
    const bool row = dir == "row" || dir == "row-reverse";
    const bool reverse = dir == "row-reverse" || dir == "column-reverse";
    const bool rtl = kw(c, i.direction) == "rtl";
    const double main_size = row ? cw : ch;                // NaN: an indefinite column
    const double cross_size = row ? ch : cw;
    const double main_gap = len0(c, row ? CG : RG, main_size), cross_gap = len0(c, row ? RG : CG, cross_size);
    auto raw = [&](const Box *x, int id) { const CValue &v = V(x, id); return v.type == CValue::Raw ? v.raw : v.kw; };
    struct It {
        Box *k; double base = 0, hyp = 0, minm = 0, maxm = 1e18, target = 0, grow = 0, shrink = 1;
        double mpad = 0, cpad = 0, mm0 = 0, mm1 = 0, cm0 = 0, cm1 = 0;   // main / cross padding+border, margins (start, end)
        bool ma0 = false, ma1 = false, ca0 = false, ca1 = false, frozen = false;
        double cross = 0, cross_hyp = 0, pos_main = 0, pos_cross = 0, baseline = -1;
        std::string align;
    };
    std::vector<It> items;
    std::vector<Box *> out_of_flow;
    for (Box *k : c->kids) {
        if (k->el && (kw(k, i.position) == "absolute" || kw(k, i.position) == "fixed")) { out_of_flow.push_back(k); continue; }
        items.push_back(It{k});
    }
    std::stable_sort(items.begin(), items.end(), [&](const It &a, const It &b2) { return V(a.k, ORD).num < V(b2.k, ORD).num; });
    // ---- 9.2 - 9.3: flex base sizes and hypothetical main sizes
    for (auto &it : items) {
        Box *k = it.k;
        k->force_w = k->force_h = -1;
        resolve_edges(k, cw);
        const bool anon = !k->el;
        const bool bbox = !anon && kw(k, i.boxsizing) == "border-box";
        const double hpad = k->p[1] + k->p[3] + k->b[1] + k->b[3], vpad = k->p[0] + k->p[2] + k->b[0] + k->b[2];
        it.mpad = row ? hpad : vpad; it.cpad = row ? vpad : hpad;
        const int m0 = row ? (rtl ? i.mr : i.ml) : i.mt, m1 = row ? (rtl ? i.ml : i.mr) : i.mb, c0 = row ? i.mt : i.ml, c1 = row ? i.mb : i.mr;
        auto mval = [&](int id) { return anon ? 0.0 : len0(k, id, cw); };   // anonymous items have no margins
        auto mauto = [&](int id) { return !anon && V(k, id).type == CValue::Keyword; };
        it.mm0 = mval(m0); it.mm1 = mval(m1); it.cm0 = mval(c0); it.cm1 = mval(c1);
        it.ma0 = mauto(m0); it.ma1 = mauto(m1); it.ca0 = mauto(c0); it.ca1 = mauto(c1);
        it.grow = anon ? 0 : V(k, FG).num; it.shrink = anon ? 1 : V(k, FS).num;
        const int msize = row ? i.width : i.height, csize = row ? i.height : i.width;
        const int mmin = row ? i.minw : i.minh, mmax = row ? i.maxw : i.maxh;
        auto to_content = [&](double v, double pad) { return bbox ? std::max(0.0, v - pad) : v; };
        // the cross size the item will have, for content-based main sizes of columns
        double cross_for_content = row ? kNaN : [&]{ double w = anon ? kNaN : len(k, i.width, cw); if (defined(w)) return to_content(w, hpad); return std::max(0.0, cw - it.cm0 - it.cm1 - hpad); }();
        auto content_main = [&]() { return row ? max_content(k) : item_height(k, cross_for_content); };
        double basis = kNaN;
        const CValue &fb = V(k, FB);
        if (!anon && fb.type == CValue::Length) { const double v = len(k, FB, main_size); if (defined(v)) basis = to_content(v, it.mpad); }
        if (!defined(basis) && !anon && (fb.type != CValue::Keyword || fb.kw == "auto")) { const double v = len(k, msize, main_size); if (defined(v)) basis = to_content(v, it.mpad); }
        if (!defined(basis)) basis = content_main();
        it.base = basis;
        // min / max main sizes, with the automatic minimum size of flex items (4.5)
        double mx = anon ? kNaN : len(k, mmax, main_size); if (defined(mx)) it.maxm = to_content(mx, it.mpad);
        const CValue &mn = V(k, mmin);
        if (!anon && mn.type == CValue::Length) { const double v = len(k, mmin, main_size); it.minm = defined(v) ? to_content(v, it.mpad) : 0; }
        else {
            const std::string ov = kw(k, row ? i.overflowx : i.overflowy);
            if (!anon && ov != "visible" && ov != "clip") it.minm = 0;
            else {
                double content_sugg = row ? min_content(k) : content_main();
                const double spec = anon ? kNaN : len(k, msize, main_size);
                if (defined(spec)) content_sugg = std::min(content_sugg, to_content(spec, it.mpad));
                it.minm = std::min(content_sugg, it.maxm);
            }
        }
        it.hyp = std::max(it.minm, std::min(it.maxm, basis));
        (void)csize;
    }
    // ---- 9.3: lines
    std::vector<std::pair<size_t, size_t>> lines;
    {
        const bool single = wrap == "nowrap" || !defined(main_size);
        size_t start = 0; double used = 0;
        for (size_t k = 0; k < items.size(); ++k) {
            const double outer = items[k].hyp + items[k].mpad + items[k].mm0 + items[k].mm1;
            if (!single && k > start && used + main_gap + outer > main_size + 0.001) { lines.push_back({start, k}); start = k; used = 0; }
            used += (k > start ? main_gap : 0) + outer;
        }
        if (start < items.size() || items.empty()) lines.push_back({start, items.size()});
    }
    // ---- 9.7: resolving flexible lengths, per line
    for (auto &ln : lines) {
        const size_t a = ln.first, e = ln.second;
        if (a == e) continue;
        if (!defined(main_size)) { for (size_t k = a; k < e; ++k) items[k].target = items[k].hyp; continue; }
        const double gaps = main_gap * static_cast<double>(e - a - 1);
        double sum_hyp = gaps; for (size_t k = a; k < e; ++k) sum_hyp += items[k].hyp + items[k].mpad + items[k].mm0 + items[k].mm1;
        const bool growing = sum_hyp < main_size;
        for (size_t k = a; k < e; ++k) {
            It &it = items[k]; it.frozen = false; it.target = it.base;
            const double f = growing ? it.grow : it.shrink;
            if (f == 0 || (growing && it.base > it.hyp) || (!growing && it.base < it.hyp)) { it.frozen = true; it.target = it.hyp; }
        }
        auto outer_t = [&](const It &it, double v) { return v + it.mpad + it.mm0 + it.mm1; };
        double initial_free = main_size - gaps; for (size_t k = a; k < e; ++k) initial_free -= outer_t(items[k], items[k].frozen ? items[k].target : items[k].base);
        for (int guard = 0; guard < 64; ++guard) {
            bool all = true; for (size_t k = a; k < e; ++k) if (!items[k].frozen) all = false;
            if (all) break;
            double free = main_size - gaps, sumf = 0;
            for (size_t k = a; k < e; ++k) { free -= outer_t(items[k], items[k].frozen ? items[k].target : items[k].base); if (!items[k].frozen) sumf += growing ? items[k].grow : items[k].shrink; }
            if (sumf < 1) { const double cand = initial_free * sumf; if (std::fabs(cand) < std::fabs(free)) free = cand; }
            if (free != 0) {
                if (growing) { for (size_t k = a; k < e; ++k) if (!items[k].frozen) items[k].target = items[k].base + free * items[k].grow / sumf; }
                else {
                    double sumsc = 0; for (size_t k = a; k < e; ++k) if (!items[k].frozen) sumsc += items[k].shrink * items[k].base;
                    for (size_t k = a; k < e; ++k) if (!items[k].frozen) items[k].target = sumsc > 0 ? items[k].base - std::fabs(free) * items[k].shrink * items[k].base / sumsc : items[k].base;
                }
            } else for (size_t k = a; k < e; ++k) if (!items[k].frozen) items[k].target = items[k].base;
            double total = 0;
            std::vector<double> viol(items.size(), 0);
            for (size_t k = a; k < e; ++k) {
                It &it = items[k]; if (it.frozen) continue;
                const double clamped = std::max(std::max(0.0, it.minm), std::min(it.maxm, it.target));
                viol[k] = clamped - it.target; total += viol[k]; it.target = clamped;
            }
            for (size_t k = a; k < e; ++k) {
                It &it = items[k]; if (it.frozen) continue;
                if (total == 0 || (total > 0 && viol[k] > 0) || (total < 0 && viol[k] < 0)) it.frozen = true;
            }
        }
    }
    // ---- 9.4: cross sizes
    auto self_align = [&](const It &it) {
        std::string as = it.k->el ? raw(it.k, AS) : std::string("auto");
        if (as == "auto") as = raw(c, AI);
        if (as == "normal") as = "stretch";
        return as;
    };
    for (auto &it : items) {
        Box *k = it.k; const bool anon = !k->el;
        it.align = self_align(it);
        const bool bbox = !anon && kw(k, i.boxsizing) == "border-box";
        const int csize = row ? i.height : i.width;
        double spec = anon ? kNaN : len(k, csize, row ? ch : cw);
        if (defined(spec) && bbox) spec = std::max(0.0, spec - it.cpad);
        if (row) it.cross_hyp = defined(spec) ? spec : item_height(k, it.target);
        else {
            if (defined(spec)) it.cross_hyp = spec;
            else if (it.align == "stretch" && !it.ca0 && !it.ca1) it.cross_hyp = std::max(0.0, cw - it.cm0 - it.cm1 - it.cpad);
            else it.cross_hyp = std::min(max_content(k), std::max(0.0, cw - it.cm0 - it.cm1 - it.cpad));
        }
        double mn = anon ? kNaN : len(k, row ? i.minh : i.minw, row ? ch : cw), mx = anon ? kNaN : len(k, row ? i.maxh : i.maxw, row ? ch : cw);
        if (defined(mx)) it.cross_hyp = std::min(it.cross_hyp, bbox ? mx - it.cpad : mx);
        if (defined(mn)) it.cross_hyp = std::max(it.cross_hyp, bbox ? mn - it.cpad : mn);
        it.cross = it.cross_hyp;
        // the baseline for baseline alignment (row): lay the item out once to know it
        if (row && (it.align == "baseline" || it.align == "first baseline")) { k->force_w = it.target; k->force_h = -1; block(k, 0, cw, ch, 0); it.baseline = k->baseline >= 0 ? k->baseline + it.cm0 : k->rect.h + it.cm0; }
    }
    if (getenv("PPE_FLEX_DEBUG") && c->el && c->el->attr("id") && *c->el->attr("id") == getenv("PPE_FLEX_DEBUG"))
        for (auto &it : items) fprintf(stderr, "item %s kind %d: base %.2f hyp %.2f target %.2f cross_hyp %.2f cpad %.2f cm %.2f/%.2f kids %zu\n", it.k->el ? it.k->el->local_name.c_str() : "(anon)", (int)it.k->kind, it.base, it.hyp, it.target, it.cross_hyp, it.cpad, it.cm0, it.cm1, it.k->kids.size());
    std::vector<double> line_cross(lines.size(), 0);
    const bool single_line = wrap == "nowrap";
    for (size_t l = 0; l < lines.size(); ++l) {
        double mx = 0, maxbl = 0, maxbelow = 0;
        for (size_t k = lines[l].first; k < lines[l].second; ++k) {
            const It &it = items[k];
            const double outer = it.cross_hyp + it.cpad + it.cm0 + it.cm1;
            if (row && it.baseline >= 0) { maxbl = std::max(maxbl, it.baseline); maxbelow = std::max(maxbelow, outer - it.baseline); }
            else mx = std::max(mx, outer);
        }
        line_cross[l] = std::max(mx, maxbl + maxbelow);
        if (single_line && defined(cross_size)) line_cross[l] = cross_size;
    }
    // ---- 9.4 step 15 / 9.6: align-content distributes the container's extra cross space among the lines
    double content_cross = 0; for (double x : line_cross) content_cross += x; content_cross += cross_gap * static_cast<double>(lines.size() > 0 ? lines.size() - 1 : 0);
    std::vector<double> line_pos(lines.size(), 0);
    {
        const double container_cross = defined(cross_size) ? cross_size : content_cross;
        double free = container_cross - content_cross;
        std::string ac = raw(c, AC);
        if (single_line) ac = "flex-start";
        if (ac == "normal") ac = "stretch";
        const size_t n = lines.size();
        double off = 0, between = cross_gap;
        if (free > 0 && ac == "stretch") { for (double &x : line_cross) x += free / static_cast<double>(n); }
        else if (ac == "flex-end" || ac == "end") off = free;
        else if (ac == "center") off = free / 2;
        else if (ac == "space-between" && n > 1 && free > 0) between += free / static_cast<double>(n - 1);
        else if (ac == "space-around" && free > 0) { between += free / static_cast<double>(n); off = free / static_cast<double>(n) / 2; }
        else if (ac == "space-evenly" && free > 0) { between += free / static_cast<double>(n + 1); off = free / static_cast<double>(n + 1); }
        double p = off;
        for (size_t l = 0; l < n; ++l) { line_pos[l] = p; p += line_cross[l] + between; }
        if (wrap == "wrap-reverse") for (size_t l = 0; l < n; ++l) line_pos[l] = container_cross - line_pos[l] - line_cross[l];
        content_cross = defined(cross_size) ? cross_size : content_cross;
    }
    // ---- 9.4 step 11 (stretch) and 9.6 (cross-axis alignment); 9.5 (main-axis alignment)
    double main_extent = 0;
    for (size_t l = 0; l < lines.size(); ++l) {
        const size_t a = lines[l].first, e = lines[l].second;
        double used = main_gap * static_cast<double>(e > a ? e - a - 1 : 0);
        int autos = 0;
        for (size_t k = a; k < e; ++k) { used += items[k].target + items[k].mpad + items[k].mm0 + items[k].mm1; autos += items[k].ma0 + items[k].ma1; }
        const double avail = defined(main_size) ? main_size : used;
        double free = avail - used;
        double off = 0, between = main_gap, auto_m = 0;
        std::string jc = raw(c, JC);
        if (autos > 0 && free > 0) auto_m = free / autos;
        else if (autos == 0) {
            const size_t n = e - a;
            if (jc == "flex-end" || jc == "end" || (jc == "right" && !rtl) || (jc == "left" && rtl)) off = free;
            else if (jc == "center") off = free / 2;
            else if (jc == "space-between") { if (n > 1 && free > 0) between += free / static_cast<double>(n - 1); }
            else if (jc == "space-around") { if (free > 0) { between += free / static_cast<double>(n); off = free / static_cast<double>(n) / 2; } else off = free / 2; }
            else if (jc == "space-evenly") { if (free > 0) { between += free / static_cast<double>(n + 1); off = free / static_cast<double>(n + 1); } else off = free / 2; }
        }
        double p = off;
        for (size_t k = a; k < e; ++k) {
            It &it = items[k];
            if (it.ma0) it.mm0 = auto_m; if (it.ma1) it.mm1 = auto_m;
            it.pos_main = p + it.mm0;
            p += it.mm0 + it.target + it.mpad + it.mm1 + between;
            // cross axis
            const double lc = line_cross[l];
            double outer = it.cross + it.cpad + it.cm0 + it.cm1;
            std::string al = it.align;
            if (al == "stretch" && !it.ca0 && !it.ca1) {
                const Box *k2 = it.k; const bool anon = !k2->el;
                const double spec = anon ? kNaN : len(k2, row ? i.height : i.width, row ? ch : cw);
                if (!defined(spec)) { it.cross = std::max(0.0, lc - it.cpad - it.cm0 - it.cm1);
                    double mx = anon ? kNaN : len(k2, row ? i.maxh : i.maxw, row ? ch : cw), mn = anon ? kNaN : len(k2, row ? i.minh : i.minw, row ? ch : cw);
                    if (defined(mx)) it.cross = std::min(it.cross, mx); if (defined(mn)) it.cross = std::max(it.cross, mn);
                    outer = it.cross + it.cpad + it.cm0 + it.cm1; }
            }
            double cfree = lc - outer, coff = 0;
            if (it.ca0 && it.ca1) coff = std::max(0.0, cfree) / 2;
            else if (it.ca0) coff = std::max(0.0, cfree);
            else if (it.ca1) coff = 0;
            else if (al == "flex-end" || al == "end" || al == "self-end") coff = cfree;
            else if (al == "center") coff = cfree / 2;
            else if ((al == "baseline" || al == "first baseline") && row) {
                double maxbl = 0; for (size_t q = a; q < e; ++q) if (items[q].baseline >= 0) maxbl = std::max(maxbl, items[q].baseline);
                coff = maxbl - it.baseline;
            }
            if (wrap == "wrap-reverse" && al != "center" && al != "stretch") coff = cfree - coff;
            it.pos_cross = line_pos[l] + coff + it.cm0;
        }
        main_extent = std::max(main_extent, p - between);
    }
    // place: a final layout of each item with its used sizes
    const double main_len = defined(main_size) ? main_size : main_extent;
    bool first_baseline = true;
    for (auto &it : items) {
        Box *k = it.k;
        double mpos = reverse ? main_len - it.pos_main - (it.target + it.mpad) : it.pos_main;
        if (row && rtl) mpos = main_len - mpos - (it.target + it.mpad);
        if (row) { k->force_w = it.target; k->force_h = it.cross; }
        else { k->force_w = it.cross; k->force_h = it.target; }
        block(k, 0, cw, ch, 0);
        const double bx = row ? cx + mpos : cx + it.pos_cross, by = row ? cy + it.pos_cross : cy + mpos;
        translate(k, bx - k->rect.x, by - k->rect.y);
        if (first_baseline) { baseline = k->baseline >= 0 ? k->rect.y + k->baseline : -1; first_baseline = false; }
        k->force_w = k->force_h = -1;
    }
    for (Box *k : out_of_flow) { k->rect = Rect{cx, cy, 0, 0}; k->sx = cx; k->sy = cy; abs_boxes.push_back(k); }
    if (row) return content_cross;
    return defined(main_size) ? main_size : main_extent;
}
} // namespace

// ---------------------------------------------------------------- CSS Grid (Grid Layout 1 / 2)
namespace {
// a track's sizing function: min and max kinds - 'f' fixed px, 'p' percentage, 'r' fr (max only), 'a' auto,
// 'n' min-content, 'x' max-content, 'c' fit-content(limit)
struct TrackSize { char mink = 'a', maxk = 'a'; double minv = 0, maxv = 0, minpx = 0, maxpx = 0; };   // 'p': v% + px
struct TrackList {
    std::vector<TrackSize> tracks;
    std::vector<std::vector<std::string>> names{{}};    // names[i]: the names of line i
    bool none = true;
    int auto_at = -1; bool auto_fit = false;           // repeat(auto-fill / auto-fit, ...) inserted at track index auto_at
    std::vector<TrackSize> rep; std::vector<std::vector<std::string>> rep_names;
};
CVList parse_raw(const std::string &t) { const std::u32string s = decode_utf8(t); Parser p(tokenize(s)); return p.parse_component_value_list(); }
thread_local double g_breadth_px = 0;   // the px part of a percentage breadth (calc(% + px)), set by breadth()
bool breadth(const ComponentValue &cv, const UnitContext &u, char &k, double &v) {
    g_breadth_px = 0;
    if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Ident) {
        std::string id = cv.token.value; for (auto &ch : id) ch = static_cast<char>(tolower(ch));
        if (id == "auto") { k = 'a'; return true; } if (id == "min-content") { k = 'n'; return true; } if (id == "max-content") { k = 'x'; return true; }
        return false;
    }
    if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Dimension) { std::string un = cv.token.unit; for (auto &ch : un) ch = static_cast<char>(tolower(ch)); if (un == "fr") { k = 'r'; v = cv.token.num; return v >= 0; } }
    NumericValue n; LengthPct l;
    if (!parse_numeric(cv, n, PctAs::Length) || !compute_length(n, u, l)) return false;
    if (l.has_pct || l.tree) { k = 'p'; v = l.pct; g_breadth_px = l.px; return true; }   // calc(% + px): both parts kept
    k = 'f'; v = std::max(0.0, l.px); return true;
}
bool track_size(const ComponentValue &cv, const UnitContext &u, TrackSize &t) {
    if (cv.kind == ComponentValue::Func) {
        std::string fn = cv.token.value; for (auto &ch : fn) ch = static_cast<char>(tolower(ch));
        std::vector<const ComponentValue *> args; for (auto &x : cv.values) if (!(x.kind == ComponentValue::Preserved && (x.token.type == Token::Whitespace || x.token.type == Token::Comma))) args.push_back(&x);
        if (fn == "minmax" && args.size() == 2) {
            if (!breadth(*args[0], u, t.mink, t.minv)) return false; t.minpx = g_breadth_px;
            if (!breadth(*args[1], u, t.maxk, t.maxv)) return false; t.maxpx = g_breadth_px;
            if (t.mink == 'r') return false;
            return true;
        }
        if (fn == "fit-content" && args.size() == 1) { char k; double v; if (!breadth(*args[0], u, k, v) || (k != 'f' && k != 'p')) return false; t.mink = 'a'; t.maxk = 'c'; t.maxv = k == 'f' ? v : -v; return true; }
        if (fn != "repeat") { char k; double v; if (!breadth(cv, u, k, v)) return false; t.mink = t.maxk = k; t.minv = t.maxv = v; t.minpx = t.maxpx = g_breadth_px; if (k == 'r') { t.mink = 'a'; } return true; }
        return false;
    }
    char k; double v;
    if (!breadth(cv, u, k, v)) return false;
    t.minpx = t.maxpx = g_breadth_px;
    t.maxk = k; t.maxv = v;
    t.mink = k == 'r' ? 'a' : k; t.minv = k == 'r' ? 0 : v;
    return true;
}
void parse_tracks(const std::string &raw, const UnitContext &u, TrackList &out) {
    out = TrackList();
    CVList v = parse_raw(raw);
    bool any = false;
    std::function<void(const CVList &, std::vector<TrackSize> &, std::vector<std::vector<std::string>> &)> list =
        [&](const CVList &l, std::vector<TrackSize> &tr, std::vector<std::vector<std::string>> &nm) {
        for (const auto &cv : l) {
            if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace) continue;
            if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Ident) { std::string id = cv.token.value; for (auto &ch : id) ch = static_cast<char>(tolower(ch)); if (id == "none" && tr.empty()) return; }
            if (cv.kind == ComponentValue::Block && cv.token.type == Token::LBracket) { for (auto &x : cv.values) if (x.kind == ComponentValue::Preserved && x.token.type == Token::Ident) nm.back().push_back(x.token.value); continue; }
            if (cv.kind == ComponentValue::Func) {
                std::string fn = cv.token.value; for (auto &ch : fn) ch = static_cast<char>(tolower(ch));
                if (fn == "repeat") {
                    // repeat( <count> , <tracks> )
                    CVList cnt, body; bool comma = false;
                    for (auto &x : cv.values) { if (!comma && x.kind == ComponentValue::Preserved && x.token.type == Token::Comma) { comma = true; continue; } (comma ? body : cnt).push_back(x); }
                    std::string c; for (auto &x : cnt) if (!(x.kind == ComponentValue::Preserved && x.token.type == Token::Whitespace)) { c = x.token.type == Token::Number ? std::to_string(static_cast<long>(x.token.num)) : x.token.value; }
                    for (auto &ch : c) ch = static_cast<char>(tolower(ch));
                    std::vector<TrackSize> rt; std::vector<std::vector<std::string>> rn{{}};
                    list(body, rt, rn);
                    if (c == "auto-fill" || c == "auto-fit") {
                        out.auto_at = static_cast<int>(tr.size()); out.auto_fit = c == "auto-fit"; out.rep = rt; out.rep_names = rn;
                        // a placeholder: the repetitions are inserted once the available size is known
                        continue;
                    }
                    const long n = std::max(1L, std::atol(c.c_str()));
                    for (long r = 0; r < n; ++r) {
                        for (auto &x : rn[0]) nm.back().push_back(x);
                        for (size_t q = 0; q < rt.size(); ++q) { tr.push_back(rt[q]); nm.push_back(rn[q + 1]); }
                    }
                    any = true;
                    continue;
                }
            }
            TrackSize t; if (track_size(cv, u, t)) { tr.push_back(t); nm.push_back({}); any = true; }
        }
    };
    list(v, out.tracks, out.names);
    out.none = !any && out.auto_at < 0;
}
struct LineRef { bool is_auto = true, span = false; long n = 0; std::string name; };
LineRef parse_line(const std::string &raw) {
    LineRef r;
    CVList v = parse_raw(raw);
    for (const auto &cv : v) {
        if (cv.kind != ComponentValue::Preserved) continue;
        const Token &t = cv.token;
        if (t.type == Token::Ident) { std::string id = t.value; for (auto &ch : id) ch = static_cast<char>(tolower(ch)); if (id == "auto") continue; if (id == "span") { r.span = true; r.is_auto = false; continue; } r.name = t.value; r.is_auto = false; }
        else if (t.type == Token::Number) { r.n = static_cast<long>(t.num); r.is_auto = false; }
    }
    if (r.span && r.n == 0) r.n = 1;
    return r;
}
struct Area { long r0, r1, c0, c1; };
void parse_areas(const std::string &raw, std::map<std::string, Area> &areas, long &rows, long &cols) {
    rows = cols = 0;
    CVList v = parse_raw(raw);
    long r = 0;
    for (const auto &cv : v) {
        if (!(cv.kind == ComponentValue::Preserved && cv.token.type == Token::String)) continue;
        std::vector<std::string> cells; std::string cur;
        for (char ch : cv.token.value) { if (ch == ' ' || ch == '\t' || ch == '\n') { if (!cur.empty()) cells.push_back(cur), cur.clear(); } else cur += ch; }
        if (!cur.empty()) cells.push_back(cur);
        for (long c = 0; c < static_cast<long>(cells.size()); ++c) {
            const std::string &n = cells[static_cast<size_t>(c)];
            if (n.find_first_not_of('.') == std::string::npos) continue;
            auto it = areas.find(n);
            if (it == areas.end()) areas[n] = {r, r + 1, c, c + 1};
            else { it->second.r1 = std::max(it->second.r1, r + 1); it->second.c1 = std::max(it->second.c1, c + 1); }
        }
        cols = std::max(cols, static_cast<long>(cells.size()));
        ++r;
    }
    rows = r;
}
} // namespace

double Layout::grid_max_content(Box *b) {
    // the sum of the columns sized under a max-content constraint
    double save = 0; (void)save;
    Box probe = *b; (void)probe;
    double base = 0;
    double bl = -1;
    // lay out with an "infinite" width, then the used column extent is the max-content width
    const double w = 1e7;
    const double h = grid(b, 0, w, kNaN, 0, bl);
    (void)h;
    base = b->force_w;   // grid() leaves the used column extent here when probed
    return base;
}
double Layout::grid(Box *c, double cx, double cw, double ch, double cy, double &baseline) {
    static const int GTC = prop_id("grid-template-columns"), GTR = prop_id("grid-template-rows"), GTA = prop_id("grid-template-areas"),
        GAF = prop_id("grid-auto-flow"), GAC = prop_id("grid-auto-columns"), GAR = prop_id("grid-auto-rows"),
        GRS = prop_id("grid-row-start"), GRE = prop_id("grid-row-end"), GCS = prop_id("grid-column-start"), GCE = prop_id("grid-column-end"),
        JC = prop_id("justify-content"), AC = prop_id("align-content"), JI = prop_id("justify-items"), AI = prop_id("align-items"),
        JS = prop_id("justify-self"), AS = prop_id("align-self"), RG = prop_id("row-gap"), CG = prop_id("column-gap");
    const Ids &i = I();
    auto raw = [&](const Box *x, int id) { const CValue &v = V(x, id); return v.type == CValue::Raw ? v.raw : v.kw; };
    UnitContext u; u.font_size = V(c, i.fontsize).len.px; u.vw = vw; u.vh = vh;
    const bool probing = cw >= 1e6;   // max-content probe from grid_max_content
    const double col_gap = len0(c, CG, probing ? kNaN : cw), row_gap = len0(c, RG, ch);
    TrackList cols, rows;
    parse_tracks(raw(c, GTC), u, cols); parse_tracks(raw(c, GTR), u, rows);
    std::map<std::string, Area> areas; long area_rows = 0, area_cols = 0;
    { const std::string a = raw(c, GTA); if (a != "none") parse_areas(a, areas, area_rows, area_cols); }
    // repeat(auto-fill / auto-fit): as many repetitions as fit (at least one)
    auto expand_auto = [&](TrackList &tl, double avail, double gap) {
        if (tl.auto_at < 0) return 0L;
        double fixed_rest = 0; for (auto &t : tl.tracks) fixed_rest += (t.maxk == 'f' ? t.maxv : t.mink == 'f' ? t.minv : 0) + gap;
        double one = 0; for (auto &t : tl.rep) { double s = t.maxk == 'f' ? t.maxv : t.mink == 'f' ? t.minv : (t.maxk == 'p' && defined(avail)) ? t.maxv * avail / 100 + t.maxpx : 0; one += s + gap; }
        long n = 1;
        if (defined(avail) && one > 0) n = std::max(1L, static_cast<long>(std::floor((avail - fixed_rest + gap) / one)));
        std::vector<TrackSize> nt(tl.tracks.begin(), tl.tracks.begin() + tl.auto_at);
        std::vector<std::vector<std::string>> nn(tl.names.begin(), tl.names.begin() + tl.auto_at + 1);
        for (long r = 0; r < n; ++r) { for (auto &x : tl.rep_names[0]) nn.back().push_back(x); for (size_t q = 0; q < tl.rep.size(); ++q) { nt.push_back(tl.rep[q]); nn.push_back(tl.rep_names[q + 1]); } }
        for (size_t q = static_cast<size_t>(tl.auto_at); q < tl.tracks.size(); ++q) { nt.push_back(tl.tracks[q]); nn.push_back(tl.names[q + 1]); }
        for (auto &x : tl.names[static_cast<size_t>(tl.auto_at)]) (void)x;
        tl.tracks = nt; tl.names = nn; tl.none = false;
        return n * static_cast<long>(tl.rep.size());
    };
    const long auto_cols_count = expand_auto(cols, probing ? kNaN : cw, col_gap);
    expand_auto(rows, ch, row_gap);
    // the explicit grid
    long E_cols = std::max<long>(static_cast<long>(cols.tracks.size()), area_cols), E_rows = std::max<long>(static_cast<long>(rows.tracks.size()), area_rows);
    // line names, including the implicit ones from the areas
    auto names_of = [&](const TrackList &tl, long E, bool row_axis) {
        std::vector<std::vector<std::string>> nm(static_cast<size_t>(E + 1));
        for (size_t q = 0; q < tl.names.size() && q < nm.size(); ++q) nm[q] = tl.names[q];
        for (auto &a : areas) { const long s0 = row_axis ? a.second.r0 : a.second.c0, s1 = row_axis ? a.second.r1 : a.second.c1;
            if (s0 <= E) nm[static_cast<size_t>(s0)].push_back(a.first + "-start"); if (s1 <= E) nm[static_cast<size_t>(s1)].push_back(a.first + "-end"); }
        return nm;
    };
    const auto col_names = names_of(cols, E_cols, false), row_names = names_of(rows, E_rows, true);
    // resolve a line reference to a 0-based line (INT_MIN: auto / unresolved)
    const long NONE = -1000000;
    auto line_of = [&](const LineRef &r, const std::vector<std::vector<std::string>> &nm, long E, bool is_end) -> long {
        if (r.is_auto || r.span) return NONE;
        if (!r.name.empty()) {
            const std::string suffixed = r.name + (is_end ? "-end" : "-start");
            std::vector<long> hits, hits_plain;
            for (long q = 0; q < static_cast<long>(nm.size()); ++q) for (auto &x : nm[static_cast<size_t>(q)]) { if (x == suffixed) hits.push_back(q); if (x == r.name) hits_plain.push_back(q); }
            if (r.n == 0) { if (!hits.empty()) return hits[0]; if (!hits_plain.empty()) return hits_plain[0]; return NONE; }
            const auto &h = !hits_plain.empty() ? hits_plain : hits;
            if (h.empty()) return NONE;
            if (r.n > 0) return h[static_cast<size_t>(std::min<long>(r.n, static_cast<long>(h.size()))) - 1];
            return h[static_cast<size_t>(std::max<long>(0, static_cast<long>(h.size()) + r.n))];
        }
        if (r.n > 0) return r.n - 1;
        if (r.n < 0) return E + 1 + r.n;
        return NONE;
    };
    struct GI { Box *k; long r0 = NONE, r1 = NONE, c0 = NONE, c1 = NONE; long rspan = 1, cspan = 1; };
    std::vector<GI> items; std::vector<Box *> out_of_flow;
    for (Box *k : c->kids) {
        if (k->el && (kw(k, i.position) == "absolute" || kw(k, i.position) == "fixed")) { out_of_flow.push_back(k); continue; }
        GI g; g.k = k;
        if (k->el) {
            auto axis = [&](int s_id, int e_id, const std::vector<std::vector<std::string>> &nm, long E, long &a0, long &a1, long &span) {
                LineRef s = parse_line(raw(k, s_id)), e = parse_line(raw(k, e_id));
                // a lone custom ident matching an area
                long ls = line_of(s, nm, E, false), le = line_of(e, nm, E, true);
                if (ls != NONE && le != NONE) { if (le < ls) std::swap(ls, le); if (le == ls) le = ls + 1; a0 = ls; a1 = le; span = le - ls; return; }
                if (ls != NONE) { span = e.span ? e.n : 1; a0 = ls; a1 = ls + span; return; }
                if (le != NONE) { span = s.span ? s.n : 1; a0 = le - span; a1 = le; return; }
                span = s.span ? s.n : e.span ? e.n : 1;
            };
            axis(GRS, GRE, row_names, E_rows, g.r0, g.r1, g.rspan);
            axis(GCS, GCE, col_names, E_cols, g.c0, g.c1, g.cspan);
        }
        items.push_back(g);
    }
    // ---- placement (8.5)
    std::string flow = raw(c, GAF); for (auto &ch : flow) ch = static_cast<char>(tolower(ch));
    const bool col_flow = flow.find("column") != std::string::npos, dense = flow.find("dense") != std::string::npos;
    // negative implicit lines: shift everything so the smallest line is 0
    long min_r = 0, min_c = 0;
    for (auto &g : items) { if (g.r0 != NONE) min_r = std::min(min_r, g.r0); if (g.c0 != NONE) min_c = std::min(min_c, g.c0); }
    for (auto &g : items) { if (g.r0 != NONE) { g.r0 -= min_r; g.r1 -= min_r; } if (g.c0 != NONE) { g.c0 -= min_c; g.c1 -= min_c; } }
    const long off_r = -min_r, off_c = -min_c;
    // work in "major" (the flow direction's cross axis is the one that grows): for row flow, rows grow
    long ncols = E_cols + off_c, nrows = E_rows + off_r;
    for (auto &g : items) { if (g.c1 != NONE) ncols = std::max(ncols, g.c1); if (g.r1 != NONE) nrows = std::max(nrows, g.r1); ncols = std::max(ncols, g.cspan); nrows = std::max(nrows, g.rspan); }
    std::vector<std::vector<char>> occ;
    auto ensure = [&](long r, long cc) { while (static_cast<long>(occ.size()) < r) occ.emplace_back(static_cast<size_t>(std::max(ncols, cc)), 0); for (auto &row : occ) if (static_cast<long>(row.size()) < cc) row.resize(static_cast<size_t>(cc), 0); };
    auto fits = [&](long r0, long c0, long rs, long cs) { ensure(r0 + rs, c0 + cs); for (long r = r0; r < r0 + rs; ++r) for (long q = c0; q < c0 + cs; ++q) if (occ[static_cast<size_t>(r)][static_cast<size_t>(q)]) return false; return true; };
    auto mark = [&](GI &g) { ensure(g.r1, g.c1); for (long r = g.r0; r < g.r1; ++r) for (long q = g.c0; q < g.c1; ++q) occ[static_cast<size_t>(r)][static_cast<size_t>(q)] = 1; nrows = std::max(nrows, g.r1); ncols = std::max(ncols, g.c1); };
    if (col_flow) {   // the same algorithm with the axes swapped
        for (auto &g : items) { std::swap(g.r0, g.c0); std::swap(g.r1, g.c1); std::swap(g.rspan, g.cspan); }
        std::swap(ncols, nrows);
    }
    for (auto &g : items) if (g.r0 != NONE && g.c0 != NONE) mark(g);
    {   // items locked to a row (definite row, auto column)
        std::map<long, long> cursor;
        for (auto &g : items) {
            if (!(g.r0 != NONE && g.c0 == NONE)) continue;
            long q = dense ? 0 : cursor[g.r0];
            while (!fits(g.r0, q, g.r1 - g.r0, g.cspan)) ++q;
            g.c0 = q; g.c1 = q + g.cspan; mark(g);
            cursor[g.r0] = g.c1;
        }
    }
    {   // the rest: the auto-placement cursor
        long cr = 0, cc = 0;
        for (auto &g : items) {
            if (g.r0 != NONE && g.c0 != NONE) continue;
            if (dense) { cr = 0; cc = 0; }
            if (g.c0 != NONE) {   // definite column
                if (g.c0 < cc) ++cr;
                cc = g.c0;
                while (!fits(cr, cc, g.rspan, g.c1 - g.c0)) ++cr;
                g.r0 = cr; g.r1 = cr + g.rspan; mark(g);
            } else {
                for (;;) {
                    if (cc + g.cspan > ncols) { cc = 0; ++cr; continue; }
                    if (fits(cr, cc, g.rspan, g.cspan)) break;
                    ++cc;
                }
                g.r0 = cr; g.r1 = cr + g.rspan; g.c0 = cc; g.c1 = cc + g.cspan; mark(g);
                cc = g.c1;
            }
        }
    }
    if (col_flow) { for (auto &g : items) { std::swap(g.r0, g.c0); std::swap(g.r1, g.c1); std::swap(g.rspan, g.cspan); } std::swap(ncols, nrows); }
    for (auto &g : items) { ncols = std::max(ncols, g.c1); nrows = std::max(nrows, g.r1); }
    // ---- the tracks (explicit, then implicit from grid-auto-*)
    auto all_tracks = [&](const TrackList &tl, long n, long off, int auto_id) {
        TrackList al; parse_tracks(raw(c, auto_id), u, al);
        if (al.tracks.empty()) al.tracks.push_back(TrackSize());
        std::vector<TrackSize> out;
        for (long q = 0; q < n; ++q) {
            const long ex = q - off;
            if (ex >= 0 && ex < static_cast<long>(tl.tracks.size())) out.push_back(tl.tracks[static_cast<size_t>(ex)]);
            else {
                const long m = static_cast<long>(al.tracks.size());
                const long idx = ex >= 0 ? (ex - static_cast<long>(tl.tracks.size())) % m : ((ex % m) + m) % m;
                out.push_back(al.tracks[static_cast<size_t>(idx)]);
            }
        }
        return out;
    };
    std::vector<TrackSize> CT = all_tracks(cols, ncols, off_c, GAC), RT = all_tracks(rows, nrows, off_r, GAR);
    // auto-fit: empty repeated tracks collapse
    std::vector<bool> col_collapsed(static_cast<size_t>(ncols), false);
    if (cols.auto_fit && auto_cols_count > 0) {
        for (long q = 0; q < auto_cols_count; ++q) {
            const long t = off_c + cols.auto_at + q; bool used = false;
            for (auto &g : items) if (g.c0 <= t && t < g.c1) used = true;
            if (!used && t < ncols) col_collapsed[static_cast<size_t>(t)] = true;
        }
    }
    // ---- the track sizing algorithm (12)
    auto edges_h = [&](Box *k) { resolve_edges(k, probing ? 0 : cw); return k->m[1] + k->m[3] + k->b[1] + k->b[3] + k->p[1] + k->p[3]; };
    auto edges_v = [&](Box *k) { return k->m[0] + k->m[2] + k->b[0] + k->b[2] + k->p[0] + k->p[2]; };
    auto size_tracks = [&](std::vector<TrackSize> &T, double avail, double gap, const std::vector<bool> *collapsed,
                           std::function<double(GI &, bool)> contrib, bool col_axis) {
        const size_t n = T.size();
        std::vector<double> base(n, 0), gl(n, 0);
        auto fixed_of = [&](char k, double v, double px, double &out) { if (k == 'f') { out = v; return true; } if (k == 'p' && defined(avail)) { out = std::max(0.0, v * avail / 100 + px); return true; } return false; };
        std::vector<char> mink(n), maxk(n);
        for (size_t q = 0; q < n; ++q) {
            TrackSize &t = T[q];
            char mk = t.mink, xk = t.maxk; double mv;
            if (mk == 'p' && !defined(avail)) mk = 'a';
            if (xk == 'p' && !defined(avail)) xk = 'a';
            mink[q] = mk; maxk[q] = xk;
            base[q] = fixed_of(mk, t.minv, t.minpx, mv) ? mv : 0;
            double xv;
            if (fixed_of(xk, t.maxv, t.maxpx, xv)) gl[q] = std::max(xv, base[q]);
            else if (xk == 'r') gl[q] = base[q];
            else gl[q] = 1e18;
            if (collapsed && (*collapsed)[q]) { base[q] = gl[q] = 0; mink[q] = maxk[q] = 'f'; }
        }
        auto spans_flex = [&](long a, long b2) { for (long q = a; q < b2; ++q) if (maxk[static_cast<size_t>(q)] == 'r') return true; return false; };
        // 12.5: intrinsic sizes, single-span items first, then by increasing span
        std::vector<GI *> order; for (auto &g : items) order.push_back(&g);
        std::stable_sort(order.begin(), order.end(), [&](GI *x, GI *y) { return (col_axis ? x->c1 - x->c0 : x->r1 - x->r0) < (col_axis ? y->c1 - y->c0 : y->r1 - y->r0); });
        std::vector<bool> gl_set(n, false);
        for (GI *g : order) {
            const long a = col_axis ? g->c0 : g->r0, b2 = col_axis ? g->c1 : g->r1;
            if (spans_flex(a, b2)) continue;
            const double minc = contrib(*g, false), maxc = contrib(*g, true);
            double gaps = gap * static_cast<double>(b2 - a - 1);
            if (b2 - a == 1) {
                const size_t q = static_cast<size_t>(a);
                if (mink[q] == 'a' || mink[q] == 'n') base[q] = std::max(base[q], minc);
                else if (mink[q] == 'x') base[q] = std::max(base[q], maxc);
                if (maxk[q] == 'n') { gl[q] = gl_set[q] ? std::max(gl[q], minc) : minc; gl_set[q] = true; }
                else if (maxk[q] == 'x' || maxk[q] == 'a') { gl[q] = gl_set[q] ? std::max(gl[q], maxc) : maxc; gl_set[q] = true; }
                else if (maxk[q] == 'c') { double lim = T[q].maxv >= 0 ? T[q].maxv : (defined(avail) ? -T[q].maxv * avail / 100 : 1e18); const double v = std::max(base[q], std::min(lim, maxc)); gl[q] = gl_set[q] ? std::max(gl[q], v) : v; gl_set[q] = true; }
            } else {
                // distribute the extra space to the intrinsic tracks it spans (equally)
                double sum = gaps; std::vector<size_t> intr;
                for (long q = a; q < b2; ++q) { sum += base[static_cast<size_t>(q)]; if (mink[static_cast<size_t>(q)] == 'a' || mink[static_cast<size_t>(q)] == 'n' || mink[static_cast<size_t>(q)] == 'x') intr.push_back(static_cast<size_t>(q)); }
                if (!intr.empty() && minc > sum) { const double extra = (minc - sum) / static_cast<double>(intr.size()); for (size_t q : intr) base[q] += extra; }
                // max-content minimums take the items' max-content contributions
                { double s2 = gaps; std::vector<size_t> xm; for (long q = a; q < b2; ++q) { s2 += base[static_cast<size_t>(q)]; if (mink[static_cast<size_t>(q)] == 'x') xm.push_back(static_cast<size_t>(q)); }
                  if (!xm.empty() && maxc > s2) { const double extra = (maxc - s2) / static_cast<double>(xm.size()); for (size_t q : xm) base[q] += extra; } }
                // growth limits (12.5 steps 3.4 - 3.6): intrinsic maximums take the min-content contributions, then only
                // max-content (and auto) maximums take the max-content contributions
                auto grow_limits = [&](double want, bool max_content_only) {
                    double gsum = gaps; std::vector<size_t> igl;
                    for (long q = a; q < b2; ++q) {
                        const size_t qq = static_cast<size_t>(q);
                        gsum += gl[qq] >= 1e17 ? base[qq] : gl[qq];
                        const char mk = maxk[qq];
                        if (max_content_only ? (mk == 'a' || mk == 'x') : (mk == 'a' || mk == 'x' || mk == 'n' || mk == 'c')) igl.push_back(qq);
                    }
                    if (igl.empty() || want <= gsum) return;
                    const double extra = (want - gsum) / static_cast<double>(igl.size());
                    for (size_t q : igl) { gl[q] = (gl[q] >= 1e17 ? base[q] : gl[q]) + extra; gl_set[q] = true; }
                };
                grow_limits(minc, false);
                grow_limits(maxc, true);
            }
        }
        for (size_t q = 0; q < n; ++q) { if (gl[q] >= 1e17) gl[q] = base[q]; gl[q] = std::max(gl[q], base[q]); }
        double gaps_total = 0; { long vis = 0; for (size_t q = 0; q < n; ++q) if (!(collapsed && (*collapsed)[q])) ++vis; gaps_total = gap * static_cast<double>(std::max(0L, vis - 1)); }
        // 12.6: maximize tracks
        if (defined(avail)) {
            for (int guard = 0; guard < 32; ++guard) {
                double sum = gaps_total; for (double x : base) sum += x;
                double free = avail - sum; if (free <= 0.0001) break;
                std::vector<size_t> grow; for (size_t q = 0; q < n; ++q) if (base[q] < gl[q] - 0.0001 && maxk[q] != 'r') grow.push_back(q);
                if (grow.empty()) break;
                double share = free / static_cast<double>(grow.size());
                for (size_t q : grow) base[q] = std::min(gl[q], base[q] + share);
            }
        } else for (size_t q = 0; q < n; ++q) if (maxk[q] != 'r') base[q] = gl[q];
        // 12.7: expand flexible tracks
        bool any_fr = false; for (size_t q = 0; q < n; ++q) if (maxk[q] == 'r') any_fr = true;
        if (any_fr) {
            double fr = 0;
            if (defined(avail)) {
                std::vector<bool> inflex(n, false);
                for (int guard = 0; guard < 32; ++guard) {
                    double left = avail - gaps_total, flex = 0;
                    for (size_t q = 0; q < n; ++q) { if (maxk[q] == 'r' && !inflex[q]) flex += T[q].maxv; else left -= base[q]; }
                    fr = left / std::max(1.0, flex);
                    bool changed = false;
                    for (size_t q = 0; q < n; ++q) if (maxk[q] == 'r' && !inflex[q] && fr * T[q].maxv < base[q]) { inflex[q] = true; changed = true; }
                    if (!changed) break;
                }
                for (size_t q = 0; q < n; ++q) if (maxk[q] == 'r') base[q] = std::max(base[q], fr * T[q].maxv);
            } else {
                for (size_t q = 0; q < n; ++q) if (maxk[q] == 'r') fr = std::max(fr, T[q].maxv > 1 ? base[q] / T[q].maxv : base[q]);
                for (auto &g : items) {
                    const long a = col_axis ? g.c0 : g.r0, b2 = col_axis ? g.c1 : g.r1;
                    if (!spans_flex(a, b2)) continue;
                    double rest = gap * static_cast<double>(b2 - a - 1), flex = 0;
                    for (long q = a; q < b2; ++q) { if (maxk[static_cast<size_t>(q)] == 'r') flex += T[static_cast<size_t>(q)].maxv; else rest += base[static_cast<size_t>(q)]; }
                    fr = std::max(fr, (contrib(g, true) - rest) / std::max(1.0, flex));
                }
                for (size_t q = 0; q < n; ++q) if (maxk[q] == 'r') base[q] = std::max(base[q], fr * T[q].maxv);
            }
        }
        // 12.8: stretch auto tracks (content distribution normal / stretch)
        if (defined(avail)) {
            const std::string cd = raw(c, col_axis ? JC : AC);
            if (cd == "normal" || cd == "stretch") {
                double sum = gaps_total; for (double x : base) sum += x;
                std::vector<size_t> autos; for (size_t q = 0; q < n; ++q) if (maxk[q] == 'a' && !(collapsed && (*collapsed)[q])) autos.push_back(q);
                if (sum < avail && !autos.empty()) { const double share = (avail - sum) / static_cast<double>(autos.size()); for (size_t q : autos) base[q] += share; }
            }
        }
        return base;
    };
    auto self_of = [&](Box *k, int self_id, int items_id) {
        std::string s = k->el ? raw(k, self_id) : std::string("auto");
        if (s == "auto") s = raw(c, items_id);
        if (s == "normal" || s == "legacy") s = "stretch";
        for (const char *p : {"safe ", "unsafe "}) if (s.rfind(p, 0) == 0) s = s.substr(strlen(p));
        return s;
    };
    auto col_contrib = [&](GI &g, bool max) {
        Box *k = g.k; const double e = edges_h(k);
        double w = k->el ? len(k, i.width, kNaN) : kNaN;
        if (defined(w)) { if (k->el && kw(k, i.boxsizing) == "border-box") w -= k->b[1] + k->b[3] + k->p[1] + k->p[3]; return w + e; }
        return (max ? max_content(k) : min_content(k)) + e;
    };
    std::vector<double> CW = size_tracks(CT, probing ? kNaN : cw, col_gap, &col_collapsed, col_contrib, true);
    std::vector<double> col_pos(static_cast<size_t>(ncols) + 1, 0);
    { double p = 0; for (long q = 0; q < ncols; ++q) { col_pos[static_cast<size_t>(q)] = p; p += CW[static_cast<size_t>(q)] + (col_collapsed[static_cast<size_t>(q)] ? 0 : col_gap); } col_pos[static_cast<size_t>(ncols)] = p - (ncols > 0 ? col_gap : 0); }
    auto area_w = [&](const GI &g) { double w = 0; for (long q = g.c0; q < g.c1; ++q) w += CW[static_cast<size_t>(q)] + (q + 1 < g.c1 && !col_collapsed[static_cast<size_t>(q)] ? col_gap : 0); return w; };
    // the items' widths in their areas (justify-self), then their heights
    std::vector<double> item_w(items.size(), 0);
    for (size_t q = 0; q < items.size(); ++q) {
        GI &g = items[q]; Box *k = g.k; const double e = edges_h(k), aw = area_w(g);
        double w = k->el ? len(k, i.width, aw) : kNaN;
        const bool bbox = k->el && kw(k, i.boxsizing) == "border-box";
        const double hp = k->b[1] + k->b[3] + k->p[1] + k->p[3];
        if (defined(w)) { if (bbox) w -= hp; }
        else {
            const std::string js = self_of(k, JS, JI);
            const bool auto_m = k->el && (V(k, i.ml).type == CValue::Keyword || V(k, i.mr).type == CValue::Keyword);
            if (js == "stretch" && !auto_m) w = std::max(0.0, aw - e);
            else w = std::min(max_content(k), std::max(min_content(k), aw - e));
        }
        double mx = k->el ? len(k, i.maxw, aw) : kNaN, mn = k->el ? len(k, i.minw, aw) : kNaN;
        if (defined(mx)) w = std::min(w, bbox ? mx - hp : mx); if (defined(mn)) w = std::max(w, bbox ? mn - hp : mn);
        item_w[q] = std::max(0.0, w);
    }
    if (probing) { c->force_w = col_pos[static_cast<size_t>(ncols)]; }
    auto row_contrib = [&](GI &g, bool) {
        Box *k = g.k; const size_t q = static_cast<size_t>(&g - items.data());
        double h = k->el ? len(k, i.height, kNaN) : kNaN;
        resolve_edges(k, probing ? 0 : cw);
        if (defined(h)) { if (k->el && kw(k, i.boxsizing) == "border-box") h -= k->b[0] + k->b[2] + k->p[0] + k->p[2]; return h + edges_v(k); }
        return item_height(k, item_w[q]) + edges_v(k);
    };
    std::vector<bool> no_collapse(static_cast<size_t>(nrows), false);
    std::vector<double> RH = size_tracks(RT, ch, row_gap, &no_collapse, row_contrib, false);
    std::vector<double> row_pos(static_cast<size_t>(nrows) + 1, 0);
    { double p = 0; for (long q = 0; q < nrows; ++q) { row_pos[static_cast<size_t>(q)] = p; p += RH[static_cast<size_t>(q)] + row_gap; } row_pos[static_cast<size_t>(nrows)] = p - (nrows > 0 ? row_gap : 0); }
    // content distribution of the grid in the container (justify-content / align-content)
    auto distribute = [&](std::vector<double> &pos, long n, double avail, const std::string &mode0, double gap, const std::vector<bool> *collapsed) {
        if (!defined(avail) || n == 0) return;
        std::string mode = mode0; for (const char *p : {"safe ", "unsafe "}) if (mode.rfind(p, 0) == 0) mode = mode.substr(strlen(p));
        const double used = pos[static_cast<size_t>(n)], free = avail - used;
        double off = 0, between = 0;
        if (mode == "end" || mode == "flex-end") off = free; else if (mode == "center") off = free / 2;
        else if (free > 0 && mode == "space-between" && n > 1) between = free / static_cast<double>(n - 1);
        else if (free > 0 && mode == "space-around") { between = free / static_cast<double>(n); off = between / 2; }
        else if (free > 0 && mode == "space-evenly") { between = free / static_cast<double>(n + 1); off = between; }
        for (long q = 0; q <= n; ++q) pos[static_cast<size_t>(q)] += off + between * static_cast<double>(q);
        (void)gap; (void)collapsed;
    };
    distribute(col_pos, ncols, probing ? kNaN : cw, raw(c, JC), col_gap, &col_collapsed);
    const double content_h = row_pos[static_cast<size_t>(nrows)];
    distribute(row_pos, nrows, ch, raw(c, AC), row_gap, nullptr);
    if (probing) return content_h;
    // ---- place the items
    bool first = true;
    for (size_t q = 0; q < items.size(); ++q) {
        GI &g = items[q]; Box *k = g.k;
        const double ax = col_pos[static_cast<size_t>(g.c0)], aw = area_w(g);
        double ay = row_pos[static_cast<size_t>(g.r0)], ah = 0;
        for (long r = g.r0; r < g.r1; ++r) ah += RH[static_cast<size_t>(r)] + (r + 1 < g.r1 ? row_gap : 0);
        resolve_edges(k, cw);
        const double eh = k->b[1] + k->b[3] + k->p[1] + k->p[3], ev = k->b[0] + k->b[2] + k->p[0] + k->p[2];
        double h = k->el ? len(k, i.height, ah) : kNaN;
        const bool bbox = k->el && kw(k, i.boxsizing) == "border-box";
        if (defined(h) && bbox) h -= ev;
        const std::string as = self_of(k, AS, AI), js = self_of(k, JS, JI);
        const bool vauto = k->el && (V(k, i.mt).type == CValue::Keyword || V(k, i.mb).type == CValue::Keyword);
        if (!defined(h)) {
            if (as == "stretch" && !vauto) h = std::max(0.0, ah - ev - k->m[0] - k->m[2]);
            else h = item_height(k, item_w[q]);
        }
        double mx = k->el ? len(k, i.maxh, ah) : kNaN, mn = k->el ? len(k, i.minh, ah) : kNaN;
        if (defined(mx)) h = std::min(h, bbox ? mx - ev : mx); if (defined(mn)) h = std::max(h, bbox ? mn - ev : mn);
        k->force_w = item_w[q]; k->force_h = std::max(0.0, h);
        block(k, 0, aw, ah, 0);
        const double ow = k->rect.w + k->m[1] + k->m[3], oh = k->rect.h + k->m[0] + k->m[2];
        auto place = [&](const std::string &mode, double free, bool auto0, bool auto1) {
            if (auto0 && auto1) return std::max(0.0, free) / 2; if (auto0) return std::max(0.0, free); if (auto1) return 0.0;
            if (mode == "end" || mode == "flex-end" || mode == "self-end" || mode == "right") return free;
            if (mode == "center") return free / 2;
            return 0.0;
        };
        const bool la = k->el && V(k, i.ml).type == CValue::Keyword, ra = k->el && V(k, i.mr).type == CValue::Keyword;
        const bool ta = k->el && V(k, i.mt).type == CValue::Keyword, ba = k->el && V(k, i.mb).type == CValue::Keyword;
        const double dx = place(js, aw - ow, la, ra), dy = place(as, ah - oh, ta, ba);
        translate(k, cx + ax + dx + (la ? 0 : k->m[3]) - k->rect.x, cy + ay + dy + (ta ? 0 : k->m[0]) - k->rect.y);
        if (la) translate(k, 0, 0);
        if (first) { baseline = k->baseline >= 0 ? k->rect.y + k->baseline : -1; first = false; }
        k->force_w = k->force_h = -1;
    }
    for (Box *k : out_of_flow) { k->rect = Rect{cx, cy, 0, 0}; k->sx = cx; k->sy = cy; abs_boxes.push_back(k); }
    return defined(ch) ? ch : content_h;
}

namespace {

// ---------------------------------------------------------------- absolute / fixed positioning (CSS2 10.3.7, 10.6.4)
void Layout::layout_abs(Box *k) {
    const Ids &i = I();
    const bool fixed = kw(k, i.position) == "fixed";
    // the containing block: the padding box of the nearest positioned (or transformed) ancestor, else the viewport
    static const int TR = prop_id("transform");
    double cbx = 0, cby = 0, cbw = vw, cbh = vh;
    for (Box *a = k->parent; a; a = a->parent) {
        if (!a->el) continue;
        const std::string p = kw(a, i.position);
        const bool tr = V(a, TR).type == CValue::Raw && V(a, TR).raw != "none";
        if ((!fixed && p != "static") || tr) {
            Rect r = a->rect;
            if (a->kind == Box::Inline && !a->frags.empty()) { double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18; for (auto &f : a->frags) { x0 = std::min(x0, f.x); y0 = std::min(y0, f.y); x1 = std::max(x1, f.x + f.w); y1 = std::max(y1, f.y + f.h); } r = {x0, y0, x1 - x0, y1 - y0}; }
            cbx = r.x + a->b[3]; cby = r.y + a->b[0]; cbw = std::max(0.0, r.w - a->b[1] - a->b[3]); cbh = std::max(0.0, r.h - a->b[0] - a->b[2]);
            break;
        }
    }
    resolve_edges(k, cbw);
    const bool bbox = kw(k, i.boxsizing) == "border-box";
    const double hpad = k->p[1] + k->p[3] + k->b[1] + k->b[3], vpad = k->p[0] + k->p[2] + k->b[0] + k->b[2];
    const bool aml = V(k, i.ml).type == CValue::Keyword, amr = V(k, i.mr).type == CValue::Keyword, amt = V(k, i.mt).type == CValue::Keyword, amb = V(k, i.mb).type == CValue::Keyword;
    double L = len(k, i.left, cbw), R = len(k, i.right, cbw), W = len(k, i.width, cbw);
    if (defined(W) && bbox) W = std::max(0.0, W - hpad);
    if (k->kind == Box::Replaced && !defined(W)) { atomic(k, cbw, cbh); W = k->rect.w - hpad; }
    double ml = aml ? 0 : k->m[3], mr = amr ? 0 : k->m[1];
    auto stf = [&](double av) { return shrink_to_fit(k, std::max(0.0, av)); };
    const double static_l = k->sx - cbx;
    if (!defined(L) && !defined(R) && !defined(W)) { L = static_l; W = stf(cbw - L - ml - mr - hpad); R = cbw - L - ml - mr - hpad - W; }
    else if (defined(L) && defined(R) && defined(W)) {
        const double rest = cbw - L - R - W - hpad;
        if (aml && amr) { if (rest >= 0) ml = mr = rest / 2; else { ml = 0; mr = rest; } }
        else if (aml) ml = rest - mr; else if (amr) mr = rest - ml; else R = cbw - L - ml - mr - hpad - W;
    } else {
        if (!defined(L) && !defined(W)) { W = stf(cbw - R - ml - mr - hpad); L = cbw - R - ml - mr - hpad - W; }
        else if (!defined(L) && !defined(R)) { L = static_l; }
        else if (!defined(W) && !defined(R)) { W = stf(cbw - L - ml - mr - hpad); }
        else if (!defined(L)) L = cbw - R - ml - mr - hpad - W;
        else if (!defined(W)) W = std::max(0.0, cbw - L - R - ml - mr - hpad);
    }
    // min / max width
    { double mx = len(k, i.maxw, cbw), mn = len(k, i.minw, cbw); if (defined(mx)) W = std::min(W, bbox ? mx - hpad : mx); if (defined(mn)) W = std::max(W, bbox ? mn - hpad : mn); W = std::max(0.0, W); }
    // lay out with the used width to know the content height
    k->force_w = W; k->force_h = -1;
    double T = len(k, i.top, cbh), B = len(k, i.bottom, cbh), H = len(k, i.height, cbh);
    if (defined(H) && bbox) H = std::max(0.0, H - vpad);
    double mt = amt ? 0 : k->m[0], mb = amb ? 0 : k->m[2];
    const double static_t = k->sy - cby;
    if (k->kind == Box::Replaced && !defined(H)) H = k->rect.h - vpad;
    auto content_h = [&]() { block(k, 0, W + hpad + ml + mr, kNaN, 0); return k->rect.h - vpad; };
    if (!defined(T) && !defined(B) && !defined(H)) { T = static_t; H = content_h(); }
    else if (defined(T) && defined(B) && defined(H)) {
        const double rest = cbh - T - B - H - vpad;
        if (amt && amb) mt = mb = rest / 2; else if (amt) mt = rest - mb; else if (amb) mb = rest - mt;
    } else {
        if (!defined(T) && !defined(H)) { H = content_h(); T = cbh - B - mt - mb - vpad - H; }
        else if (!defined(T) && !defined(B)) T = static_t;
        else if (!defined(H) && !defined(B)) H = content_h();
        else if (!defined(T)) T = cbh - B - mt - mb - vpad - H;
        else if (!defined(H)) H = std::max(0.0, cbh - T - B - mt - mb - vpad);
    }
    { double mx = len(k, i.maxh, cbh), mn = len(k, i.minh, cbh); if (defined(mx)) H = std::min(H, bbox ? mx - vpad : mx); if (defined(mn)) H = std::max(H, bbox ? mn - vpad : mn); H = std::max(0.0, H); }
    k->force_w = W; k->force_h = H;
    if (k->kind == Box::Replaced) { k->rect = Rect{0, 0, W + hpad, H + vpad}; }
    else block(k, 0, W + hpad + ml + mr, cbh, 0);
    k->m[0] = mt; k->m[1] = mr; k->m[2] = mb; k->m[3] = ml;
    const double ssx = k->sx, ssy = k->sy;
    translate(k, cbx + L + ml - k->rect.x, cby + T + mt - k->rect.y);
    k->sx = ssx; k->sy = ssy;   // the static position belongs to the flow, not to this placement
    k->force_w = k->force_h = -1;
}

// ---------------------------------------------------------------- tables (CSS 2.1 17; the auto layout browsers use)
struct Layout::TableGrid {
    struct Cell { Box *box; int r = 0, c = 0, rs = 1, cs = 1; double minw = 0, maxw = 0, fixed = -1, pct = -1; };
    std::vector<Cell> cells;
    std::vector<Box *> rows, row_group;       // per row: the row box and its group (nullptr: the table itself)
    std::vector<Box *> groups;                // row groups in visual order
    std::vector<Box *> top_caps, bottom_caps;
    int ncols = 0;
    std::vector<double> cmin, cmax, cfixed, cpct, colw;
    double hsp = 0, vsp = 0; bool collapse = false;
    double min_table = 0, max_table = 0;
};
static std::string disp(const Box *b) { return b->style ? b->style->v[static_cast<size_t>(I().display)].kw : std::string(); }
static long attr_int(const Box *b, const char *n, long dflt) {
    if (!b->el) return dflt;
    const std::string *v = b->el->attr(n); if (!v) return dflt;
    long x = 0; size_t i = 0; while (i < v->size() && isspace(static_cast<unsigned char>((*v)[i]))) ++i;
    if (i >= v->size() || !isdigit(static_cast<unsigned char>((*v)[i]))) return dflt;
    while (i < v->size() && isdigit(static_cast<unsigned char>((*v)[i])) && x < 100000) x = x * 10 + ((*v)[i++] - '0');
    return x;
}
void Layout::table_build(Box *t, TableGrid &g) {
    g = TableGrid();
    g.collapse = kw(t, prop_id("border-collapse")) == "collapse";
    {   // border-spacing: "H [V]"
        const CValue &bs = V(t, prop_id("border-spacing"));
        double h = 0, v = 0; int n = 0;
        if (bs.type == CValue::Raw) { const std::u32string src = decode_utf8(bs.raw); Parser p(tokenize(src));
            for (auto &cv : p.parse_component_value_list()) { NumericValue nv; LengthPct l; UnitContext u; u.font_size = V(t, I().fontsize).len.px;
                if (parse_numeric(cv, nv, PctAs::None) && compute_length(nv, u, l)) { if (n == 0) h = v = l.px; else v = l.px; ++n; } } }
        g.hsp = g.collapse ? 0 : h; g.vsp = g.collapse ? 0 : v;
    }
    Box *thead = nullptr, *tfoot = nullptr; std::vector<Box *> bodies;
    std::vector<Box *> loose_rows;
    for (Box *k : t->kids) {
        const std::string d = disp(k);
        if (d == "table-caption") { (kw(k, prop_id("caption-side")) == "bottom" ? g.bottom_caps : g.top_caps).push_back(k); }
        else if (d == "table-header-group" && !thead) thead = k;
        else if (d == "table-footer-group" && !tfoot) tfoot = k;
        else if (d == "table-row-group" || d == "table-header-group" || d == "table-footer-group") bodies.push_back(k);
        else if (d == "table-row") { bodies.push_back(k); }   // a row directly in the table: its own group
    }
    if (thead) g.groups.push_back(thead);
    for (Box *b : bodies) g.groups.push_back(b);
    if (tfoot) g.groups.push_back(tfoot);
    std::vector<std::vector<bool>> occ;
    auto occupied = [&](int r, int c) { return r < static_cast<int>(occ.size()) && c < static_cast<int>(occ[static_cast<size_t>(r)].size()) && occ[static_cast<size_t>(r)][static_cast<size_t>(c)]; };
    auto mark = [&](int r, int c) { while (static_cast<int>(occ.size()) <= r) occ.emplace_back(); auto &row = occ[static_cast<size_t>(r)]; if (static_cast<int>(row.size()) <= c) row.resize(static_cast<size_t>(c) + 1, false); row[static_cast<size_t>(c)] = true; };
    for (Box *grp : g.groups) {
        std::vector<Box *> rows;
        if (disp(grp) == "table-row") rows.push_back(grp); else for (Box *k : grp->kids) if (disp(k) == "table-row") rows.push_back(k);
        const int first = static_cast<int>(g.rows.size()), last = first + static_cast<int>(rows.size());
        for (Box *row : rows) {
            const int r = static_cast<int>(g.rows.size());
            g.rows.push_back(row); g.row_group.push_back(disp(grp) == "table-row" ? nullptr : grp);
            int c = 0;
            for (Box *cell : row->kids) {
                if (disp(cell) != "table-cell") continue;
                while (occupied(r, c)) ++c;
                TableGrid::Cell ce; ce.box = cell; ce.r = r; ce.c = c;
                ce.cs = static_cast<int>(std::max(1L, std::min(1000L, attr_int(cell, "colspan", 1))));
                long rs = attr_int(cell, "rowspan", 1); if (rs == 0) rs = last - r; rs = std::max(1L, std::min(rs, static_cast<long>(last - r)));
                ce.rs = static_cast<int>(rs);
                for (int dr = 0; dr < ce.rs; ++dr) for (int dc = 0; dc < ce.cs; ++dc) mark(r + dr, c + dc);
                g.cells.push_back(ce);
                c += ce.cs;
                g.ncols = std::max(g.ncols, c);
            }
        }
        (void)first;
    }
    // <col> / <colgroup> widths
    std::vector<double> colspec;
    for (Box *k : t->kids) {
        const std::string d = disp(k);
        auto take = [&](Box *col) { const long span = std::max(1L, std::min(1000L, attr_int(col, "span", 1))); double w = col->el ? len(col, I().width, kNaN) : kNaN; for (long q = 0; q < span; ++q) colspec.push_back(defined(w) ? w : -1); };
        if (d == "table-column") take(k);
        else if (d == "table-column-group") { bool any = false; for (Box *c2 : k->kids) if (disp(c2) == "table-column") { take(c2); any = true; } if (!any) take(k); }
    }
    g.ncols = std::max(g.ncols, static_cast<int>(colspec.size()));
    const size_t n = static_cast<size_t>(g.ncols);
    g.cmin.assign(n, 0); g.cmax.assign(n, 0); g.cfixed.assign(n, -1); g.cpct.assign(n, -1);
    for (size_t q = 0; q < colspec.size(); ++q) if (colspec[q] >= 0) g.cfixed[q] = colspec[q];
    if (g.collapse) {
        const size_t R = g.rows.size();
        std::vector<double> vl(n + 1, 0), hl(R + 1, 0);
        auto bw = [&](Box *x, int side) { static const int ids[4] = {prop_id("border-top-width"), prop_id("border-right-width"), prop_id("border-bottom-width"), prop_id("border-left-width")}; return x->style->v[static_cast<size_t>(ids[side])].len.px; };
        vl[0] = bw(t, 3); vl[n] = std::max(vl[n], bw(t, 1)); hl[0] = bw(t, 0); hl[R] = std::max(hl[R], bw(t, 2));
        for (auto &ce : g.cells) {
            Box *k = ce.box;
            vl[static_cast<size_t>(ce.c)] = std::max(vl[static_cast<size_t>(ce.c)], bw(k, 3));
            vl[std::min(n, static_cast<size_t>(ce.c + ce.cs))] = std::max(vl[std::min(n, static_cast<size_t>(ce.c + ce.cs))], bw(k, 1));
            hl[static_cast<size_t>(ce.r)] = std::max(hl[static_cast<size_t>(ce.r)], bw(k, 0));
            hl[std::min(R, static_cast<size_t>(ce.r + ce.rs))] = std::max(hl[std::min(R, static_cast<size_t>(ce.r + ce.rs))], bw(k, 2));
        }
        for (auto &ce : g.cells) {
            Box *k = ce.box; k->bover = true;
            k->bo[3] = vl[static_cast<size_t>(ce.c)] / 2; k->bo[1] = vl[std::min(n, static_cast<size_t>(ce.c + ce.cs))] / 2;
            k->bo[0] = hl[static_cast<size_t>(ce.r)] / 2; k->bo[2] = hl[std::min(R, static_cast<size_t>(ce.r + ce.rs))] / 2;
        }
        // the table keeps the outer halves (the start sides rounded down, the end sides up) and has no padding
        t->bover = true; t->nopad = true;
        t->bo[3] = std::floor(vl[0] / 2); t->bo[1] = std::ceil(vl[n] / 2); t->bo[0] = std::floor(hl[0] / 2); t->bo[2] = std::ceil(hl[R] / 2);
    }
    // cell measures (min-content / max-content of the border box) and the columns' measures
    for (auto &ce : g.cells) {
        Box *k = ce.box;
        resolve_edges(k, 0);
        const double edges = k->p[1] + k->p[3] + k->b[1] + k->b[3];
        ce.minw = min_content(k) + edges; ce.maxw = std::max(ce.minw, max_content(k) + edges);
        const CValue &wv = V(k, I().width);
        if (wv.type == CValue::Length) {
            if (wv.len.has_pct && !wv.len.tree && wv.len.px == 0) ce.pct = wv.len.pct;
            else if (!wv.len.has_pct) { const double w = wv.len.px + (kw(k, I().boxsizing) == "border-box" ? 0 : edges); ce.fixed = std::max(ce.minw, w); }
        }
    }
    std::vector<TableGrid::Cell *> order; for (auto &ce : g.cells) order.push_back(&ce);
    std::stable_sort(order.begin(), order.end(), [](TableGrid::Cell *a, TableGrid::Cell *b2) { return a->cs < b2->cs; });
    for (auto *ce : order) {
        const size_t c0 = static_cast<size_t>(ce->c), c1 = std::min(n, static_cast<size_t>(ce->c + ce->cs));
        if (ce->cs == 1) {
            g.cmin[c0] = std::max(g.cmin[c0], ce->minw);
            if (ce->fixed >= 0) { g.cfixed[c0] = std::max(g.cfixed[c0], ce->fixed); }
            g.cmax[c0] = std::max(g.cmax[c0], ce->fixed >= 0 ? ce->fixed : ce->maxw);
            if (ce->pct >= 0) g.cpct[c0] = std::max(g.cpct[c0], ce->pct);
            continue;
        }
        // a spanning cell: the excess over the spanned columns goes to them in proportion to their max-content
        const double sp = g.hsp * static_cast<double>(ce->cs - 1);
        double smin = sp, smax = sp; for (size_t q = c0; q < c1; ++q) { smin += g.cmin[q]; smax += g.cmax[q]; }
        const double want_max = ce->fixed >= 0 ? ce->fixed : ce->maxw;
        if (ce->minw > smin) { const double ex = ce->minw - smin; double tot = 0; for (size_t q = c0; q < c1; ++q) tot += g.cmax[q]; for (size_t q = c0; q < c1; ++q) g.cmin[q] += tot > 0 ? ex * g.cmax[q] / tot : ex / static_cast<double>(c1 - c0); }
        if (want_max > smax) { const double ex = want_max - smax; double tot = 0; for (size_t q = c0; q < c1; ++q) tot += g.cmax[q]; for (size_t q = c0; q < c1; ++q) g.cmax[q] += tot > 0 ? ex * g.cmax[q] / tot : ex / static_cast<double>(c1 - c0); }
    }
    for (size_t q = 0; q < n; ++q) { if (g.cfixed[q] >= 0) g.cmax[q] = std::max(g.cmin[q], g.cfixed[q]); g.cmax[q] = std::max(g.cmax[q], g.cmin[q]); }
}
void Layout::table_columns(Box *t, TableGrid &g, double avail, double &used, double forced) {
    resolve_edges(t, avail);
    const size_t n = static_cast<size_t>(g.ncols);
    const double edges = t->p[1] + t->p[3] + t->b[1] + t->b[3];
    const double spacing = g.hsp * static_cast<double>(n + 1);
    double smin = 0, smax = 0, pct_total = 0, smax_np = 0;
    for (size_t q = 0; q < n; ++q) { smin += g.cmin[q]; smax += g.cmax[q]; if (g.cpct[q] >= 0) pct_total += g.cpct[q]; else smax_np += g.cmax[q]; }
    // percentage columns make the preferred width large enough for them
    if (pct_total > 0 && pct_total < 100) smax = std::max(smax, smax_np / (1 - pct_total / 100));
    g.min_table = smin + spacing + edges; g.max_table = smax + spacing + edges;
    const double spec = len(t, I().width, avail);   // tables are border-box in the HTML UA sheet
    double W = defined(spec) ? (kw(t, I().boxsizing) == "border-box" ? spec : spec + edges) : std::min(g.max_table, avail);
    W = std::max(W, g.min_table);
    if (forced >= 0) W = forced;
    used = W;
    double assignable = std::max(0.0, W - edges - spacing);
    g.colw.assign(n, 0);
    double rest = assignable;
    for (size_t q = 0; q < n; ++q) if (g.cpct[q] >= 0) { g.colw[q] = std::max(g.cmin[q], g.cpct[q] * assignable / 100); rest -= g.colw[q]; }
    double nmin = 0, nmax = 0, amax = 0; int autos = 0, fixeds = 0, nonpct = 0;
    for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0) { nmin += g.cmin[q]; nmax += g.cmax[q]; ++nonpct; if (g.cfixed[q] < 0) { amax += g.cmax[q]; ++autos; } else ++fixeds; }
    if (nonpct == 0) {
        // only percentage columns: the rest goes to them in proportion
        double tot = 0; for (size_t q = 0; q < n; ++q) tot += g.colw[q];
        if (rest > 0) for (size_t q = 0; q < n; ++q) g.colw[q] += tot > 0 ? rest * g.colw[q] / tot : rest / static_cast<double>(n);
        return;
    }
    if (rest >= nmax) {
        double extra = rest - nmax;
        for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0) g.colw[q] = g.cmax[q];
        if (autos > 0) { for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] < 0) g.colw[q] += amax > 0 ? extra * g.cmax[q] / amax : extra / autos; }
        else { double fm = 0; for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0) fm += g.cmax[q]; for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0) g.colw[q] += fm > 0 ? extra * g.cmax[q] / fm : extra / nonpct; }
    } else if (rest >= nmin) {
        // between the minimum and the preferred widths: fixed columns first, then auto columns interpolate
        double fixed_need = 0, fixed_min = 0; for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] >= 0) { fixed_need += g.cmax[q]; fixed_min += g.cmin[q]; }
        double auto_min = nmin - fixed_min, auto_max = nmax - fixed_need;
        if (rest - auto_min >= fixed_need) {
            for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] >= 0) g.colw[q] = g.cmax[q];
            const double r2 = rest - fixed_need; const double f = auto_max > auto_min ? (r2 - auto_min) / (auto_max - auto_min) : 0;
            for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] < 0) g.colw[q] = g.cmin[q] + (g.cmax[q] - g.cmin[q]) * f;
        } else {
            for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] < 0) g.colw[q] = g.cmin[q];
            const double r2 = rest - auto_min; const double f = fixed_need > fixed_min ? (r2 - fixed_min) / (fixed_need - fixed_min) : 0;
            for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0 && g.cfixed[q] >= 0) g.colw[q] = g.cmin[q] + (g.cmax[q] - g.cmin[q]) * f;
        }
    } else for (size_t q = 0; q < n; ++q) if (g.cpct[q] < 0) g.colw[q] = g.cmin[q];
    // table-layout: fixed (with a specified width): the first row / <col>s decide, the rest is shared
    if (kw(t, prop_id("table-layout")) == "fixed" && defined(spec)) {
        std::vector<double> fw(n, -1);
        for (size_t q = 0; q < n; ++q) if (g.cfixed[q] >= 0) fw[q] = g.cfixed[q];
        for (auto &ce : g.cells) if (ce.r == 0) { double w = ce.fixed >= 0 ? ce.fixed : (ce.pct >= 0 ? ce.pct * assignable / 100 : -1); if (w >= 0) for (int q = 0; q < ce.cs; ++q) fw[static_cast<size_t>(ce.c + q)] = w / ce.cs; }
        double used_fixed = 0; int free_cols = 0; for (double x : fw) { if (x >= 0) used_fixed += x; else ++free_cols; }
        const double left = std::max(0.0, assignable - used_fixed);
        for (size_t q = 0; q < n; ++q) g.colw[q] = fw[q] >= 0 ? fw[q] : (free_cols ? left / free_cols : 0);
        if (free_cols == 0 && used_fixed < assignable) { for (size_t q = 0; q < n; ++q) g.colw[q] += used_fixed > 0 ? (assignable - used_fixed) * fw[q] / used_fixed : 0; }
    }
}
void Layout::table_prepare(Box *t) { TableGrid g; table_build(t, g); }
double Layout::table_intrinsic(Box *b, bool max) {
    TableGrid g; table_build(b, g); double u; table_columns(b, g, max ? 1e9 : 0, u); resolve_edges(b, 0);
    const double e = b->p[1] + b->p[3] + b->b[1] + b->b[3];
    const double w = len(b, I().width, kNaN);
    return (max ? std::max(defined(w) ? w : g.max_table, g.min_table) : std::max(defined(w) ? w : 0.0, g.min_table)) - e;
}
double Layout::table_used_width(Box *t, double avail) { TableGrid g; table_build(t, g); double used; table_columns(t, g, avail, used); return used; }
double Layout::table(Box *t, double cx, double cw, double ch, double cy, double &baseline) {
    TableGrid g; table_build(t, g);
    double used; resolve_edges(t, cw);
    table_columns(t, g, cw + t->p[1] + t->p[3] + t->b[1] + t->b[3], used, cw + t->p[1] + t->p[3] + t->b[1] + t->b[3]);
    const size_t n = static_cast<size_t>(g.ncols), m = g.rows.size();
    double y = cy;
    // captions above the grid (laid out at the table's width)
    for (Box *cap : g.top_caps) { BlockResult r = block(cap, cx, cw, kNaN, y); translate(cap, 0, r.mt.value()); y = cap->rect.y + cap->rect.h + r.mb.value(); }
    const double grid_top = y;
    std::vector<double> colx(n, 0);
    { double x = cx + g.hsp; for (size_t q = 0; q < n; ++q) { colx[q] = x; x += g.colw[q] + g.hsp; } }
    auto span_w = [&](const TableGrid::Cell &ce) { double w = g.hsp * static_cast<double>(ce.cs - 1); for (int q = 0; q < ce.cs && static_cast<size_t>(ce.c + q) < n; ++q) w += g.colw[static_cast<size_t>(ce.c + q)]; return w; };
    // row heights: the cells' natural heights (and specified heights)
    std::vector<double> rowh(m, 0), cellh(g.cells.size(), 0);
    for (size_t r = 0; r < m; ++r) if (g.rows[r] && g.rows[r]->el) { const double h = len(g.rows[r], I().height, kNaN); if (defined(h)) rowh[r] = h; }
    for (size_t q = 0; q < g.cells.size(); ++q) {
        auto &ce = g.cells[q]; Box *k = ce.box;
        resolve_edges(k, cw);
        const double edges = k->p[1] + k->p[3] + k->b[1] + k->b[3];
        k->force_w = std::max(0.0, span_w(ce) - edges); k->force_h = -1;
        block(k, 0, span_w(ce), kNaN, 0);
        double h = k->rect.h;
        const double sh = len(k, I().height, kNaN);
        if (defined(sh)) h = std::max(h, kw(k, I().boxsizing) == "border-box" ? sh : sh + k->p[0] + k->p[2] + k->b[0] + k->b[2]);
        cellh[q] = h;
        if (ce.rs == 1) rowh[static_cast<size_t>(ce.r)] = std::max(rowh[static_cast<size_t>(ce.r)], h);
    }
    for (size_t q = 0; q < g.cells.size(); ++q) {
        const auto &ce = g.cells[q]; if (ce.rs == 1) continue;
        double have = g.vsp * static_cast<double>(ce.rs - 1); for (int r = 0; r < ce.rs; ++r) have += rowh[static_cast<size_t>(ce.r + r)];
        if (cellh[q] > have) rowh[static_cast<size_t>(ce.r + ce.rs - 1)] += cellh[q] - have;
    }
    // a specified table height: the extra goes to the rows in proportion to their heights
    {
        const double spec = len(t, I().height, ch);
        if (defined(spec)) {
            const double vpad = t->p[0] + t->p[2] + t->b[0] + t->b[2];
            const double content = (kw(t, I().boxsizing) == "border-box" ? spec - vpad : spec) - (grid_top - cy);
            double total = g.vsp * static_cast<double>(m + 1); for (double h : rowh) total += h;
            if (content > total && m > 0) { double sum = 0; for (double h : rowh) sum += h; const double ex = content - total; for (double &h : rowh) h += sum > 0 ? ex * h / sum : ex / static_cast<double>(m); }
        }
    }
    std::vector<double> rowy(m, 0);
    { double yy = grid_top + g.vsp; for (size_t r = 0; r < m; ++r) { rowy[r] = yy; yy += rowh[r] + g.vsp; } y = yy; }
    if (m == 0) y = grid_top + (n ? 2 * g.vsp : 0);
    // the cells: placed, stretched to their rows, their content aligned (vertical-align)
    std::vector<double> row_base(m, -1);
    for (size_t q = 0; q < g.cells.size(); ++q) { const auto &ce = g.cells[q]; if (ce.box->baseline >= 0) row_base[static_cast<size_t>(ce.r)] = std::max(row_base[static_cast<size_t>(ce.r)], ce.box->baseline); }
    for (size_t q = 0; q < g.cells.size(); ++q) {
        auto &ce = g.cells[q]; Box *k = ce.box;
        double h = g.vsp * static_cast<double>(ce.rs - 1); for (int r = 0; r < ce.rs; ++r) h += rowh[static_cast<size_t>(ce.r + r)];
        translate(k, colx[static_cast<size_t>(ce.c)] - k->rect.x, rowy[static_cast<size_t>(ce.r)] - k->rect.y);
        const double natural = k->rect.h;
        const std::string va = V(k, I().valign).type == CValue::Keyword ? V(k, I().valign).kw : std::string("baseline");
        double off = 0;
        if (va == "middle") off = (h - natural) / 2;
        else if (va == "bottom") off = h - natural;
        else if (va == "baseline" || va == "sub" || va == "super" || va == "text-top" || va == "text-bottom") { if (k->baseline >= 0 && row_base[static_cast<size_t>(ce.r)] >= 0) off = row_base[static_cast<size_t>(ce.r)] - k->baseline; }
        if (off != 0) { for (Box *c2 : k->kids) translate(c2, 0, off); for (auto &r : k->runs) r.y += off; }
        k->rect.h = h;
        k->force_w = k->force_h = -1;
        if (baseline < 0 && ce.r == 0 && k->baseline >= 0) baseline = rowy[0] + (row_base[0] >= 0 ? row_base[0] : k->baseline);
    }
    // rows and row groups span the table's content between the outer spacings
    for (size_t r = 0; r < m; ++r) if (g.rows[r]) { Box *row = g.rows[r]; row->rect = Rect{cx, rowy[r], cw, rowh[r]}; }
    bool first_group = true;
    for (Box *grp : g.groups) {
        if (disp(grp) == "table-row") { first_group = false; continue; }
        double y0 = 1e18, y1 = -1e18;
        for (size_t r = 0; r < m; ++r) if (g.row_group[r] == grp) { y0 = std::min(y0, rowy[r]); y1 = std::max(y1, rowy[r] + rowh[r]); }
        if (y0 > y1) { y0 = y1 = grid_top + g.vsp; }
        if (first_group) y0 -= g.vsp;
        y1 += g.vsp;
        grp->rect = Rect{cx, y0, cw, y1 - y0};
        first_group = false;
    }
    // columns have no box of their own: an empty rect at the table's corner
    for (Box *k : t->kids) { const std::string d = disp(k); if (d == "table-column" || d == "table-column-group") { k->rect = Rect{t->rect.x, t->rect.y, 0, 0}; for (Box *c2 : k->kids) c2->rect = k->rect; } }
    for (Box *cap : g.bottom_caps) { BlockResult r = block(cap, cx, cw, kNaN, y); translate(cap, 0, r.mt.value()); y = cap->rect.y + cap->rect.h + r.mb.value(); }
    return y - cy;
}
} // namespace

bool LayoutTree::element_rect(const Element *e, Rect &out) const {
    auto it = box_of.find(e);
    if (it == box_of.end()) return false;
    const Box *b = it->second;
    if (b->kind == Box::Inline || b->kind == Box::LineBreak) {
        if (b->frags.empty()) { out = Rect(); return true; }
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (auto &f : b->frags) { x0 = std::min(x0, f.x); y0 = std::min(y0, f.y); x1 = std::max(x1, f.x + f.w); y1 = std::max(y1, f.y + f.h); }
        out = {x0, y0, x1 - x0, y1 - y0};
        return true;
    }
    out = b->rect;
    return true;
}

void build_and_layout(Document *doc, const StyleContext &sctx0, double vw, double vh, LayoutTree &t) {
    t.viewport_w = vw; t.viewport_h = vh;
    // computed styles for the whole tree
    StyleContext sctx = sctx0; sctx.env.width = vw; sctx.env.height = vh;
    std::function<void(Element *, const ComputedStyle *)> style = [&](Element *e, const ComputedStyle *parent) {
        auto cs = std::make_unique<ComputedStyle>();
        compute_style(e, parent, sctx, *cs);
        if (!parent) sctx.root_font_size = cs->font_size();
        const ComputedStyle *self = cs.get();
        t.styles[e] = std::move(cs);
        for (Node *c = e->first_child; c; c = c->next) if (c->is_element()) style(c->as_element(), self);
    };
    Element *root = doc->document_element();
    if (!root) return;
    style(root, nullptr);
    Builder bld{t, &sctx};
    bld.element(root, nullptr);
    if (t.boxes.empty()) return;
    t.root = t.boxes[0].get();
    bld.fixup(t.root);
    Layout L{t, vw, vh};
    L.block(t.root, 0, vw, vh, 0, true);
    // the root's own margins (it is placed at its margin offset)
    BlockResult r; (void)r;
    translate(t.root, 0, t.root->m[0]);
    std::function<void(Box *)> rel = [&](Box *b) { if (b->rel_dx || b->rel_dy) translate(b, b->rel_dx, b->rel_dy); for (Box *k : b->kids) rel(k); };
    rel(t.root);
    std::set<Box *> placed;
    for (size_t q = 0; q < L.abs_boxes.size(); ++q) {
        Box *k = L.abs_boxes[q];
        if (!placed.insert(k).second) continue;   // recorded again by another layout pass of an ancestor
        const size_t before = L.abs_boxes.size();
        L.layout_abs(k);
        for (size_t z = before; z < L.abs_boxes.size(); ++z) { Box *n = L.abs_boxes[z]; (void)n; }   // nested: positioned in later iterations
        rel(k);
    }
}

}} // namespace ppe::layout
