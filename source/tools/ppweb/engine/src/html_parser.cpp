// ppengine - HTML tree construction (WHATWG 13.2.6). Rule order and wording follow the spec section by section.
#include "html_parser.hpp"
#include <cstring>
#include <algorithm>
#include <strings.h>

namespace ppe {

static bool name_in(const std::string &n, const char *const *list) { for (; *list; ++list) if (n == *list) return true; return false; }
#define L(...) (std::initializer_list<const char *>{__VA_ARGS__})
static bool in(const std::string &n, std::initializer_list<const char *> l) { for (const char *x : l) if (n == x) return true; return false; }
static bool is_ws_str(const std::string &s) { for (char c : s) if (!(c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ')) return false; return true; }
static bool ieq(const std::string &a, const char *b) { return strcasecmp(a.c_str(), b) == 0; }
static bool istarts(const std::string &a, const char *b) { return strncasecmp(a.c_str(), b, strlen(b)) == 0; }
static const std::string *tok_attr(const Token &t, const char *n) { for (auto &a : t.attrs) if (a.name == n) return &a.value; return nullptr; }

// ---- foreign content: the case fixes (13.2.6.3)
static const char *const kSvgTags[][2] = {
    {"altglyph","altGlyph"},{"altglyphdef","altGlyphDef"},{"altglyphitem","altGlyphItem"},{"animatecolor","animateColor"},
    {"animatemotion","animateMotion"},{"animatetransform","animateTransform"},{"clippath","clipPath"},{"feblend","feBlend"},
    {"fecolormatrix","feColorMatrix"},{"fecomponenttransfer","feComponentTransfer"},{"fecomposite","feComposite"},
    {"feconvolvematrix","feConvolveMatrix"},{"fediffuselighting","feDiffuseLighting"},{"fedisplacementmap","feDisplacementMap"},
    {"fedistantlight","feDistantLight"},{"fedropshadow","feDropShadow"},{"feflood","feFlood"},{"fefunca","feFuncA"},
    {"fefuncb","feFuncB"},{"fefuncg","feFuncG"},{"fefuncr","feFuncR"},{"fegaussianblur","feGaussianBlur"},{"feimage","feImage"},
    {"femerge","feMerge"},{"femergenode","feMergeNode"},{"femorphology","feMorphology"},{"feoffset","feOffset"},
    {"fepointlight","fePointLight"},{"fespecularlighting","feSpecularLighting"},{"fespotlight","feSpotLight"},{"fetile","feTile"},
    {"feturbulence","feTurbulence"},{"foreignobject","foreignObject"},{"glyphref","glyphRef"},{"lineargradient","linearGradient"},
    {"radialgradient","radialGradient"},{"textpath","textPath"}};
static const char *const kSvgAttrs[][2] = {
    {"attributename","attributeName"},{"attributetype","attributeType"},{"basefrequency","baseFrequency"},{"baseprofile","baseProfile"},
    {"calcmode","calcMode"},{"clippathunits","clipPathUnits"},{"diffuseconstant","diffuseConstant"},{"edgemode","edgeMode"},
    {"filterunits","filterUnits"},{"glyphref","glyphRef"},{"gradienttransform","gradientTransform"},{"gradientunits","gradientUnits"},
    {"kernelmatrix","kernelMatrix"},{"kernelunitlength","kernelUnitLength"},{"keypoints","keyPoints"},{"keysplines","keySplines"},
    {"keytimes","keyTimes"},{"lengthadjust","lengthAdjust"},{"limitingconeangle","limitingConeAngle"},{"markerheight","markerHeight"},
    {"markerunits","markerUnits"},{"markerwidth","markerWidth"},{"maskcontentunits","maskContentUnits"},{"maskunits","maskUnits"},
    {"numoctaves","numOctaves"},{"pathlength","pathLength"},{"patterncontentunits","patternContentUnits"},{"patterntransform","patternTransform"},
    {"patternunits","patternUnits"},{"pointsatx","pointsAtX"},{"pointsaty","pointsAtY"},{"pointsatz","pointsAtZ"},{"preservealpha","preserveAlpha"},
    {"preserveaspectratio","preserveAspectRatio"},{"primitiveunits","primitiveUnits"},{"refx","refX"},{"refy","refY"},
    {"repeatcount","repeatCount"},{"repeatdur","repeatDur"},{"requiredextensions","requiredExtensions"},{"requiredfeatures","requiredFeatures"},
    {"specularconstant","specularConstant"},{"specularexponent","specularExponent"},{"spreadmethod","spreadMethod"},{"startoffset","startOffset"},
    {"stddeviation","stdDeviation"},{"stitchtiles","stitchTiles"},{"surfacescale","surfaceScale"},{"systemlanguage","systemLanguage"},
    {"tablevalues","tableValues"},{"targetx","targetX"},{"targety","targetY"},{"textlength","textLength"},{"viewbox","viewBox"},
    {"viewtarget","viewTarget"},{"xchannelselector","xChannelSelector"},{"ychannelselector","yChannelSelector"},{"zoomandpan","zoomAndPan"}};
static void adjust_svg_tag(Token &t) { for (auto &p : kSvgTags) if (t.name == p[0]) { t.name = p[1]; return; } }
static void adjust_svg_attrs(Token &t) { for (auto &a : t.attrs) for (auto &p : kSvgAttrs) if (a.name == p[0]) { a.name = p[1]; break; } }
static void adjust_mathml_attrs(Token &t) { for (auto &a : t.attrs) if (a.name == "definitionurl") a.name = "definitionURL"; }
struct ForeignAttr { const char *qname, *prefix, *local; NS ns; };
static const ForeignAttr kForeignAttrs[] = {
    {"xlink:actuate","xlink","actuate",NS::XLink},{"xlink:arcrole","xlink","arcrole",NS::XLink},{"xlink:href","xlink","href",NS::XLink},
    {"xlink:role","xlink","role",NS::XLink},{"xlink:show","xlink","show",NS::XLink},{"xlink:title","xlink","title",NS::XLink},
    {"xlink:type","xlink","type",NS::XLink},{"xml:lang","xml","lang",NS::XML},{"xml:space","xml","space",NS::XML},
    {"xmlns","","xmlns",NS::XMLNS},{"xmlns:xlink","xmlns","xlink",NS::XMLNS}};

// ---- element categories
bool TreeBuilder::is_special(const Element *e) const {
    if (e->ns == NS::HTML) return in(e->local_name, L("address","applet","area","article","aside","base","basefont","bgsound","blockquote",
        "body","br","button","caption","center","col","colgroup","dd","details","dir","div","dl","dt","embed","fieldset","figcaption",
        "figure","footer","form","frame","frameset","h1","h2","h3","h4","h5","h6","head","header","hgroup","hr","html","iframe","img",
        "input","keygen","li","link","listing","main","marquee","menu","meta","nav","noembed","noframes","noscript","object","ol","p",
        "param","plaintext","pre","script","search","section","select","source","style","summary","table","tbody","td","template",
        "textarea","tfoot","th","thead","title","tr","track","ul","wbr","xmp"));
    if (e->ns == NS::MathML) return in(e->local_name, L("mi","mo","mn","ms","mtext","annotation-xml"));
    if (e->ns == NS::SVG) return in(e->local_name, L("foreignObject","desc","title"));
    return false;
}
bool TreeBuilder::is_mathml_text_ip(const Element *e) const { return e->ns == NS::MathML && in(e->local_name, L("mi","mo","mn","ms","mtext")); }
bool TreeBuilder::is_html_ip(const Element *e) const {
    if (e->ns == NS::MathML && e->local_name == "annotation-xml") {
        const std::string *enc = e->attr("encoding");
        return enc && (ieq(*enc, "text/html") || ieq(*enc, "application/xhtml+xml"));
    }
    return e->ns == NS::SVG && in(e->local_name, L("foreignObject","desc","title"));
}
static bool scope_boundary(const Element *e, int kind) {
    if (kind == 3) return e->ns == NS::HTML && in(e->local_name, L("html","table","template"));
    if (e->ns == NS::HTML && in(e->local_name, L("applet","caption","html","table","td","th","marquee","object","select","template"))) return true;
    if (e->ns == NS::MathML && in(e->local_name, L("mi","mo","mn","ms","mtext","annotation-xml"))) return true;
    if (e->ns == NS::SVG && in(e->local_name, L("foreignObject","desc","title"))) return true;
    if (kind == 1 && e->ns == NS::HTML && in(e->local_name, L("ol","ul"))) return true;
    if (kind == 2 && e->ns == NS::HTML && e->local_name == "button") return true;
    return false;
}
bool TreeBuilder::in_scope(const char *name, int kind) const {
    for (auto it = open_.rbegin(); it != open_.rend(); ++it) {
        if ((*it)->ns == NS::HTML && (*it)->local_name == name) return true;
        if (scope_boundary(*it, kind)) return false;
    }
    return false;
}
bool TreeBuilder::element_in_scope(const Element *e) const {
    for (auto it = open_.rbegin(); it != open_.rend(); ++it) { if (*it == e) return true; if (scope_boundary(*it, 0)) return false; }
    return false;
}
bool TreeBuilder::has_open(const char *name) const { for (auto *e : open_) if (e->is_html(name)) return true; return false; }
bool TreeBuilder::has_open_element(const Element *e) const { return std::find(open_.begin(), open_.end(), e) != open_.end(); }
void TreeBuilder::pop_until(const char *name) { while (!open_.empty()) { Element *e = open_.back(); pop_node(); if (e->is_html(name)) break; } }
void TreeBuilder::pop_until_one_of(const char *const *names) {
    while (!open_.empty()) { Element *e = open_.back(); pop_node(); if (e->ns == NS::HTML && name_in(e->local_name, names)) break; }
}
void TreeBuilder::remove_from_stack(const Element *e) { auto it = std::find(open_.begin(), open_.end(), e); if (it != open_.end()) open_.erase(it); }
void TreeBuilder::generate_implied_end_tags(const char *except) {
    while (Element *c = current()) {
        if (c->ns != NS::HTML || !in(c->local_name, L("dd","dt","li","optgroup","option","p","rb","rp","rt","rtc"))) return;
        if (except && c->local_name == except) return;
        pop_node();
    }
}
void TreeBuilder::generate_implied_end_tags_thoroughly() {
    while (Element *c = current()) {
        if (c->ns != NS::HTML || !in(c->local_name, L("caption","colgroup","dd","dt","li","optgroup","option","p","rb","rp","rt","rtc",
                                                      "tbody","td","tfoot","th","thead","tr"))) return;
        pop_node();
    }
}
void TreeBuilder::close_p() { generate_implied_end_tags("p"); pop_until("p"); }

// ---- the appropriate place for inserting a node (with foster parenting and template contents)
TreeBuilder::Loc TreeBuilder::appropriate_place(Node *override_target) {
    Node *target = override_target ? override_target : current();
    Loc loc{target, nullptr};
    Element *te = target && target->is_element() ? target->as_element() : nullptr;
    if (foster_ && te && te->ns == NS::HTML && in(te->local_name, L("table","tbody","tfoot","thead","tr"))) {
        int last_template = -1, last_table = -1;
        for (int i = static_cast<int>(open_.size()) - 1; i >= 0; --i) {
            if (last_template < 0 && open_[i]->is_html("template")) last_template = i;
            if (last_table < 0 && open_[i]->is_html("table")) last_table = i;
        }
        if (last_template >= 0 && (last_table < 0 || last_template > last_table)) loc = {open_[last_template], nullptr};
        else if (last_table < 0) loc = {open_[0], nullptr};
        else if (open_[last_table]->parent) loc = {open_[last_table]->parent, open_[last_table]};
        else loc = {open_[last_table - 1], nullptr};
    }
    if (loc.parent && loc.parent->is_element()) {
        Element *pe = loc.parent->as_element();
        if (pe->is_html("template") && pe->template_content) loc = {pe->template_content, nullptr};
    }
    return loc;
}
void TreeBuilder::insert_node_at(Node *n, Loc l) { if (l.parent) l.parent->insert_before(n, l.before); }
Element *TreeBuilder::create_element(const Token &t, NS ns) {
    Element *e = doc_->create_element(t.name, ns);
    for (const auto &a : t.attrs) {
        DomAttr d; d.name = a.name; d.value = a.value; d.ns = NS::None;
        if (ns != NS::HTML) for (const auto &f : kForeignAttrs) if (a.name == f.qname) { d.name = f.local; d.prefix = f.prefix; d.ns = f.ns; break; }
        e->attrs.push_back(std::move(d));
    }
    if (ns == NS::HTML && t.name == "template") {
        Node *frag = new Node(NodeType::DocumentFragment); frag->owner = doc_; frag->ref(); e->template_content = frag;
    }
    return e;
}
Element *TreeBuilder::insert_element(const Token &t, NS ns) {
    Loc l = appropriate_place();
    Element *e = create_element(t, ns);
    insert_node_at(e, l);
    if (!l.parent) { e->ref(); e->unref(); }   // nowhere to go (cannot happen in practice): freed
    open_.push_back(e);
    return e;
}
Element *TreeBuilder::insert_html(const char *name) { Token t; t.type = Token::StartTag; t.name = name; return insert_element(t); }
void TreeBuilder::insert_characters(const std::string &s) {
    Loc l = appropriate_place();
    if (!l.parent || l.parent->type == NodeType::Document) return;   // a Document cannot hold text
    Node *prev = l.before ? l.before->prev : l.parent->last_child;
    if (prev && prev->type == NodeType::Text) { prev->data += s; return; }
    insert_node_at(doc_->create_text(s), l);
}
void TreeBuilder::insert_comment(const Token &t, Node *where) {
    Node *c = doc_->create_comment(t.data);
    if (where) where->append_child(c); else insert_node_at(c, appropriate_place());
}
void TreeBuilder::insert_pi(const Token &t, Node *where) {
    auto *p = new ProcessingInstructionNode(); p->owner = doc_; p->target = t.name; p->data = t.data;
    if (where) where->append_child(p); else insert_node_at(p, appropriate_place());
}

// ---- customizable select: when an option is popped off the stack, its select's <selectedcontent> elements get a
// clone of the selected option's children (HTML "update descendant selectedcontent elements for an option")
static Node *deep_clone(const Node *n, Document *doc) {
    Node *c = nullptr;
    if (n->type == NodeType::Element) {
        const Element *e = reinterpret_cast<const Element *>(n);
        Element *ce = doc->create_element(e->local_name, e->ns);
        ce->attrs = e->attrs;
        c = ce;
    } else { c = new Node(n->type); c->owner = doc; c->data = n->data; }
    for (const Node *k = n->first_child; k; k = k->next) c->append_child(deep_clone(k, doc));
    return c;
}
static Element *nearest_ancestor_select(Element *el) {
    Element *optgroup = nullptr;
    for (Node *a = el->parent; a; a = a->parent) {
        if (!a->is_element()) continue;
        Element *ae = a->as_element();
        if (ae->ns != NS::HTML) continue;
        if (ae->local_name == "datalist" || ae->local_name == "hr" || ae->local_name == "option") return nullptr;
        if (ae->local_name == "optgroup") { if (optgroup) return nullptr; optgroup = ae; }
        if (ae->local_name == "select") return ae;
    }
    return nullptr;
}
static void collect(Node *n, const char *name, std::vector<Element *> &out) {
    for (Node *k = n->first_child; k; k = k->next) {
        if (k->is_element() && k->as_element()->is_html(name)) out.push_back(k->as_element());
        collect(k, name, out);
    }
}
// the select's selected option: the last option with "selected", else the first option that is not disabled
static Element *selected_option(Element *select) {
    std::vector<Element *> opts, mine;
    collect(select, "option", opts);
    for (Element *o : opts) if (nearest_ancestor_select(o) == select) mine.push_back(o);
    Element *last_sel = nullptr, *first_enabled = nullptr;
    for (Element *o : mine) { if (o->has_attr("selected")) last_sel = o; if (!first_enabled && !o->has_attr("disabled")) first_enabled = o; }
    return last_sel ? last_sel : first_enabled;
}
void TreeBuilder::option_popped(Element *option) {
    Element *select = nearest_ancestor_select(option);
    if (!select || select->has_attr("multiple")) return;
    if (selected_option(select) != option) return;
    std::vector<Element *> sc;
    collect(select, "selectedcontent", sc);
    for (Element *c : sc) {
        while (c->first_child) c->remove_child(c->first_child);
        for (const Node *k = option->first_child; k; k = k->next) c->append_child(deep_clone(k, doc_));
    }
}
void TreeBuilder::pop_node() {
    Element *e = open_.back();
    open_.pop_back();
    if (e->is_html("option")) option_popped(e);
}

// ---- the list of active formatting elements
int TreeBuilder::afe_index(const Element *e) const { for (int i = static_cast<int>(afe_.size()) - 1; i >= 0; --i) if (afe_[i].el == e) return i; return -1; }
void TreeBuilder::push_afe(Element *e, const Token &t) {
    // Noah's Ark: at most three entries with the same tag name, namespace and attributes after the last marker
    int same = 0, first_same = -1;
    for (int i = static_cast<int>(afe_.size()) - 1; i >= 0 && afe_[i].el; --i) {
        const Element *o = afe_[i].el;
        if (o->local_name != e->local_name || o->ns != e->ns || o->attrs.size() != e->attrs.size()) continue;
        bool eq = true;
        for (const auto &a : e->attrs) { const std::string *v = nullptr; for (const auto &b : o->attrs) if (b.name == a.name && b.ns == a.ns) v = &b.value; if (!v || *v != a.value) { eq = false; break; } }
        if (eq) { ++same; first_same = i; }
    }
    if (same >= 3) afe_.erase(afe_.begin() + first_same);
    afe_.push_back({e, t});
}
void TreeBuilder::clear_afe_to_marker() { while (!afe_.empty()) { const bool m = afe_.back().el == nullptr; afe_.pop_back(); if (m) break; } }
void TreeBuilder::reconstruct_afe() {
    if (afe_.empty()) return;
    int i = static_cast<int>(afe_.size()) - 1;
    if (!afe_[i].el || has_open_element(afe_[i].el)) return;
    while (i > 0) { --i; if (!afe_[i].el || has_open_element(afe_[i].el)) { ++i; break; } }
    for (; i < static_cast<int>(afe_.size()); ++i) {
        Element *e = insert_element(afe_[i].tok);
        afe_[i].el = e;
    }
}

// ---- reset the insertion mode appropriately
void TreeBuilder::reset_insertion_mode() {
    for (int i = static_cast<int>(open_.size()) - 1; i >= 0; --i) {
        const bool last = i == 0;
        Element *node = (last && context_) ? context_ : open_[i];
        if (node->ns != NS::HTML) { if (last) { mode_ = InBody; return; } continue; }
        const std::string &n = node->local_name;
        if (in(n, L("td","th")) && !last) { mode_ = InCell; return; }
        if (n == "tr") { mode_ = InRow; return; }
        if (in(n, L("tbody","thead","tfoot"))) { mode_ = InTableBody; return; }
        if (n == "caption") { mode_ = InCaption; return; }
        if (n == "colgroup") { mode_ = InColumnGroup; return; }
        if (n == "table") { mode_ = InTable; return; }
        if (n == "template") { mode_ = tmpl_modes_.empty() ? InBody : tmpl_modes_.back(); return; }
        if (n == "head" && !last) { mode_ = InHead; return; }
        if (n == "body") { mode_ = InBody; return; }
        if (n == "frameset") { mode_ = InFrameset; return; }
        if (n == "html") { mode_ = head_ ? AfterHead : BeforeHead; return; }
        if (last) { mode_ = InBody; return; }
    }
    mode_ = InBody;
}
void TreeBuilder::generic_raw_text(Token &t, Tokenizer::State st) {
    insert_element(t);
    tok_->set_state(st);
    orig_mode_ = mode_;
    mode_ = TextMode;
}

// ---- 13.2.6.4.1 initial
void TreeBuilder::m_initial(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) return;
    if (t.type == Token::Comment) { insert_comment(t, doc_); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t, doc_); return; }
    if (t.type == Token::Doctype) {
        auto *dt = new DocumentTypeNode(); dt->owner = doc_;
        dt->data = t.name_missing ? "" : t.name;
        dt->public_id = t.public_missing ? "" : t.public_id; dt->system_id = t.system_missing ? "" : t.system_id;
        // the serializer needs to know whether the ids were present at all
        if (!t.public_missing) dt->public_id = "\x01" + dt->public_id;
        if (!t.system_missing) dt->system_id = "\x01" + dt->system_id;
        doc_->append_child(dt);
        static const char *const kQuirksPrefix[] = {"+//Silmaril//dtd html Pro v0r11 19970101//","-//AS//DTD HTML 3.0 asWedit + extensions//",
            "-//AdvaSoft Ltd//DTD HTML 3.0 asWedit + extensions//","-//IETF//DTD HTML 2.0 Level 1//","-//IETF//DTD HTML 2.0 Level 2//",
            "-//IETF//DTD HTML 2.0 Strict Level 1//","-//IETF//DTD HTML 2.0 Strict Level 2//","-//IETF//DTD HTML 2.0 Strict//","-//IETF//DTD HTML 2.0//",
            "-//IETF//DTD HTML 2.1E//","-//IETF//DTD HTML 3.0//","-//IETF//DTD HTML 3.2 Final//","-//IETF//DTD HTML 3.2//","-//IETF//DTD HTML 3//",
            "-//IETF//DTD HTML Level 0//","-//IETF//DTD HTML Level 1//","-//IETF//DTD HTML Level 2//","-//IETF//DTD HTML Level 3//",
            "-//IETF//DTD HTML Strict Level 0//","-//IETF//DTD HTML Strict Level 1//","-//IETF//DTD HTML Strict Level 2//","-//IETF//DTD HTML Strict Level 3//",
            "-//IETF//DTD HTML Strict//","-//IETF//DTD HTML//","-//Metrius//DTD Metrius Presentational//","-//Microsoft//DTD Internet Explorer 2.0 HTML Strict//",
            "-//Microsoft//DTD Internet Explorer 2.0 HTML//","-//Microsoft//DTD Internet Explorer 2.0 Tables//","-//Microsoft//DTD Internet Explorer 3.0 HTML Strict//",
            "-//Microsoft//DTD Internet Explorer 3.0 HTML//","-//Microsoft//DTD Internet Explorer 3.0 Tables//","-//Netscape Comm. Corp.//DTD HTML//",
            "-//Netscape Comm. Corp.//DTD Strict HTML//","-//O'Reilly and Associates//DTD HTML 2.0//","-//O'Reilly and Associates//DTD HTML Extended 1.0//",
            "-//O'Reilly and Associates//DTD HTML Extended Relaxed 1.0//","-//SQ//DTD HTML 2.0 HoTMetaL + extensions//",
            "-//SoftQuad Software//DTD HoTMetaL PRO 6.0::19990601::extensions to HTML 4.0//","-//SoftQuad//DTD HoTMetaL PRO 4.0::19971010::extensions to HTML 4.0//",
            "-//Spyglass//DTD HTML 2.0 Extended//","-//Sun Microsystems Corp.//DTD HotJava HTML//","-//Sun Microsystems Corp.//DTD HotJava Strict HTML//",
            "-//W3C//DTD HTML 3 1995-03-24//","-//W3C//DTD HTML 3.2 Draft//","-//W3C//DTD HTML 3.2 Final//","-//W3C//DTD HTML 3.2//","-//W3C//DTD HTML 3.2S Draft//",
            "-//W3C//DTD HTML 4.0 Frameset//","-//W3C//DTD HTML 4.0 Transitional//","-//W3C//DTD HTML Experimental 19960712//","-//W3C//DTD HTML Experimental 970421//",
            "-//W3C//DTD W3 HTML//","-//W3O//DTD W3 HTML 3.0//","-//WebTechs//DTD Mozilla HTML 2.0//","-//WebTechs//DTD Mozilla HTML//", nullptr};
        const std::string &pub = t.public_id, &sys = t.system_id;
        const bool sys_missing_or_empty = t.system_missing || sys.empty();
        bool quirks = t.force_quirks || t.name != "html" ||
                      (!t.public_missing && (ieq(pub, "-//W3O//DTD W3 HTML Strict 3.0//EN//") || ieq(pub, "-/W3C/DTD HTML 4.0 Transitional/EN") || ieq(pub, "HTML"))) ||
                      (!t.system_missing && ieq(sys, "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd"));
        if (!quirks && !t.public_missing) {
            for (int i = 0; kQuirksPrefix[i]; ++i) if (istarts(pub, kQuirksPrefix[i])) { quirks = true; break; }
            if (!quirks && sys_missing_or_empty && (istarts(pub, "-//W3C//DTD HTML 4.01 Frameset//") || istarts(pub, "-//W3C//DTD HTML 4.01 Transitional//"))) quirks = true;
        }
        if (quirks) doc_->quirks = QuirksMode::Quirks;
        else if (!t.public_missing && (istarts(pub, "-//W3C//DTD XHTML 1.0 Frameset//") || istarts(pub, "-//W3C//DTD XHTML 1.0 Transitional//") ||
                 (!sys_missing_or_empty && (istarts(pub, "-//W3C//DTD HTML 4.01 Frameset//") || istarts(pub, "-//W3C//DTD HTML 4.01 Transitional//")))))
            doc_->quirks = QuirksMode::LimitedQuirks;
        mode_ = BeforeHtml;
        return;
    }
    doc_->quirks = QuirksMode::Quirks;   // not an iframe srcdoc document
    mode_ = BeforeHtml;
    process(t);
}
// ---- 13.2.6.4.2 before html
void TreeBuilder::m_before_html(Token &t) {
    if (t.type == Token::Doctype) return;
    if (t.type == Token::Comment) { insert_comment(t, doc_); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t, doc_); return; }
    if (t.type == Token::Character && is_ws_str(t.data)) return;
    if (t.type == Token::StartTag && t.name == "html") { Element *e = create_element(t, NS::HTML); doc_->append_child(e); open_.push_back(e); mode_ = BeforeHead; return; }
    if (t.type == Token::EndTag && !in(t.name, L("head","body","html","br"))) return;
    Token h; h.type = Token::StartTag; h.name = "html";
    Element *e = create_element(h, NS::HTML); doc_->append_child(e); open_.push_back(e);
    mode_ = BeforeHead;
    process(t);
}
// ---- 13.2.6.4.3 before head
void TreeBuilder::m_before_head(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) return;
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::StartTag && t.name == "head") { head_ = insert_element(t); mode_ = InHead; return; }
    if (t.type == Token::EndTag && !in(t.name, L("head","body","html","br"))) return;
    head_ = insert_html("head");
    mode_ = InHead;
    process(t);
}
// ---- 13.2.6.4.4 in head
void TreeBuilder::m_in_head(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) { insert_characters(t.data); return; }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag) {
        if (t.name == "html") { m_in_body(t); return; }
        if (in(t.name, L("base","basefont","bgsound","link"))) { insert_element(t); pop_node(); return; }
        if (t.name == "meta") { insert_element(t); pop_node(); return; }
        if (t.name == "title") { generic_raw_text(t, Tokenizer::RCDATA); return; }
        if ((t.name == "noscript" && scripting_) || in(t.name, L("noframes","style"))) { generic_raw_text(t, Tokenizer::RAWTEXT); return; }
        if (t.name == "noscript") { insert_element(t); mode_ = InHeadNoscript; return; }
        if (t.name == "script") {
            Loc l = appropriate_place();
            Element *e = create_element(t, NS::HTML);
            insert_node_at(e, l); open_.push_back(e);
            tok_->set_state(Tokenizer::ScriptData);
            orig_mode_ = mode_; mode_ = TextMode;
            return;
        }
        if (t.name == "template") {
            insert_element(t);
            afe_.push_back({nullptr, Token()});
            frameset_ok_ = false;
            mode_ = InTemplate;
            tmpl_modes_.push_back(InTemplate);
            return;
        }
        if (t.name == "head") return;
    }
    if (t.type == Token::EndTag) {
        if (t.name == "head") { pop_node(); mode_ = AfterHead; return; }
        if (t.name == "template") {
            if (!has_open("template")) return;
            generate_implied_end_tags_thoroughly();
            pop_until("template");
            clear_afe_to_marker();
            if (!tmpl_modes_.empty()) tmpl_modes_.pop_back();
            reset_insertion_mode();
            return;
        }
        if (!in(t.name, L("body","html","br"))) return;
    }
    pop_node();   // the head
    mode_ = AfterHead;
    process(t);
}
// ---- 13.2.6.4.5 in head noscript
void TreeBuilder::m_in_head_noscript(Token &t) {
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::EndTag && t.name == "noscript") { pop_node(); mode_ = InHead; return; }
    if ((t.type == Token::Character && is_ws_str(t.data)) || t.type == Token::Comment || t.type == Token::ProcessingInstruction ||
        (t.type == Token::StartTag && in(t.name, L("basefont","bgsound","link","meta","noframes","style")))) { m_in_head(t); return; }
    if (t.type == Token::EndTag && t.name != "br") return;
    if (t.type == Token::StartTag && in(t.name, L("head","noscript"))) return;
    pop_node();
    mode_ = InHead;
    process(t);
}
// ---- 13.2.6.4.6 after head
void TreeBuilder::m_after_head(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) { insert_characters(t.data); return; }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag) {
        if (t.name == "html") { m_in_body(t); return; }
        if (t.name == "body") { insert_element(t); frameset_ok_ = false; mode_ = InBody; return; }
        if (t.name == "frameset") { insert_element(t); mode_ = InFrameset; return; }
        if (in(t.name, L("base","basefont","bgsound","link","meta","noframes","script","style","template","title"))) {
            open_.push_back(head_);
            m_in_head(t);
            remove_from_stack(head_);
            return;
        }
        if (t.name == "head") return;
    }
    if (t.type == Token::EndTag) {
        if (t.name == "template") { m_in_head(t); return; }
        if (!in(t.name, L("body","html","br"))) return;
    }
    insert_html("body");
    frameset_ok_ = true;
    mode_ = InBody;
    process(t);
}

