// ppengine - Selectors Level 4 (parsing, specificity, matching).
#include "css_selectors.hpp"
#include "css_anb.hpp"
#include <algorithm>
#include <cstring>

namespace ppe { namespace css {

static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static bool ieq(const std::string &a, const std::string &b) { return lower(a) == lower(b); }

// ---------------------------------------------------------------- parsing
namespace {
struct P {
    const CVList &v; size_t i = 0; const SelectorContext &ctx;
    P(const CVList &l, const SelectorContext &c) : v(l), ctx(c) {}
    bool end() const { return i >= v.size(); }
    const ComponentValue *cur() const { return end() ? nullptr : &v[i]; }
    bool is_tok(Token::Type t) const { return !end() && v[i].kind == ComponentValue::Preserved && v[i].token.type == t; }
    bool is_delim(uint32_t d) const { return is_tok(Token::Delim) && v[i].token.delim == d; }
    bool is_delim_at(size_t k, uint32_t d) const { return k < v.size() && v[k].kind == ComponentValue::Preserved && v[k].token.type == Token::Delim && v[k].token.delim == d; }
    bool is_ws() const { return is_tok(Token::Whitespace); }
    void skip_ws() { while (is_ws()) ++i; }
};
bool parse_complex(P &p, ComplexSelector &out, bool relative);
bool parse_list_from(const CVList &v, SelectorList &out, const SelectorContext &ctx, bool relative, bool forgiving);

// a "[ns-prefix]? name" for type selectors and attributes; returns false if no such thing here
bool ns_prefix(P &p, SimpleSelector &s) {
    // forms: ident '|' , '*' '|' , '|'  (the '|' not followed by '=' when in an attribute: handled by the caller)
    const size_t save = p.i;
    if ((p.is_tok(Token::Ident) || p.is_delim('*')) && p.is_delim_at(p.i + 1, '|') && !p.is_delim_at(p.i + 2, '=')) {
        if (p.is_delim('*')) s.ns = SimpleSelector::NsAny;
        else {
            const std::string prefix = p.v[p.i].token.value;
            auto it = p.ctx.namespaces.find(prefix);
            if (it == p.ctx.namespaces.end()) return false;   // an undeclared prefix: invalid
            s.ns = SimpleSelector::NsNamed; s.ns_uri = it->second;
        }
        p.i += 2;
        return true;
    }
    if (p.is_delim('|') && !p.is_delim_at(p.i + 1, '=')) { s.ns = SimpleSelector::NsNone; ++p.i; return true; }
    p.i = save;
    return true;   // no prefix (still fine)
}
bool is_legacy_pseudo_element(const std::string &n) { return n == "before" || n == "after" || n == "first-line" || n == "first-letter"; }
bool known_pseudo_element(const std::string &n) {
    static const char *const k[] = {"before","after","first-line","first-letter","marker","placeholder","selection","backdrop",
        "file-selector-button","target-text","spelling-error","grammar-error","cue","cue-region","part","slotted","highlight",
        "view-transition","view-transition-group","view-transition-image-pair","view-transition-old","view-transition-new",
        "details-content","picker","picker-icon","checkmark","column","scroll-marker","scroll-marker-group","scroll-button", nullptr};
    if (n.rfind("-webkit-", 0) == 0) return true;
    for (int i = 0; k[i]; ++i) if (n == k[i]) return true;
    return false;
}
bool known_pseudo_class(const std::string &n) {
    static const char *const k[] = {"root","empty","first-child","last-child","only-child","first-of-type","last-of-type","only-of-type",
        "link","any-link","visited","hover","active","focus","focus-visible","focus-within","target","target-within","scope",
        "checked","indeterminate","default","disabled","enabled","required","optional","read-only","read-write","placeholder-shown",
        "valid","invalid","in-range","out-of-range","user-valid","user-invalid","defined","autofill","blank","current","past","future",
        "playing","paused","seeking","buffering","stalled","muted","volume-locked","fullscreen","modal","popover-open","open","closed",
        "picture-in-picture","local-link","host","state","heading", nullptr};
    if (n.rfind("-webkit-", 0) == 0) return true;
    for (int i = 0; k[i]; ++i) if (n == k[i]) return true;
    return false;
}
// one compound selector; returns false on a syntax error; empty if there is none here
bool parse_compound(P &p, Compound &c, std::string &pseudo_element, bool &any) {
    any = false;
    // type selector / universal (with an optional namespace prefix)
    {
        SimpleSelector s;
        const size_t save = p.i;
        if (!ns_prefix(p, s)) return false;
        if (p.is_tok(Token::Ident)) { s.kind = SimpleSelector::Type; s.name = lower(p.v[p.i].token.value); s.value = p.v[p.i].token.value; ++p.i; c.simples.push_back(s); any = true; }
        else if (p.is_delim('*')) { s.kind = SimpleSelector::Universal; ++p.i; c.simples.push_back(s); any = true; }
        else if (p.i != save) return false;   // a prefix with nothing after it
    }
    for (;;) {
        if (p.end()) return true;
        const ComponentValue &cv = p.v[p.i];
        if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Hash) {
            if (!pseudo_element.empty()) return false;
            if (!cv.token.hash_id) return false;
            SimpleSelector s; s.kind = SimpleSelector::Id; s.name = cv.token.value; c.simples.push_back(s); ++p.i; any = true; continue;
        }
        if (p.is_delim('.')) {
            if (!pseudo_element.empty()) return false;
            ++p.i;
            if (!p.is_tok(Token::Ident)) return false;
            SimpleSelector s; s.kind = SimpleSelector::Class; s.name = p.v[p.i].token.value; c.simples.push_back(s); ++p.i; any = true; continue;
        }
        if (cv.kind == ComponentValue::Block && cv.token.type == Token::LBracket) {
            if (!pseudo_element.empty()) return false;
            SimpleSelector s; s.kind = SimpleSelector::Attribute;
            P q(cv.values, p.ctx);
            q.skip_ws();
            if (!ns_prefix(q, s)) return false;
            if (!q.is_tok(Token::Ident)) return false;
            s.name = q.v[q.i].token.value; ++q.i;
            q.skip_ws();
            if (!q.end()) {
                // the operator: '=' or one of ~ | ^ $ * directly followed by '='
                if (q.is_delim('=')) { s.op = SimpleSelector::Equals; ++q.i; }
                else {
                    const uint32_t d = q.is_tok(Token::Delim) ? q.v[q.i].token.delim : 0;
                    if (!q.is_delim_at(q.i + 1, '=')) return false;
                    if (d == '~') s.op = SimpleSelector::Includes; else if (d == '|') s.op = SimpleSelector::DashMatch;
                    else if (d == '^') s.op = SimpleSelector::Prefix; else if (d == '$') s.op = SimpleSelector::Suffix;
                    else if (d == '*') s.op = SimpleSelector::Substring; else return false;
                    q.i += 2;
                }
                q.skip_ws();
                if (q.is_tok(Token::Ident) || q.is_tok(Token::String)) { s.value = q.v[q.i].token.value; ++q.i; } else return false;
                q.skip_ws();
                if (q.is_tok(Token::Ident)) {
                    const std::string f = lower(q.v[q.i].token.value);
                    if (f == "i") s.case_flag = 'i'; else if (f == "s") s.case_flag = 's'; else return false;
                    ++q.i; q.skip_ws();
                }
                if (!q.end()) return false;
            }
            c.simples.push_back(s); ++p.i; any = true; continue;
        }
        if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Colon) {
            const bool element = p.i + 1 < p.v.size() && p.v[p.i + 1].kind == ComponentValue::Preserved && p.v[p.i + 1].token.type == Token::Colon;
            p.i += element ? 2 : 1;
            if (p.end()) return false;
            const ComponentValue &n = p.v[p.i];
            std::string name;
            const bool fn = n.kind == ComponentValue::Func;
            if (fn) name = lower(n.token.value);
            else if (n.kind == ComponentValue::Preserved && n.token.type == Token::Ident) name = lower(n.token.value);
            else return false;
            ++p.i;
            if (element || (!fn && is_legacy_pseudo_element(name))) {
                if (!pseudo_element.empty()) return false;
                if (!known_pseudo_element(name)) return false;
                pseudo_element = name;
                SimpleSelector s; s.kind = SimpleSelector::PseudoElement; s.name = name; c.simples.push_back(s); any = true;
                continue;
            }
            // pseudo-classes after a pseudo-element: only the user-action ones
            if (!pseudo_element.empty()) return false;
            SimpleSelector s; s.kind = SimpleSelector::PseudoClass; s.name = name;
            if (!fn) {
                if (!known_pseudo_class(name)) return false;
                c.simples.push_back(s); any = true; continue;
            }
            const CVList &args = n.values;
            if (name == "is" || name == "matches" || name == "-webkit-any" || name == "where") {
                if (!parse_list_from(args, s.args, p.ctx, false, true)) return false;   // forgiving
                s.args.erase(std::remove_if(s.args.begin(), s.args.end(), [](const ComplexSelector &x) { return !x.pseudo_element.empty(); }), s.args.end());
                if (name != "where") s.name = "is";
            } else if (name == "not") {
                if (!parse_list_from(args, s.args, p.ctx, false, false)) return false;
                for (auto &a : s.args) if (!a.pseudo_element.empty()) return false;
            } else if (name == "has") {
                if (!parse_list_from(args, s.args, p.ctx, true, false)) return false;
                for (auto &a : s.args) if (!a.pseudo_element.empty()) return false;
                for (auto &a : s.args) for (auto &cp : a.compounds) for (auto &ss : cp.simples) if (ss.kind == SimpleSelector::PseudoClass && ss.name == "has") return false;
            } else if (name == "nth-child" || name == "nth-last-child" || name == "nth-of-type" || name == "nth-last-of-type") {
                // An+B [of <complex-real-selector-list>]? (the "of" part only for the -child ones)
                size_t k = 0; CVList anb;
                for (; k < args.size(); ++k) {
                    if (args[k].kind == ComponentValue::Preserved && args[k].token.type == Token::Ident && ieq(args[k].token.value, "of")) break;
                    anb.push_back(args[k]);
                }
                if (!parse_anb(anb, s.a, s.b)) return false;
                if (k < args.size()) {
                    if (name == "nth-of-type" || name == "nth-last-of-type") return false;
                    CVList rest(args.begin() + static_cast<long>(k) + 1, args.end());
                    bool has_non_ws = false; for (auto &r : rest) if (!(r.kind == ComponentValue::Preserved && r.token.type == Token::Whitespace)) has_non_ws = true;
                    if (!has_non_ws) return false;
                    if (!parse_list_from(rest, s.args, p.ctx, false, false)) return false;
                }
            } else if (name == "lang") {
                for (const auto &a : args) {
                    if (a.kind == ComponentValue::Preserved && (a.token.type == Token::Ident || a.token.type == Token::String)) s.langs.push_back(a.token.value);
                    else if (a.kind == ComponentValue::Preserved && (a.token.type == Token::Whitespace || a.token.type == Token::Comma)) continue;
                    else return false;
                }
                if (s.langs.empty()) return false;
            } else if (name == "dir") {
                P q(args, p.ctx); q.skip_ws();
                if (!q.is_tok(Token::Ident)) return false;
                s.value = lower(q.v[q.i].token.value); ++q.i; q.skip_ws();
                if (!q.end()) return false;   // other idents are valid and match nothing
            } else if (name == "heading") {
                // :heading(<integer>#): the heading levels
                for (const auto &x : args) {
                    if (x.kind == ComponentValue::Preserved && (x.token.type == Token::Whitespace || x.token.type == Token::Comma)) continue;
                    if (x.kind == ComponentValue::Preserved && x.token.type == Token::Number && x.token.integer) { s.langs.push_back(std::to_string(static_cast<long>(x.token.num))); continue; }
                    return false;
                }
                if (s.langs.empty()) return false;
            } else if (name == "host" || name == "state" || name == "-webkit-any") {
                // accepted, matched conservatively (not in a shadow tree here)
            } else return false;
            c.simples.push_back(s); any = true; continue;
        }
        return true;   // something else: the compound ends here
    }
}
bool parse_complex(P &p, ComplexSelector &out, bool relative) {
    p.skip_ws();
    auto combinator_here = [&](Combinator &cb) -> bool {
        if (p.is_delim('>')) { cb = Combinator::Child; ++p.i; return true; }
        if (p.is_delim('+')) { cb = Combinator::NextSibling; ++p.i; return true; }
        if (p.is_delim('~')) { cb = Combinator::SubsequentSibling; ++p.i; return true; }
        return false;
    };
    if (relative) {
        Combinator cb;
        if (combinator_here(cb)) out.leading = cb; else out.leading = Combinator::Descendant;
        p.skip_ws();
    }
    for (;;) {
        Compound c; bool any = false;
        std::string pe = out.pseudo_element;
        if (!parse_compound(p, c, pe, any)) return false;
        if (!any) return false;
        if (!out.pseudo_element.empty()) return false;   // nothing may follow a pseudo-element's compound
        out.pseudo_element = pe;
        out.compounds.push_back(std::move(c));
        const bool ws = p.is_ws();
        p.skip_ws();
        if (p.end()) return true;
        Combinator cb;
        if (combinator_here(cb)) { p.skip_ws(); out.combinators.push_back(cb); continue; }
        if (ws) { out.combinators.push_back(Combinator::Descendant); continue; }
        return false;
    }
}
uint32_t spec_of(const ComplexSelector &s);
uint32_t spec_simple(const SimpleSelector &ss) {
    switch (ss.kind) {
    case SimpleSelector::Id: return 1u << 20;
    case SimpleSelector::Class: case SimpleSelector::Attribute: return 1u << 10;
    case SimpleSelector::Type: case SimpleSelector::PseudoElement: return 1u;
    case SimpleSelector::Universal: return 0;
    case SimpleSelector::PseudoClass: {
        if (ss.name == "where") return 0;
        if (ss.name == "is" || ss.name == "not" || ss.name == "has") { uint32_t m = 0; for (auto &a : ss.args) m = std::max(m, a.specificity); return m; }
        if (ss.name.rfind("nth-", 0) == 0) { uint32_t m = 0; for (auto &a : ss.args) m = std::max(m, a.specificity); return (1u << 10) + m; }
        return 1u << 10;
    }
    }
    return 0;
}
uint32_t spec_of(const ComplexSelector &s) { uint32_t t = 0; for (auto &c : s.compounds) for (auto &ss : c.simples) t += spec_simple(ss); return t; }
bool parse_list_from(const CVList &v, SelectorList &out, const SelectorContext &ctx, bool relative, bool forgiving) {
    // split on top-level commas
    std::vector<CVList> parts(1);
    for (const auto &cv : v) { if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Comma) parts.emplace_back(); else parts.back().push_back(cv); }
    for (auto &part : parts) {
        P p(part, ctx);
        ComplexSelector cs;
        bool ok = parse_complex(p, cs, relative);
        if (ok) { p.skip_ws(); ok = p.end(); }
        if (!ok) { if (forgiving) continue; return false; }
        cs.specificity = spec_of(cs);
        out.push_back(std::move(cs));
    }
    return forgiving || !out.empty();
}
} // namespace