// ---- 13.2.6.4.7 in body
void TreeBuilder::in_body_any_other_end_tag(Token &t) {
    for (int i = static_cast<int>(open_.size()) - 1; i >= 0; --i) {
        Element *node = open_[i];
        if (node->ns == NS::HTML && node->local_name == t.name) {
            generate_implied_end_tags(t.name.c_str());
            while (open_.size() > static_cast<size_t>(i)) pop_node();
            return;
        }
        if (is_special(node)) return;
    }
}
static const char *const kBodyEndOk[] = {"dd","dt","li","optgroup","option","p","rb","rp","rt","rtc","tbody","td","tfoot","th","thead","tr","body","html",nullptr};
void TreeBuilder::m_in_body(Token &t) {
    switch (t.type) {
    case Token::Character: {
        if (t.data.size() == 1 && t.data[0] == '\0') return;
        std::string s; for (char ch : t.data) if (ch != '\0') s += ch;   // NULLs are parse errors, ignored
        if (s.empty()) return;
        reconstruct_afe();
        insert_characters(s);
        if (!is_ws_str(s)) frameset_ok_ = false;
        return;
    }
    case Token::Comment: insert_comment(t); return;
    case Token::ProcessingInstruction: insert_pi(t); return;
    case Token::Doctype: return;
    case Token::EndOfFile:
        if (!tmpl_modes_.empty()) { m_in_template(t); return; }
        stop_parsing();
        return;
    case Token::StartTag: break;
    case Token::EndTag: break;
    }
    const std::string &n = t.name;
    if (t.type == Token::StartTag) {
        if (n == "html") {
            if (has_open("template")) return;
            Element *h = open_.front();
            for (const auto &a : t.attrs) if (!h->has_attr(a.name)) h->attrs.push_back({a.name, a.value, NS::None, ""});
            return;
        }
        if (in(n, L("base","basefont","bgsound","link","meta","noframes","script","style","template","title"))) { m_in_head(t); return; }
        if (n == "body") {
            if (open_.size() == 1 || !open_[1]->is_html("body") || has_open("template")) return;
            frameset_ok_ = false;
            Element *b = open_[1];
            for (const auto &a : t.attrs) if (!b->has_attr(a.name)) b->attrs.push_back({a.name, a.value, NS::None, ""});
            return;
        }
        if (n == "frameset") {
            if (open_.size() == 1 || !open_[1]->is_html("body")) return;
            if (!frameset_ok_) return;
            Element *b = open_[1];
            if (b->parent) b->parent->remove_child(b);
            while (open_.size() > 1) pop_node();
            insert_element(t);
            mode_ = InFrameset;
            return;
        }
        if (in(n, L("address","article","aside","blockquote","center","details","dialog","dir","div","dl","fieldset","figcaption","figure",
                    "footer","header","hgroup","main","menu","nav","ol","p","search","section","summary","ul"))) {
            if (in_scope("p", 2)) close_p();
            insert_element(t);
            return;
        }
        if (in(n, L("h1","h2","h3","h4","h5","h6"))) {
            if (in_scope("p", 2)) close_p();
            if (Element *c = current()) if (c->ns == NS::HTML && in(c->local_name, L("h1","h2","h3","h4","h5","h6"))) pop_node();
            insert_element(t);
            return;
        }
        if (in(n, L("pre","listing"))) {
            if (in_scope("p", 2)) close_p();
            insert_element(t);
            skip_lf_ = true;
            frameset_ok_ = false;
            return;
        }
        if (n == "form") {
            const bool tmpl = parsing_template_contents();
            if (form_ && !tmpl) return;
            if (in_scope("p", 2)) close_p();
            Element *f = insert_element(t);
            if (!tmpl) form_ = f;
            return;
        }
        if (n == "li" || n == "dd" || n == "dt") {
            frameset_ok_ = false;
            for (int i = static_cast<int>(open_.size()) - 1; i >= 0; --i) {
                Element *node = open_[i];
                if (n == "li" && node->is_html("li")) { generate_implied_end_tags("li"); pop_until("li"); break; }
                if (n != "li" && node->is_html("dd")) { generate_implied_end_tags("dd"); pop_until("dd"); break; }
                if (n != "li" && node->is_html("dt")) { generate_implied_end_tags("dt"); pop_until("dt"); break; }
                if (is_special(node) && !(node->ns == NS::HTML && in(node->local_name, L("address","div","p")))) break;
            }
            if (in_scope("p", 2)) close_p();
            insert_element(t);
            return;
        }
        if (n == "plaintext") {
            if (in_scope("p", 2)) close_p();
            insert_element(t);
            tok_->set_state(Tokenizer::PLAINTEXT);
            return;
        }
        if (n == "button") {
            if (in_scope("button", 0)) { generate_implied_end_tags(); pop_until("button"); }
            reconstruct_afe();
            insert_element(t);
            frameset_ok_ = false;
            return;
        }
        if (n == "a") {
            for (int i = static_cast<int>(afe_.size()) - 1; i >= 0 && afe_[i].el; --i) {
                if (afe_[i].el->is_html("a")) {
                    Element *a = afe_[i].el;
                    Token end; end.type = Token::EndTag; end.name = "a";
                    bool ft = false; adoption_agency(end, ft); if (ft) in_body_any_other_end_tag(end);
                    const int k = afe_index(a); if (k >= 0) afe_.erase(afe_.begin() + k);
                    remove_from_stack(a);
                    break;
                }
            }
            reconstruct_afe();
            Element *e = insert_element(t);
            push_afe(e, t);
            return;
        }
        if (in(n, L("b","big","code","em","font","i","s","small","strike","strong","tt","u"))) {
            reconstruct_afe();
            Element *e = insert_element(t);
            push_afe(e, t);
            return;
        }
        if (n == "nobr") {
            reconstruct_afe();
            if (in_scope("nobr", 0)) {
                Token end; end.type = Token::EndTag; end.name = "nobr";
                bool ft = false; adoption_agency(end, ft); if (ft) in_body_any_other_end_tag(end);
                reconstruct_afe();
            }
            Element *e = insert_element(t);
            push_afe(e, t);
            return;
        }
        if (in(n, L("applet","marquee","object"))) {
            reconstruct_afe();
            insert_element(t);
            afe_.push_back({nullptr, Token()});
            frameset_ok_ = false;
            return;
        }
        if (n == "table") {
            if (doc_->quirks != QuirksMode::Quirks && in_scope("p", 2)) close_p();
            insert_element(t);
            frameset_ok_ = false;
            mode_ = InTable;
            return;
        }
        if (in(n, L("area","br","embed","img","keygen","wbr"))) {
            reconstruct_afe();
            insert_element(t); pop_node();
            frameset_ok_ = false;
            return;
        }
        if (n == "input") {
            if (context_ && context_->is_html("select")) return;
            if (in_scope("select", 0)) pop_until("select");
            reconstruct_afe();
            insert_element(t); pop_node();
            const std::string *ty = tok_attr(t, "type");
            if (!ty || !ieq(*ty, "hidden")) frameset_ok_ = false;
            return;
        }
        if (in(n, L("param","source","track"))) { insert_element(t); pop_node(); return; }
        if (n == "hr") {
            if (in_scope("p", 2)) close_p();
            if (in_scope("select", 0)) generate_implied_end_tags();
            insert_element(t); pop_node();
            frameset_ok_ = false;
            return;
        }
        if (n == "image") { t.name = "img"; m_in_body(t); return; }
        if (n == "textarea") {
            insert_element(t);
            skip_lf_ = true;
            tok_->set_state(Tokenizer::RCDATA);
            orig_mode_ = mode_;
            frameset_ok_ = false;
            mode_ = TextMode;
            return;
        }
        if (n == "xmp") {
            if (in_scope("p", 2)) close_p();
            reconstruct_afe();
            frameset_ok_ = false;
            generic_raw_text(t, Tokenizer::RAWTEXT);
            return;
        }
        if (n == "iframe") { frameset_ok_ = false; generic_raw_text(t, Tokenizer::RAWTEXT); return; }
        if (n == "noembed" || (n == "noscript" && scripting_)) { generic_raw_text(t, Tokenizer::RAWTEXT); return; }
        if (n == "select") {
            if (context_ && context_->is_html("select")) return;
            if (in_scope("select", 0)) { pop_until("select"); return; }
            reconstruct_afe();
            insert_element(t);
            frameset_ok_ = false;
            return;
        }
        if (n == "option") {
            if (in_scope("select", 0)) generate_implied_end_tags("optgroup");
            else if (Element *c = current()) if (c->is_html("option")) pop_node();
            reconstruct_afe();
            insert_element(t);
            return;
        }
        if (n == "optgroup") {
            if (in_scope("select", 0)) generate_implied_end_tags();
            else if (Element *c = current()) if (c->is_html("option")) pop_node();
            reconstruct_afe();
            insert_element(t);
            return;
        }
        if (in(n, L("rb","rtc"))) { if (in_scope("ruby", 0)) generate_implied_end_tags(); insert_element(t); return; }
        if (in(n, L("rp","rt"))) { if (in_scope("ruby", 0)) generate_implied_end_tags("rtc"); insert_element(t); return; }
        if (n == "math" || n == "svg") {
            reconstruct_afe();
            if (n == "math") adjust_mathml_attrs(t); else adjust_svg_attrs(t);
            insert_element(t, n == "math" ? NS::MathML : NS::SVG);
            if (t.self_closing) pop_node();
            return;
        }
        if (in(n, L("caption","col","colgroup","frame","head","tbody","td","tfoot","th","thead","tr"))) return;
        reconstruct_afe();
        insert_element(t);
        return;
    }
    // end tags
    if (n == "template") { m_in_head(t); return; }
    if (n == "body" || n == "html") {
        if (!in_scope("body", 0)) return;
        mode_ = AfterBody;
        if (n == "html") process(t);
        return;
    }
    if (in(n, L("address","article","aside","blockquote","button","center","details","dialog","dir","div","dl","fieldset","figcaption",
                "figure","footer","header","hgroup","listing","main","menu","nav","ol","pre","search","section","select","summary","ul"))) {
        if (!in_scope(n.c_str(), 0)) return;
        generate_implied_end_tags();
        pop_until(n.c_str());
        return;
    }
    if (n == "form") {
        if (!parsing_template_contents()) {
            Element *node = form_;
            form_ = nullptr;
            if (!node || !element_in_scope(node)) return;
            generate_implied_end_tags();
            remove_from_stack(node);
        } else {
            if (!in_scope("form", 0)) return;
            generate_implied_end_tags();
            pop_until("form");
        }
        return;
    }
    if (n == "p") {
        if (!in_scope("p", 2)) insert_html("p");
        close_p();
        return;
    }
    if (n == "li") {
        if (!in_scope("li", 1)) return;
        generate_implied_end_tags("li");
        pop_until("li");
        return;
    }
    if (n == "dd" || n == "dt") {
        if (!in_scope(n.c_str(), 0)) return;
        generate_implied_end_tags(n.c_str());
        pop_until(n.c_str());
        return;
    }
    if (in(n, L("h1","h2","h3","h4","h5","h6"))) {
        if (!in_scope("h1",0) && !in_scope("h2",0) && !in_scope("h3",0) && !in_scope("h4",0) && !in_scope("h5",0) && !in_scope("h6",0)) return;
        generate_implied_end_tags();
        static const char *const kH[] = {"h1","h2","h3","h4","h5","h6",nullptr};
        pop_until_one_of(kH);
        return;
    }
    if (in(n, L("a","b","big","code","em","font","i","nobr","s","small","strike","strong","tt","u"))) {
        bool ft = false; adoption_agency(t, ft); if (ft) in_body_any_other_end_tag(t);
        return;
    }
    if (in(n, L("applet","marquee","object"))) {
        if (!in_scope(n.c_str(), 0)) return;
        generate_implied_end_tags();
        pop_until(n.c_str());
        clear_afe_to_marker();
        return;
    }
    if (n == "br") { Token b; b.type = Token::StartTag; b.name = "br"; m_in_body(b); return; }
    in_body_any_other_end_tag(t);
}

// ---- the adoption agency algorithm (parser sanitizer configuration null)
void TreeBuilder::adoption_agency(Token &t, bool &fallthrough) {
    fallthrough = false;
    const std::string subject = t.name;
    if (Element *c = current()) if (c->is_html(subject.c_str()) && afe_index(c) < 0) { pop_node(); return; }
    for (int outer = 0; outer < 8; ++outer) {
        int fi = -1;
        for (int i = static_cast<int>(afe_.size()) - 1; i >= 0 && afe_[i].el; --i) if (afe_[i].el->is_html(subject.c_str())) { fi = i; break; }
        if (fi < 0) { fallthrough = true; return; }
        Element *fe = afe_[fi].el;
        if (!has_open_element(fe)) { afe_.erase(afe_.begin() + fi); return; }
        if (!element_in_scope(fe)) return;
        const int fe_pos = static_cast<int>(std::find(open_.begin(), open_.end(), fe) - open_.begin());
        Element *furthest = nullptr; int fb_pos = -1;
        for (int i = fe_pos + 1; i < static_cast<int>(open_.size()); ++i) if (is_special(open_[i])) { furthest = open_[i]; fb_pos = i; break; }
        if (!furthest) {
            while (open_.size() > static_cast<size_t>(fe_pos)) pop_node();
            afe_.erase(afe_.begin() + afe_index(fe));
            return;
        }
        Element *common = open_[fe_pos - 1];
        int bookmark = afe_index(fe);
        Element *node = furthest, *last = furthest;
        int node_pos = fb_pos;
        for (int inner = 1;; ++inner) {
            --node_pos;
            node = open_[node_pos];
            if (node == fe) break;
            int ni = afe_index(node);
            if (inner > 3 && ni >= 0) { afe_.erase(afe_.begin() + ni); if (ni < bookmark) --bookmark; ni = -1; }
            if (ni < 0) { open_.erase(open_.begin() + node_pos); continue; }
            Element *ne = create_element(afe_[ni].tok, NS::HTML);
            afe_[ni].el = ne;
            open_[node_pos] = ne;
            node = ne;
            if (last == furthest) bookmark = ni + 1;
            node->append_child(last);   // moves it (append_child holds it while unlinking from its old parent)
            last = node;
        }
        {   // insert last at the appropriate place for common ancestor
            insert_node_at(last, appropriate_place(common));   // a move when it already has a parent
        }
        Element *ne = create_element(afe_[afe_index(fe)].tok, NS::HTML);
        while (furthest->first_child) ne->append_child(furthest->first_child);
        furthest->append_child(ne);
        const int fidx = afe_index(fe);
        Fmt entry{ne, afe_[fidx].tok};
        afe_.erase(afe_.begin() + fidx);
        if (fidx < bookmark) --bookmark;
        if (bookmark > static_cast<int>(afe_.size())) bookmark = static_cast<int>(afe_.size());
        afe_.insert(afe_.begin() + bookmark, entry);
        remove_from_stack(fe);
        const int fb_now = static_cast<int>(std::find(open_.begin(), open_.end(), furthest) - open_.begin());
        open_.insert(open_.begin() + fb_now + 1, ne);
    }
}