bool parse_selector_list(const CVList &in, SelectorList &out, const SelectorContext &ctx) {
    out.clear();
    return parse_list_from(in, out, ctx, false, false);
}
bool parse_selector_list(const std::string &text, SelectorList &out, const SelectorContext &ctx) {
    const std::u32string src = decode_utf8(text);
    Parser p(tokenize(src));
    return parse_selector_list(p.parse_component_value_list(), out, ctx);
}

// ---------------------------------------------------------------- matching
namespace {
const Element *parent_el(const Element *e) { Node *p = e->parent; return p && p->is_element() ? p->as_element() : nullptr; }
const Element *prev_el(const Element *e) { for (Node *n = e->prev; n; n = n->prev) if (n->is_element()) return n->as_element(); return nullptr; }
const Element *next_el(const Element *e) { for (Node *n = e->next; n; n = n->next) if (n->is_element()) return n->as_element(); return nullptr; }
bool same_type(const Element *a, const Element *b) { return a->local_name == b->local_name && a->ns == b->ns; }
const char *ns_uri(NS n) {
    switch (n) { case NS::HTML: return "http://www.w3.org/1999/xhtml"; case NS::SVG: return "http://www.w3.org/2000/svg";
                 case NS::MathML: return "http://www.w3.org/1998/Math/MathML"; case NS::XLink: return "http://www.w3.org/1999/xlink";
                 case NS::XML: return "http://www.w3.org/XML/1998/namespace"; case NS::XMLNS: return "http://www.w3.org/2000/xmlns/"; default: return ""; }
}
bool html_doc_html_el(const Element *e) { return e->ns == NS::HTML; }
// HTML attributes whose values selectors compare ASCII case-insensitively (unless the 's' flag)
bool ci_attr(const std::string &n) {
    static const char *const k[] = {"accept","accept-charset","align","alink","axis","bgcolor","charset","checked","clear","codetype","color",
        "compact","declare","defer","dir","direction","disabled","enctype","face","frame","hreflang","http-equiv","lang","language","link",
        "media","method","multiple","nohref","noresize","noshade","nowrap","readonly","rel","rev","rules","scope","scrolling","selected",
        "shape","target","text","type","valign","valuetype","vlink", nullptr};
    for (int i = 0; k[i]; ++i) if (n == k[i]) return true;
    return false;
}
bool match_complex_from(const ComplexSelector &s, int idx, const Element *e, const MatchContext &ctx, const Element *anchor);
bool match_simple(const SimpleSelector &ss, const Element *e, const MatchContext &ctx);
bool has_class(const Element *e, const std::string &c, bool ci) {
    const std::string *v = e->attr("class"); if (!v) return false;
    const std::string &s = *v; size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\f' || s[i] == '\r')) ++i;
        size_t j = i; while (j < s.size() && !(s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\f' || s[j] == '\r')) ++j;
        if (j > i) { const std::string w = s.substr(i, j - i); if (ci ? ieq(w, c) : w == c) return true; }
        i = j;
    }
    return false;
}
bool attr_match(const SimpleSelector &ss, const Element *e) {
    const bool html_el = html_doc_html_el(e);
    for (const auto &a : e->attrs) {
        // the attribute's qualified name: html elements compare names case-insensitively
        std::string qn = a.prefix.empty() ? a.name : a.prefix + ":" + a.name;
        if (ss.ns == SimpleSelector::NsDefault) { if (!(html_el ? ieq(qn, ss.name) : qn == ss.name)) continue; }
        else if (ss.ns == SimpleSelector::NsNone) { if (a.ns != NS::None || !(html_el ? ieq(a.name, ss.name) : a.name == ss.name)) continue; }
        else if (ss.ns == SimpleSelector::NsAny) { if (!(html_el ? ieq(a.name, ss.name) : a.name == ss.name)) continue; }
        else { if (ss.ns_uri != ns_uri(a.ns) || a.name != ss.name) continue; }
        if (ss.op == SimpleSelector::Exists) return true;
        const bool ci = ss.case_flag == 'i' || (ss.case_flag != 's' && html_el && ci_attr(lower(ss.name)));
        std::string v = a.value, w = ss.value;
        if (ci) { v = lower(v); w = lower(w); }
        switch (ss.op) {
        case SimpleSelector::Equals: if (v == w) return true; break;
        case SimpleSelector::Includes: {
            if (w.empty() || w.find_first_of(" \t\n\f\r") != std::string::npos) break;
            size_t i = 0; while (i < v.size()) { while (i < v.size() && strchr(" \t\n\f\r", v[i])) ++i; size_t j = i; while (j < v.size() && !strchr(" \t\n\f\r", v[j])) ++j; if (j > i && v.compare(i, j - i, w) == 0 && j - i == w.size()) return true; i = j; }
            break;
        }
        case SimpleSelector::DashMatch: if (v == w || (v.size() > w.size() && v.compare(0, w.size(), w) == 0 && v[w.size()] == '-')) return true; break;
        case SimpleSelector::Prefix: if (!w.empty() && v.compare(0, w.size(), w) == 0) return true; break;
        case SimpleSelector::Suffix: if (!w.empty() && v.size() >= w.size() && v.compare(v.size() - w.size(), w.size(), w) == 0) return true; break;
        case SimpleSelector::Substring: if (!w.empty() && v.find(w) != std::string::npos) return true; break;
        default: break;
        }
    }
    return false;
}
// position among siblings (1-based), optionally only those matching "of S" or of the same type
long nth_index(const Element *e, bool from_end, bool of_type, const SelectorList *of, const MatchContext &ctx) {
    long n = 1;
    for (const Element *s = from_end ? next_el(e) : prev_el(e); s; s = from_end ? next_el(s) : prev_el(s)) {
        if (of_type && !same_type(s, e)) continue;
        if (of && !matches_any(*of, s, ctx)) continue;
        ++n;
    }
    return n;
}
bool anb_match(long a, long b, long n) {   // n = a*k + b for some k >= 0
    if (a == 0) return n == b;
    const long d = n - b;
    if ((a > 0 && d < 0) || (a < 0 && d > 0)) return false;
    return d % a == 0;
}
std::string lang_of(const Element *e) {
    for (const Element *x = e; x; x = parent_el(x)) {
        for (const auto &a : x->attrs) if (a.ns == NS::XML && a.name == "lang") return a.value;
        if (x->ns == NS::HTML || x->ns == NS::SVG) { if (const std::string *l = x->attr("lang")) return *l; }
    }
    return std::string();
}
bool is_form_control(const Element *e) { return e->ns == NS::HTML && (e->local_name == "input" || e->local_name == "button" || e->local_name == "select" || e->local_name == "textarea" || e->local_name == "optgroup" || e->local_name == "option" || e->local_name == "fieldset"); }
bool disabled(const Element *e) {
    if (!is_form_control(e)) return false;
    if (e->has_attr("disabled")) return true;
    if (e->local_name == "option") { const Element *p = parent_el(e); if (p && p->is_html("optgroup") && p->has_attr("disabled")) return true; }
    // a disabled fieldset ancestor disables controls not inside its first legend
    for (const Element *p = parent_el(e); p; p = parent_el(p)) {
        if (p->is_html("fieldset") && p->has_attr("disabled")) {
            const Element *legend = nullptr;
            for (Node *c = p->first_child; c; c = c->next) if (c->is_element() && c->as_element()->is_html("legend")) { legend = c->as_element(); break; }
            bool inside_legend = false;
            for (const Element *q = e; q && q != p; q = parent_el(q)) if (q == legend) inside_legend = true;
            if (!inside_legend && e->local_name != "fieldset") return true;
            if (e->local_name == "fieldset" && !inside_legend) return true;
        }
    }
    return false;
}
std::string input_type(const Element *e) { const std::string *t = e->attr("type"); return t ? lower(*t) : std::string("text"); }
bool is_submit_button(const Element *e) {
    if (e->is_html("button")) { const std::string *t = e->attr("type"); const std::string v = t ? lower(*t) : std::string(); return !t || v == "submit" || (v != "reset" && v != "button"); }
    if (e->is_html("input")) { const std::string t = input_type(e); return t == "submit" || t == "image"; }
    return false;
}
bool text_input_like(const Element *e) {
    if (e->is_html("textarea")) return true;
    if (!e->is_html("input")) return false;
    const std::string t = input_type(e);
    static const char *const k[] = {"text","search","url","tel","email","password","date","month","week","time","datetime-local","number", nullptr};
    for (int i = 0; k[i]; ++i) if (t == k[i]) return true;
    if (t != "hidden" && t != "checkbox" && t != "radio" && t != "file" && t != "submit" && t != "image" && t != "reset" && t != "button" && t != "range" && t != "color") return true;   // unknown type = text
    return false;
}
bool readwrite(const Element *e) {
    if (text_input_like(e)) return !e->has_attr("readonly") && !disabled(e);
    // contenteditable
    for (const Element *x = e; x; x = parent_el(x)) if (const std::string *ce = x->attr("contenteditable")) { const std::string v = lower(*ce); return v == "" || v == "true" || v == "plaintext-only"; }
    return false;
}
bool match_simple(const SimpleSelector &ss, const Element *e, const MatchContext &ctx) {
    switch (ss.kind) {
    case SimpleSelector::Universal:
    case SimpleSelector::Type: {
        if (ss.ns == SimpleSelector::NsNone) { if (e->ns != NS::None) return false; }
        else if (ss.ns == SimpleSelector::NsNamed) { if (ss.ns_uri != ns_uri(e->ns)) return false; }
        if (ss.kind == SimpleSelector::Universal) return true;
        return e->ns == NS::HTML ? lower(e->local_name) == ss.name : e->local_name == ss.value;
    }
    case SimpleSelector::Id: { const std::string *id = e->attr("id"); return id && (ctx.quirks ? ieq(*id, ss.name) : *id == ss.name); }
    case SimpleSelector::Class: return has_class(e, ss.name, ctx.quirks);
    case SimpleSelector::Attribute: return attr_match(ss, e);
    case SimpleSelector::PseudoElement: return ctx.for_pseudo;
    case SimpleSelector::PseudoClass: break;
    }
    const std::string &n = ss.name;
    if (n == "is" || n == "where") { for (auto &a : ss.args) if (a.pseudo_element.empty() && matches(a, e, ctx)) return true; return false; }
    if (n == "not") { for (auto &a : ss.args) if (a.pseudo_element.empty() && matches(a, e, ctx)) return false; return true; }
    if (n == "has") {
        for (auto &a : ss.args) {
            // candidates by the leading combinator; the relative selector must reach back to e
            const int last = static_cast<int>(a.compounds.size()) - 1;
            std::function<bool(const Element *)> desc = [&](const Element *x) -> bool {
                for (Node *c = x->first_child; c; c = c->next) {
                    if (!c->is_element()) continue;
                    const Element *ce = c->as_element();
                    if (match_complex_from(a, last, ce, ctx, e)) return true;
                    if (a.leading == Combinator::Descendant || (a.leading == Combinator::Child && last > 0)) if (desc(ce)) return true;
                }
                return false;
            };
            if (a.leading == Combinator::Descendant || a.leading == Combinator::Child) { if (desc(e)) return true; }
            else {
                // siblings: the subject may be any following sibling (or a descendant of one, for longer chains)
                std::function<bool(const Element *)> sub = [&](const Element *x) -> bool {
                    if (match_complex_from(a, last, x, ctx, e)) return true;
                    for (Node *c = x->first_child; c; c = c->next) if (c->is_element() && sub(c->as_element())) return true;
                    return false;
                };
                for (const Element *s = next_el(e); s; s = next_el(s)) { if (sub(s)) return true; }
            }
        }
        return false;
    }
    if (n == "root") return !parent_el(e) && e->parent && e->parent->type == NodeType::Document;
    if (n == "scope") return ctx.scope ? e == ctx.scope : (!parent_el(e) && e->parent && e->parent->type == NodeType::Document);
    if (n == "empty") { for (Node *c = e->first_child; c; c = c->next) if (c->is_element() || ((c->type == NodeType::Text) && !c->data.empty())) return false; return true; }
    if (n == "first-child") return !prev_el(e);
    if (n == "last-child") return !next_el(e);
    if (n == "only-child") return !prev_el(e) && !next_el(e);
    if (n == "first-of-type") { for (const Element *s = prev_el(e); s; s = prev_el(s)) if (same_type(s, e)) return false; return true; }
    if (n == "last-of-type") { for (const Element *s = next_el(e); s; s = next_el(s)) if (same_type(s, e)) return false; return true; }
    if (n == "only-of-type") { for (const Element *s = prev_el(e); s; s = prev_el(s)) if (same_type(s, e)) return false; for (const Element *s = next_el(e); s; s = next_el(s)) if (same_type(s, e)) return false; return true; }
    if (n == "nth-child" || n == "nth-last-child" || n == "nth-of-type" || n == "nth-last-of-type") {
        if (!ss.args.empty() && !matches_any(ss.args, e, ctx)) return false;
        const long idx = nth_index(e, n == "nth-last-child" || n == "nth-last-of-type", n == "nth-of-type" || n == "nth-last-of-type", ss.args.empty() ? nullptr : &ss.args, ctx);
        return anb_match(ss.a, ss.b, idx);
    }
    if (n == "link" || n == "any-link") return e->ns == NS::HTML && (e->local_name == "a" || e->local_name == "area") && e->has_attr("href") && (n == "any-link" || !(ctx.state && ctx.state(e, ElementState::Visited)));
    if (n == "visited") return ctx.state && e->ns == NS::HTML && e->has_attr("href") && ctx.state(e, ElementState::Visited);
    if (n == "local-link") return false;
    if (n == "hover") return ctx.state && ctx.state(e, ElementState::Hover);
    if (n == "active") return ctx.state && ctx.state(e, ElementState::Active);
    if (n == "focus") return ctx.state && ctx.state(e, ElementState::Focus);
    if (n == "focus-visible") return ctx.state && ctx.state(e, ElementState::FocusVisible);
    if (n == "focus-within") { if (!ctx.state) return false; std::function<bool(const Element *)> f = [&](const Element *x) { if (ctx.state(x, ElementState::Focus)) return true; for (Node *c = x->first_child; c; c = c->next) if (c->is_element() && f(c->as_element())) return true; return false; }; return f(e); }
    if (n == "target") return ctx.state && ctx.state(e, ElementState::Target);
    if (n == "checked") {
        if (ctx.state && ctx.state(e, ElementState::Checked)) return true;
        if (e->is_html("input")) { const std::string t = input_type(e); return (t == "checkbox" || t == "radio") && e->has_attr("checked"); }
        if (e->is_html("option")) return e->has_attr("selected");
        return false;
    }
    if (n == "indeterminate") return ctx.state && ctx.state(e, ElementState::Indeterminate);
    if (n == "default") {
        if (e->is_html("input")) { const std::string t = input_type(e); if ((t == "checkbox" || t == "radio") && e->has_attr("checked")) return true; }
        if (is_submit_button(e)) {
            const Element *form = nullptr;
            for (const Element *p = parent_el(e); p; p = parent_el(p)) if (p->is_html("form")) { form = p; break; }
            if (!form) return false;
            std::function<const Element *(const Node *)> first = [&](const Node *x) -> const Element * {
                for (const Node *c = x->first_child; c; c = c->next) { if (!c->is_element()) continue; const Element *ce = c->as_element(); if (is_submit_button(ce)) return ce; if (const Element *r = first(ce)) return r; }
                return nullptr;
            };
            return first(form) == e;
        }
        if (e->is_html("option")) return e->has_attr("selected");
        return false;
    }
    if (n == "disabled") return disabled(e);
    if (n == "enabled") return is_form_control(e) && !disabled(e);
    if (n == "required") return (e->is_html("input") || e->is_html("select") || e->is_html("textarea")) && e->has_attr("required");
    if (n == "optional") return (e->is_html("input") || e->is_html("select") || e->is_html("textarea")) && !e->has_attr("required");
    if (n == "read-write") return readwrite(e);
    if (n == "read-only") return !readwrite(e);
    if (n == "placeholder-shown") { if (!text_input_like(e) || !e->has_attr("placeholder")) return false; if (e->is_html("textarea")) return !e->first_child; const std::string *v = e->attr("value"); return !v || v->empty(); }
    if (n == "defined") { if (e->ns != NS::HTML) return true; return e->local_name.find('-') == std::string::npos; }
    if (n == "lang") {
        const std::string l = lower(lang_of(e));
        for (const auto &r0 : ss.langs) {
            const std::string r = lower(r0);
            if (r == "*") { if (!l.empty()) return true; continue; }
            if (l == r || (l.size() > r.size() && l.compare(0, r.size(), r) == 0 && l[r.size()] == '-')) return true;
            if (r.rfind("*-", 0) == 0) { const std::string sub = r.substr(1); if (l.find(sub) != std::string::npos) return true; }
        }
        return false;
    }
    if (n == "heading") {
        if (e->ns != NS::HTML || e->local_name.size() != 2 || e->local_name[0] != 'h' || e->local_name[1] < '1' || e->local_name[1] > '6') return false;
        if (ss.langs.empty()) return true;
        const std::string lvl(1, e->local_name[1]);
        for (const auto &l : ss.langs) if (l == lvl) return true;
        return false;
    }
    if (n == "dir") {
        std::string d = "ltr";
        for (const Element *x = e; x; x = parent_el(x)) { if (const std::string *v = x->attr("dir")) { const std::string lv = lower(*v); if (lv == "rtl" || lv == "ltr") { d = lv; break; } } }
        return d == ss.value;
    }
    return false;   // valid but never matches here (media states, fullscreen, ...)
}
bool match_compound(const Compound &c, const Element *e, const MatchContext &ctx) {
    for (const auto &ss : c.simples) if (!match_simple(ss, e, ctx)) return false;
    return true;
}
// match compounds[0..idx] with compounds[idx] on e; for a relative selector, the leading combinator must reach anchor
bool match_complex_from(const ComplexSelector &s, int idx, const Element *e, const MatchContext &ctx, const Element *anchor) {
    if (!match_compound(s.compounds[static_cast<size_t>(idx)], e, ctx)) return false;
    if (idx == 0) {
        if (!anchor) return true;
        switch (s.leading) {
        case Combinator::Child: return parent_el(e) == anchor;
        case Combinator::Descendant: for (const Element *p = parent_el(e); p; p = parent_el(p)) if (p == anchor) return true; return false;
        case Combinator::NextSibling: return prev_el(e) == anchor;
        case Combinator::SubsequentSibling: for (const Element *p = prev_el(e); p; p = prev_el(p)) if (p == anchor) return true; return false;
        default: return true;
        }
    }
    const Combinator cb = s.combinators[static_cast<size_t>(idx - 1)];
    switch (cb) {
    case Combinator::Child: { const Element *p = parent_el(e); return p && match_complex_from(s, idx - 1, p, ctx, anchor); }
    case Combinator::Descendant: for (const Element *p = parent_el(e); p; p = parent_el(p)) if (match_complex_from(s, idx - 1, p, ctx, anchor)) return true; return false;
    case Combinator::NextSibling: { const Element *p = prev_el(e); return p && match_complex_from(s, idx - 1, p, ctx, anchor); }
    case Combinator::SubsequentSibling: for (const Element *p = prev_el(e); p; p = prev_el(p)) if (match_complex_from(s, idx - 1, p, ctx, anchor)) return true; return false;
    default: return false;
    }
}
} // namespace

bool matches(const ComplexSelector &s, const Element *e, const MatchContext &ctx) {
    if (s.compounds.empty()) return false;
    return match_complex_from(s, static_cast<int>(s.compounds.size()) - 1, e, ctx, nullptr);
}
bool matches_any(const SelectorList &l, const Element *e, const MatchContext &ctx) {
    for (const auto &s : l) if (s.pseudo_element.empty() && matches(s, e, ctx)) return true;
    return false;
}

}} // namespace ppe::css