// ---- 13.2.6.4.8 text
void TreeBuilder::m_text(Token &t) {
    if (t.type == Token::Character) { insert_characters(t.data); return; }
    if (t.type == Token::EndOfFile) { pop_node(); mode_ = orig_mode_; process(t); return; }
    if (t.type == Token::EndTag) { pop_node(); mode_ = orig_mode_; return; }
}

// ---- 13.2.6.4.9 in table
void TreeBuilder::clear_stack_to_table_context() { while (Element *c = current()) { if (c->ns == NS::HTML && in(c->local_name, L("table","template","html"))) return; pop_node(); } }
void TreeBuilder::clear_stack_to_table_body_context() { while (Element *c = current()) { if (c->ns == NS::HTML && in(c->local_name, L("tbody","tfoot","thead","template","html"))) return; pop_node(); } }
void TreeBuilder::clear_stack_to_table_row_context() { while (Element *c = current()) { if (c->ns == NS::HTML && in(c->local_name, L("tr","template","html"))) return; pop_node(); } }
void TreeBuilder::m_in_table(Token &t) {
    Element *c = current();
    if (t.type == Token::Character && c && c->ns == NS::HTML && in(c->local_name, L("table","tbody","template","tfoot","thead","tr"))) {
        pending_table_chars_.clear(); pending_table_nonws_ = false;
        orig_mode_ = mode_; mode_ = InTableText;
        process(t);
        return;
    }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag) {
        const std::string &n = t.name;
        if (n == "caption") { clear_stack_to_table_context(); afe_.push_back({nullptr, Token()}); insert_element(t); mode_ = InCaption; return; }
        if (n == "colgroup") { clear_stack_to_table_context(); insert_element(t); mode_ = InColumnGroup; return; }
        if (n == "col") { clear_stack_to_table_context(); insert_html("colgroup"); mode_ = InColumnGroup; process(t); return; }
        if (in(n, L("tbody","tfoot","thead"))) { clear_stack_to_table_context(); insert_element(t); mode_ = InTableBody; return; }
        if (in(n, L("td","th","tr"))) { clear_stack_to_table_context(); insert_html("tbody"); mode_ = InTableBody; process(t); return; }
        if (n == "table") { if (!in_scope("table", 3)) return; pop_until("table"); reset_insertion_mode(); process(t); return; }
        if (in(n, L("style","script","template"))) { m_in_head(t); return; }
        if (n == "input") {
            const std::string *ty = tok_attr(t, "type");
            if (ty && ieq(*ty, "hidden")) { insert_element(t); pop_node(); return; }
        }
        if (n == "form") {
            if (form_ && !parsing_template_contents()) return;
            Element *f = insert_element(t);
            if (!parsing_template_contents()) form_ = f;
            pop_node();
            return;
        }
    }
    if (t.type == Token::EndTag) {
        const std::string &n = t.name;
        if (n == "table") { if (!in_scope("table", 3)) return; pop_until("table"); reset_insertion_mode(); return; }
        if (in(n, L("body","caption","col","colgroup","html","tbody","td","tfoot","th","thead","tr"))) return;
        if (n == "template") { m_in_head(t); return; }
    }
    if (t.type == Token::EndOfFile) { m_in_body(t); return; }
    // anything else: in body, with foster parenting
    foster_ = true;
    m_in_body(t);
    foster_ = false;
}
// ---- 13.2.6.4.10 in table text
void TreeBuilder::m_in_table_text(Token &t) {
    if (t.type == Token::Character) {
        for (char ch : t.data) {
            if (ch == '\0') continue;
            pending_table_chars_ += ch;
            if (!(ch == '\t' || ch == '\n' || ch == '\f' || ch == '\r' || ch == ' ')) pending_table_nonws_ = true;
        }
        return;
    }
    if (!pending_table_chars_.empty()) {
        if (pending_table_nonws_) {   // reprocess as "anything else" in the in table mode: foster parented
            foster_ = true;
            reconstruct_afe();
            insert_characters(pending_table_chars_);
            frameset_ok_ = false;
            foster_ = false;
        } else insert_characters(pending_table_chars_);
        pending_table_chars_.clear();
    }
    mode_ = orig_mode_;
    process(t);
}
// ---- 13.2.6.4.11 in caption
void TreeBuilder::m_in_caption(Token &t) {
    const bool close_tags = (t.type == Token::StartTag && in(t.name, L("caption","col","colgroup","tbody","td","tfoot","th","thead","tr"))) ||
                            (t.type == Token::EndTag && t.name == "table");
    if ((t.type == Token::EndTag && t.name == "caption") || close_tags) {
        if (!in_scope("caption", 3)) return;
        generate_implied_end_tags();
        pop_until("caption");
        clear_afe_to_marker();
        mode_ = InTable;
        if (close_tags) process(t);
        return;
    }
    if (t.type == Token::EndTag && in(t.name, L("body","col","colgroup","html","tbody","td","tfoot","th","thead","tr"))) return;
    m_in_body(t);
}
// ---- 13.2.6.4.12 in column group
void TreeBuilder::m_in_column_group(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) { insert_characters(t.data); return; }
    if (t.type == Token::Character) {   // split: leading whitespace stays here, the rest goes on
        size_t k = 0; while (k < t.data.size() && (t.data[k] == ' ' || t.data[k] == '\t' || t.data[k] == '\n' || t.data[k] == '\f' || t.data[k] == '\r')) ++k;
        if (k) { insert_characters(t.data.substr(0, k)); t.data = t.data.substr(k); }
    }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::StartTag && t.name == "col") { insert_element(t); pop_node(); return; }
    if (t.type == Token::EndTag && t.name == "colgroup") { if (!current() || !current()->is_html("colgroup")) return; pop_node(); mode_ = InTable; return; }
    if (t.type == Token::EndTag && t.name == "col") return;
    if ((t.type == Token::StartTag || t.type == Token::EndTag) && t.name == "template") { m_in_head(t); return; }
    if (t.type == Token::EndOfFile) { m_in_body(t); return; }
    if (!current() || !current()->is_html("colgroup")) return;
    pop_node();
    mode_ = InTable;
    process(t);
}
// ---- 13.2.6.4.13 in table body
void TreeBuilder::m_in_table_body(Token &t) {
    if (t.type == Token::StartTag && t.name == "tr") { clear_stack_to_table_body_context(); insert_element(t); mode_ = InRow; return; }
    if (t.type == Token::StartTag && in(t.name, L("th","td"))) { clear_stack_to_table_body_context(); insert_html("tr"); mode_ = InRow; process(t); return; }
    if (t.type == Token::EndTag && in(t.name, L("tbody","tfoot","thead"))) {
        if (!in_scope(t.name.c_str(), 3)) return;
        clear_stack_to_table_body_context(); pop_node(); mode_ = InTable; return;
    }
    if ((t.type == Token::StartTag && in(t.name, L("caption","col","colgroup","tbody","tfoot","thead"))) || (t.type == Token::EndTag && t.name == "table")) {
        if (!in_scope("tbody", 3) && !in_scope("thead", 3) && !in_scope("tfoot", 3)) return;
        clear_stack_to_table_body_context(); pop_node(); mode_ = InTable; process(t); return;
    }
    if (t.type == Token::EndTag && in(t.name, L("body","caption","col","colgroup","html","td","th","tr"))) return;
    m_in_table(t);
}
// ---- 13.2.6.4.14 in row
void TreeBuilder::m_in_row(Token &t) {
    if (t.type == Token::StartTag && in(t.name, L("th","td"))) {
        clear_stack_to_table_row_context(); insert_element(t); mode_ = InCell; afe_.push_back({nullptr, Token()}); return;
    }
    if (t.type == Token::EndTag && t.name == "tr") { if (!in_scope("tr", 3)) return; clear_stack_to_table_row_context(); pop_node(); mode_ = InTableBody; return; }
    if ((t.type == Token::StartTag && in(t.name, L("caption","col","colgroup","tbody","tfoot","thead","tr"))) || (t.type == Token::EndTag && t.name == "table")) {
        if (!in_scope("tr", 3)) return;
        clear_stack_to_table_row_context(); pop_node(); mode_ = InTableBody; process(t); return;
    }
    if (t.type == Token::EndTag && in(t.name, L("tbody","tfoot","thead"))) {
        if (!in_scope(t.name.c_str(), 3)) return;
        if (!in_scope("tr", 3)) return;
        clear_stack_to_table_row_context(); pop_node(); mode_ = InTableBody; process(t); return;
    }
    if (t.type == Token::EndTag && in(t.name, L("body","caption","col","colgroup","html","td","th"))) return;
    m_in_table(t);
}
// ---- 13.2.6.4.15 in cell
void TreeBuilder::close_cell() {
    generate_implied_end_tags();
    static const char *const kCell[] = {"td","th",nullptr};
    pop_until_one_of(kCell);
    clear_afe_to_marker();
    mode_ = InRow;
}
void TreeBuilder::m_in_cell(Token &t) {
    if (t.type == Token::EndTag && in(t.name, L("td","th"))) {
        if (!in_scope(t.name.c_str(), 3)) return;
        generate_implied_end_tags();
        pop_until(t.name.c_str());
        clear_afe_to_marker();
        mode_ = InRow;
        return;
    }
    if (t.type == Token::StartTag && in(t.name, L("caption","col","colgroup","tbody","td","tfoot","th","thead","tr"))) {
        if (!in_scope("td", 3) && !in_scope("th", 3)) return;
        close_cell(); process(t); return;
    }
    if (t.type == Token::EndTag && in(t.name, L("body","caption","col","colgroup","html"))) return;
    if (t.type == Token::EndTag && in(t.name, L("table","tbody","tfoot","thead","tr"))) {
        if (!in_scope(t.name.c_str(), 3)) return;
        close_cell(); process(t); return;
    }
    m_in_body(t);
}
// ---- 13.2.6.4.18 in template
void TreeBuilder::m_in_template(Token &t) {
    if (t.type == Token::Character || t.type == Token::Comment || t.type == Token::ProcessingInstruction || t.type == Token::Doctype) { m_in_body(t); return; }
    if ((t.type == Token::StartTag && in(t.name, L("base","basefont","bgsound","link","meta","noframes","script","style","template","title"))) ||
        (t.type == Token::EndTag && t.name == "template")) { m_in_head(t); return; }
    if (t.type == Token::StartTag) {
        Mode nm = InBody;
        if (in(t.name, L("caption","colgroup","tbody","tfoot","thead"))) nm = InTable;
        else if (t.name == "col") nm = InColumnGroup;
        else if (t.name == "tr") nm = InTableBody;
        else if (in(t.name, L("td","th"))) nm = InRow;
        if (!tmpl_modes_.empty()) tmpl_modes_.pop_back();
        tmpl_modes_.push_back(nm);
        mode_ = nm;
        process(t);
        return;
    }
    if (t.type == Token::EndTag) return;
    if (t.type == Token::EndOfFile) {
        if (!has_open("template")) { stop_parsing(); return; }
        pop_until("template");
        clear_afe_to_marker();
        if (!tmpl_modes_.empty()) tmpl_modes_.pop_back();
        reset_insertion_mode();
        process(t);
    }
}
// ---- 13.2.6.4.19 - 23 after body, in frameset, after frameset, after after body, after after frameset
void TreeBuilder::m_after_body(Token &t) {
    if (t.type == Token::Character && is_ws_str(t.data)) { m_in_body(t); return; }
    if (t.type == Token::Comment) { insert_comment(t, open_.front()); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t, open_.front()); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::EndTag && t.name == "html") { if (context_) return; mode_ = AfterAfterBody; return; }
    if (t.type == Token::EndOfFile) { stop_parsing(); return; }
    mode_ = InBody;
    process(t);
}
void TreeBuilder::m_in_frameset(Token &t) {
    if (t.type == Token::Character) { std::string w; for (char ch : t.data) if (ch == '\t' || ch == '\n' || ch == '\f' || ch == '\r' || ch == ' ') w += ch; if (!w.empty()) insert_characters(w); return; }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::StartTag && t.name == "frameset") { insert_element(t); return; }
    if (t.type == Token::EndTag && t.name == "frameset") {
        if (current() == open_.front()) return;
        pop_node();
        if (!context_ && !current()->is_html("frameset")) mode_ = AfterFrameset;
        return;
    }
    if (t.type == Token::StartTag && t.name == "frame") { insert_element(t); pop_node(); return; }
    if (t.type == Token::StartTag && t.name == "noframes") { m_in_head(t); return; }
    if (t.type == Token::EndOfFile) { stop_parsing(); return; }
}
void TreeBuilder::m_after_frameset(Token &t) {
    if (t.type == Token::Character) { std::string w; for (char ch : t.data) if (ch == '\t' || ch == '\n' || ch == '\f' || ch == '\r' || ch == ' ') w += ch; if (!w.empty()) insert_characters(w); return; }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    if (t.type == Token::StartTag && t.name == "html") { m_in_body(t); return; }
    if (t.type == Token::EndTag && t.name == "html") { mode_ = AfterAfterFrameset; return; }
    if (t.type == Token::StartTag && t.name == "noframes") { m_in_head(t); return; }
    if (t.type == Token::EndOfFile) { stop_parsing(); return; }
}
void TreeBuilder::m_after_after_body(Token &t) {
    if (t.type == Token::Comment) { insert_comment(t, doc_); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t, doc_); return; }
    if (t.type == Token::Doctype || (t.type == Token::Character && is_ws_str(t.data)) || (t.type == Token::StartTag && t.name == "html")) { m_in_body(t); return; }
    if (t.type == Token::EndOfFile) { stop_parsing(); return; }
    mode_ = InBody;
    process(t);
}
void TreeBuilder::m_after_after_frameset(Token &t) {
    if (t.type == Token::Comment) { insert_comment(t, doc_); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t, doc_); return; }
    if (t.type == Token::Doctype || (t.type == Token::Character && is_ws_str(t.data)) || (t.type == Token::StartTag && t.name == "html")) { m_in_body(t); return; }
    if (t.type == Token::EndOfFile) { stop_parsing(); return; }
    if (t.type == Token::StartTag && t.name == "noframes") { m_in_head(t); return; }
}

// ---- 13.2.6.5 the rules for parsing tokens in foreign content
void TreeBuilder::foreign_rules(Token &t) {
    if (t.type == Token::Character) {
        std::string s;
        for (char ch : t.data) { if (ch == '\0') s += "\xEF\xBF\xBD"; else s += ch; }
        insert_characters(s);
        if (!is_ws_str(t.data) && t.data.find_first_not_of(std::string("\0", 1)) != std::string::npos) {
            for (char ch : t.data) if (ch != '\0' && !(ch == '\t' || ch == '\n' || ch == '\f' || ch == '\r' || ch == ' ')) { frameset_ok_ = false; break; }
        }
        return;
    }
    if (t.type == Token::Comment) { insert_comment(t); return; }
    if (t.type == Token::ProcessingInstruction) { insert_pi(t); return; }
    if (t.type == Token::Doctype) return;
    auto breakout = [&]() {
        while (Element *c = current()) {
            if (c->ns == NS::HTML || is_mathml_text_ip(c) || is_html_ip(c)) break;
            pop_node();
        }
        html_rules(mode_, t);   // "reprocess ... according to the current insertion mode in HTML content"
    };
    if (t.type == Token::StartTag) {
        const std::string &n = t.name;
        if (in(n, L("b","big","blockquote","body","br","center","code","dd","div","dl","dt","em","embed","h1","h2","h3","h4","h5","h6",
                    "head","hr","i","img","li","listing","menu","meta","nobr","ol","p","pre","ruby","s","small","span","strong","strike",
                    "sub","sup","table","tt","u","ul","var")) ||
            (n == "font" && (tok_attr(t, "color") || tok_attr(t, "face") || tok_attr(t, "size")))) { breakout(); return; }
        Element *acn = adjusted_current();
        const NS ns = acn->ns;
        if (ns == NS::MathML) adjust_mathml_attrs(t);
        if (ns == NS::SVG) { adjust_svg_tag(t); adjust_svg_attrs(t); }
        insert_element(t, ns);
        if (t.self_closing) pop_node();
        return;
    }
    if (t.type == Token::EndTag) {
        if (t.name == "br" || t.name == "p") { breakout(); return; }
        if (t.name == "script" && current() && current()->is(NS::SVG, "script")) { pop_node(); return; }
        int i = static_cast<int>(open_.size()) - 1;
        Element *node = open_[i];
        auto lower_eq = [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) == 0; };
        while (true) {
            if (i == 0) return;
            if (lower_eq(node->local_name, t.name)) { while (open_.size() > static_cast<size_t>(i)) pop_node(); return; }
            --i;
            node = open_[i];
            if (node->ns == NS::HTML) { html_rules(mode_, t); return; }
        }
    }
}

// ---- 13.2.6 tree construction dispatcher
void TreeBuilder::html_rules(Mode m, Token &t) {
    switch (m) {
    case Initial: m_initial(t); break;              case BeforeHtml: m_before_html(t); break;
    case BeforeHead: m_before_head(t); break;       case InHead: m_in_head(t); break;
    case InHeadNoscript: m_in_head_noscript(t); break; case AfterHead: m_after_head(t); break;
    case InBody: m_in_body(t); break;               case TextMode: m_text(t); break;
    case InTable: m_in_table(t); break;             case InTableText: m_in_table_text(t); break;
    case InCaption: m_in_caption(t); break;         case InColumnGroup: m_in_column_group(t); break;
    case InTableBody: m_in_table_body(t); break;    case InRow: m_in_row(t); break;
    case InCell: m_in_cell(t); break;               case InTemplate: m_in_template(t); break;
    case AfterBody: m_after_body(t); break;         case InFrameset: m_in_frameset(t); break;
    case AfterFrameset: m_after_frameset(t); break; case AfterAfterBody: m_after_after_body(t); break;
    case AfterAfterFrameset: m_after_after_frameset(t); break;
    }
}
void TreeBuilder::process(Token &t) {
    if (stopped_) return;
    Element *acn = adjusted_current();
    const bool html =
        open_.empty() || !acn || acn->ns == NS::HTML ||
        (is_mathml_text_ip(acn) && t.type == Token::StartTag && t.name != "mglyph" && t.name != "malignmark") ||
        (is_mathml_text_ip(acn) && t.type == Token::Character) ||
        (acn->is(NS::MathML, "annotation-xml") && t.type == Token::StartTag && t.name == "svg") ||
        (is_html_ip(acn) && (t.type == Token::StartTag || t.type == Token::Character)) ||
        t.type == Token::EndOfFile;
    if (html) html_rules(mode_, t); else foreign_rules(t);
}
void TreeBuilder::run() {
    Token t;
    while (!stopped_ && tok_->next(t)) {
        if (skip_lf_) {
            skip_lf_ = false;
            if (t.type == Token::Character && !t.data.empty() && t.data[0] == '\n') { t.data.erase(0, 1); if (t.data.empty()) continue; }
        }
        // the tokenizer coalesces characters; tree construction treats whitespace and the rest separately
        if (t.type == Token::Character) {
            const std::string all = t.data;
            size_t i = 0;
            while (i < all.size() && !stopped_) {
                auto ws = [](char ch) { return ch == '\t' || ch == '\n' || ch == '\f' || ch == '\r' || ch == ' '; };
                const bool w = ws(all[i]);
                size_t j = i; while (j < all.size() && ws(all[j]) == w) ++j;
                Token c; c.type = Token::Character; c.data = all.substr(i, j - i);
                process(c);
                i = j;
            }
        } else process(t);
        // the tokenizer needs to know when CDATA sections are allowed (adjusted current node is foreign)
        Element *acn = adjusted_current();
        tok_->set_allow_cdata(acn && acn->ns != NS::HTML);
        if (t.type == Token::EndOfFile) break;
    }
    while (!open_.empty()) pop_node();
}
void TreeBuilder::parse(const std::string &html) {
    tok_.reset(new Tokenizer(html));
    run();
}
Element *TreeBuilder::parse_fragment(const std::string &html, const std::string &context_local, NS context_ns) {
    tok_.reset(new Tokenizer(html));
    context_ = doc_->create_element(context_local, context_ns);
    context_->ref();
    if (context_ns == NS::HTML) {
        const std::string &c = context_local;
        if (in(c, L("title","textarea"))) tok_->set_state(Tokenizer::RCDATA);
        else if (in(c, L("style","xmp","iframe","noembed","noframes"))) tok_->set_state(Tokenizer::RAWTEXT);
        else if (c == "script") tok_->set_state(Tokenizer::ScriptData);
        else if (c == "noscript" && scripting_) tok_->set_state(Tokenizer::RAWTEXT);
        else if (c == "plaintext") tok_->set_state(Tokenizer::PLAINTEXT);
    }
    Token h; h.type = Token::StartTag; h.name = "html";
    Element *root = create_element(h, NS::HTML);
    doc_->append_child(root);
    open_.push_back(root);
    if (context_->is_html("template")) tmpl_modes_.push_back(InTemplate);
    reset_insertion_mode();
    tok_->set_allow_cdata(context_ns != NS::HTML);
    run();
    context_->unref(); context_ = nullptr;
    return root;
}

// ---- the html5lib tree-test format
static const char *ns_prefix(NS n) { return n == NS::SVG ? "svg " : n == NS::MathML ? "math " : ""; }
static const char *attr_ns_prefix(NS n) { return n == NS::XLink ? "xlink " : n == NS::XML ? "xml " : n == NS::XMLNS ? "xmlns " : ""; }
std::string serialize_tree(const Node *n, int depth) {
    std::string out;
    for (const Node *c = n->first_child; c; c = c->next) {
        std::string ind = "| " + std::string(static_cast<size_t>(depth) * 2, ' ');
        if (c->type == NodeType::Element) {
            const Element *e = reinterpret_cast<const Element *>(c);
            out += ind + "<" + ns_prefix(e->ns) + e->local_name + ">\n";
            std::vector<std::pair<std::string, std::string>> as;
            for (const auto &a : e->attrs) as.push_back({std::string(attr_ns_prefix(a.ns)) + a.name, a.value});
            std::sort(as.begin(), as.end());
            for (const auto &a : as) out += ind + "  " + a.first + "=\"" + a.second + "\"\n";
            if (e->template_content) { out += ind + "  content\n"; out += serialize_tree(e->template_content, depth + 2); }
            out += serialize_tree(c, depth + 1);
        } else if (c->type == NodeType::Text) out += ind + "\"" + c->data + "\"\n";
        else if (c->type == NodeType::Comment) out += ind + "<!-- " + c->data + " -->\n";
        else if (c->type == NodeType::ProcessingInstruction) {
            const auto *p = static_cast<const ProcessingInstructionNode *>(c);
            out += ind + "<?" + p->target + " " + p->data + "?>\n";
        } else if (c->type == NodeType::DocumentType) {
            const auto *d = static_cast<const DocumentTypeNode *>(c);
            const bool hp = !d->public_id.empty() && d->public_id[0] == '\x01', hs = !d->system_id.empty() && d->system_id[0] == '\x01';
            out += ind + "<!DOCTYPE " + d->data;
            if (hp || hs) out += " \"" + (hp ? d->public_id.substr(1) : std::string()) + "\" \"" + (hs ? d->system_id.substr(1) : std::string()) + "\"";
            out += ">\n";
        }
    }
    return out;
}

} // namespace ppe
