// ppengine - the cascade (CSS Cascade 5), nesting (CSS Nesting 1), media queries (MQ 4), @supports, computed styles.
#include "css_cascade.hpp"
#include "html_hints.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>

namespace ppe { namespace css {

static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static bool is_ws(const ComponentValue &c) { return c.kind == ComponentValue::Preserved && c.token.type == Token::Whitespace; }
static std::vector<const ComponentValue *> items(const CVList &v) { std::vector<const ComponentValue *> o; for (auto &c : v) if (!is_ws(c)) o.push_back(&c); return o; }
static CVList text_cv(const std::string &t) { const std::u32string s = decode_utf8(t); Parser p(tokenize(s)); return p.parse_component_value_list(); }

// ---------------------------------------------------------------- media queries (Media Queries 4)
namespace {
enum class Tri { False, True, Unknown };
Tri tri_and(Tri a, Tri b) { if (a == Tri::False || b == Tri::False) return Tri::False; if (a == Tri::True && b == Tri::True) return Tri::True; return Tri::Unknown; }
Tri tri_or(Tri a, Tri b) { if (a == Tri::True || b == Tri::True) return Tri::True; if (a == Tri::False && b == Tri::False) return Tri::False; return Tri::Unknown; }
Tri tri_not(Tri a) { return a == Tri::True ? Tri::False : a == Tri::False ? Tri::True : Tri::Unknown; }
// a feature value: a length (px), a number, a ratio, a resolution (dppx) or an ident
struct MValue { char kind = 0; double v = 0; std::string id; };
bool mvalue(const std::vector<const ComponentValue *> &t, size_t &i, MValue &out) {
    if (i >= t.size()) return false;
    const ComponentValue *c = t[i];
    if (c->kind == ComponentValue::Preserved && c->token.type == Token::Ident) { out.kind = 'i'; out.id = lower(c->token.value); ++i; return true; }
    NumericValue n;
    if (!parse_numeric(*c, n, PctAs::None)) return false;
    ++i;
    UnitContext u; u.font_size = 16; u.root_font_size = 16;
    if (n.type.is_number()) {
        double a; compute_number(n, u, a);
        // a ratio "a / b"
        if (i + 1 < t.size() && t[i]->kind == ComponentValue::Preserved && t[i]->token.type == Token::Delim && t[i]->token.delim == '/') {
            NumericValue d; if (!parse_numeric(*t[i + 1], d, PctAs::None) || !d.type.is_number()) return false;
            double b; compute_number(d, u, b); i += 2; out.kind = 'n'; out.v = b == 0 ? 1e300 : a / b; return true;
        }
        out.kind = 'n'; out.v = a; return true;
    }
    if (n.type.length == 1) { LengthPct l; if (!compute_length(n, u, l)) return false; out.kind = 'l'; out.v = l.px; return true; }
    if (n.type.res == 1) { double r = 0; UnitContext uu; std::function<double(const CalcNode &)> ev; // resolution: dppx
        if (n.node->op == CalcNode::Leaf) { r = n.node->value; if (n.node->unit == Unit::Dpi) r /= 96; else if (n.node->unit == Unit::Dpcm) r = r * 2.54 / 96; }
        out.kind = 'r'; out.v = r; return true; }
    return false;
}
// the environment's value for a feature
bool feature_value(const std::string &f, const Environment &e, MValue &out) {
    if (f == "width" || f == "device-width") { out.kind = 'l'; out.v = e.width; return true; }
    if (f == "height" || f == "device-height") { out.kind = 'l'; out.v = e.height; return true; }
    if (f == "aspect-ratio" || f == "device-aspect-ratio") { out.kind = 'n'; out.v = e.width / e.height; return true; }
    if (f == "resolution" || f == "-webkit-device-pixel-ratio") { out.kind = f == "resolution" ? 'r' : 'n'; out.v = e.dppx; return true; }
    if (f == "color") { out.kind = 'n'; out.v = 8; return true; }
    if (f == "color-index" || f == "monochrome" || f == "grid") { out.kind = 'n'; out.v = 0; return true; }
    if (f == "orientation") { out.kind = 'i'; out.id = e.height >= e.width ? "portrait" : "landscape"; return true; }
    if (f == "prefers-color-scheme") { out.kind = 'i'; out.id = e.dark ? "dark" : "light"; return true; }
    if (f == "prefers-reduced-motion") { out.kind = 'i'; out.id = e.reduced_motion ? "reduce" : "no-preference"; return true; }
    if (f == "prefers-contrast" || f == "prefers-reduced-transparency" || f == "prefers-reduced-data") { out.kind = 'i'; out.id = "no-preference"; return true; }
    if (f == "hover" || f == "any-hover") { out.kind = 'i'; out.id = e.hover ? "hover" : "none"; return true; }
    if (f == "pointer" || f == "any-pointer") { out.kind = 'i'; out.id = e.fine_pointer ? "fine" : "coarse"; return true; }
    if (f == "scripting") { out.kind = 'i'; out.id = e.scripting ? "enabled" : "none"; return true; }
    if (f == "display-mode") { out.kind = 'i'; out.id = "browser"; return true; }
    if (f == "forced-colors" || f == "inverted-colors") { out.kind = 'i'; out.id = "none"; return true; }
    if (f == "color-gamut") { out.kind = 'i'; out.id = "srgb"; return true; }
    if (f == "dynamic-range" || f == "video-dynamic-range") { out.kind = 'i'; out.id = "standard"; return true; }
    if (f == "update") { out.kind = 'i'; out.id = "fast"; return true; }
    if (f == "overflow-block") { out.kind = 'i'; out.id = "scroll"; return true; }
    if (f == "overflow-inline") { out.kind = 'i'; out.id = "scroll"; return true; }
    return false;
}
bool range_feature(const std::string &f) {
    return f == "width" || f == "height" || f == "device-width" || f == "device-height" || f == "aspect-ratio" || f == "device-aspect-ratio" ||
           f == "resolution" || f == "color" || f == "color-index" || f == "monochrome" || f == "-webkit-device-pixel-ratio";
}
bool cmp(double a, const std::string &op, double b) {
    const double e = 1e-9;
    if (op == "<") return a < b - e; if (op == "<=") return a <= b + e; if (op == ">") return a > b + e; if (op == ">=") return a >= b - e;
    return std::fabs(a - b) <= e;
}
Tri eval_feature(const CVList &in, const Environment &env) {
    auto t = items(in);
    if (t.empty()) return Tri::Unknown;
    // ( name ) / ( name : value )
    if (t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident) {
        std::string name = lower(t[0]->token.value);
        if (t.size() == 1) {
            MValue v; if (!feature_value(name, env, v)) return Tri::Unknown;
            if (v.kind == 'i') return (v.id == "none" || v.id == "no-preference") ? Tri::False : Tri::True;
            return v.v != 0 ? Tri::True : Tri::False;
        }
        if (t[1]->kind == ComponentValue::Preserved && t[1]->token.type == Token::Colon) {
            std::string prefix;
            if (name.rfind("min-", 0) == 0) { prefix = "min"; name = name.substr(4); }
            else if (name.rfind("max-", 0) == 0) { prefix = "max"; name = name.substr(4); }
            else if (name.rfind("-webkit-min-", 0) == 0) { prefix = "min"; name = "-webkit-" + name.substr(12); }
            else if (name.rfind("-webkit-max-", 0) == 0) { prefix = "max"; name = "-webkit-" + name.substr(12); }
            size_t i = 2; MValue want;
            if (!mvalue(t, i, want) || i != t.size()) return Tri::Unknown;
            MValue have; if (!feature_value(name, env, have)) return Tri::Unknown;
            if (!prefix.empty() && !range_feature(name)) return Tri::Unknown;
            if (have.kind == 'i') return want.kind == 'i' && want.id == have.id ? Tri::True : Tri::False;
            if (want.kind == 'i') return Tri::Unknown;
            if (have.kind == 'l' && want.kind == 'n' && want.v != 0) return Tri::Unknown;   // a length wanted
            const double a = have.v, b = want.v;
            return (prefix == "min" ? cmp(a, ">=", b) : prefix == "max" ? cmp(a, "<=", b) : cmp(a, "=", b)) ? Tri::True : Tri::False;
        }
    }
    // range syntax: value op name / name op value / value op name op value
    std::vector<std::string> ops; std::vector<std::vector<const ComponentValue *>> parts(1);
    for (size_t i = 0; i < t.size(); ++i) {
        const ComponentValue *c = t[i];
        if (c->kind == ComponentValue::Preserved && c->token.type == Token::Delim && (c->token.delim == '<' || c->token.delim == '>' || c->token.delim == '=')) {
            std::string op(1, static_cast<char>(c->token.delim));
            if (op != "=" && i + 1 < t.size() && t[i + 1]->kind == ComponentValue::Preserved && t[i + 1]->token.type == Token::Delim && t[i + 1]->token.delim == '=') { op += '='; ++i; }
            ops.push_back(op); parts.emplace_back(); continue;
        }
        parts.back().push_back(c);
    }
    if (ops.empty() || ops.size() > 2) return Tri::Unknown;
    int name_at = -1;
    for (size_t k = 0; k < parts.size(); ++k) if (parts[k].size() == 1 && parts[k][0]->kind == ComponentValue::Preserved && parts[k][0]->token.type == Token::Ident) name_at = static_cast<int>(k);
    if (name_at < 0) return Tri::Unknown;
    const std::string name = lower(parts[static_cast<size_t>(name_at)][0]->token.value);
    MValue have; if (!feature_value(name, env, have) || !range_feature(name)) return Tri::Unknown;
    Tri r = Tri::True;
    for (size_t k = 0; k < ops.size(); ++k) {
        const size_t a = k, b = k + 1;
        const bool name_left = static_cast<int>(a) == name_at;
        const auto &other = parts[name_left ? b : a];
        size_t j = 0; MValue v; if (!mvalue(other, j, v) || j != other.size() || v.kind == 'i') return Tri::Unknown;
        const bool ok = name_left ? cmp(have.v, ops[k], v.v) : cmp(v.v, ops[k], have.v);
        r = tri_and(r, ok ? Tri::True : Tri::False);
    }
    return r;
}
Tri eval_condition(const std::vector<const ComponentValue *> &t, size_t &i, const Environment &env, bool allow_or);
Tri eval_in_parens(const std::vector<const ComponentValue *> &t, size_t &i, const Environment &env) {
    if (i >= t.size()) return Tri::Unknown;
    const ComponentValue *c = t[i++];
    if (c->kind == ComponentValue::Block && c->token.type == Token::LParen) {
        auto inner = items(c->values);
        // a condition inside parens, or a feature
        if (!inner.empty() && ((inner[0]->kind == ComponentValue::Block && inner[0]->token.type == Token::LParen) ||
                               (inner[0]->kind == ComponentValue::Preserved && inner[0]->token.type == Token::Ident && lower(inner[0]->token.value) == "not"))) {
            size_t j = 0; Tri r = eval_condition(inner, j, env, true);
            return j == inner.size() ? r : Tri::Unknown;
        }
        return eval_feature(c->values, env);
    }
    return Tri::Unknown;   // general enclosed
}
Tri eval_condition(const std::vector<const ComponentValue *> &t, size_t &i, const Environment &env, bool allow_or) {
    auto is_kw = [&](const char *k) { return i < t.size() && t[i]->kind == ComponentValue::Preserved && t[i]->token.type == Token::Ident && lower(t[i]->token.value) == k; };
    if (is_kw("not")) { ++i; return tri_not(eval_in_parens(t, i, env)); }
    Tri r = eval_in_parens(t, i, env);
    std::string joiner;
    while (i < t.size()) {
        if (is_kw("and")) { if (joiner == "or") return Tri::Unknown; joiner = "and"; ++i; r = tri_and(r, eval_in_parens(t, i, env)); }
        else if (is_kw("or") && allow_or) { if (joiner == "and") return Tri::Unknown; joiner = "or"; ++i; r = tri_or(r, eval_in_parens(t, i, env)); }
        else break;
    }
    return r;
}
} // namespace

bool media_matches(const CVList &prelude, const Environment &env) {
    std::vector<CVList> queries(1);
    for (const auto &c : prelude) { if (c.kind == ComponentValue::Preserved && c.token.type == Token::Comma) queries.emplace_back(); else queries.back().push_back(c); }
    if (queries.size() == 1 && items(queries[0]).empty()) return true;   // @media {}: all
    for (auto &q : queries) {
        auto t = items(q);
        if (t.empty()) continue;   // an empty query in a list: not all
        size_t i = 0;
        bool negate = false;
        auto kw_at = [&](size_t k, const char *w) { return k < t.size() && t[k]->kind == ComponentValue::Preserved && t[k]->token.type == Token::Ident && lower(t[k]->token.value) == w; };
        Tri r;
        if (t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident && !kw_at(0, "not") ) {
            // [only]? <media-type> [and <condition-without-or>]?
            if (kw_at(0, "only")) ++i;
            if (i >= t.size() || !(t[i]->kind == ComponentValue::Preserved && t[i]->token.type == Token::Ident)) continue;
            const std::string type = lower(t[i]->token.value); ++i;
            if (type == "and" || type == "or" || type == "not" || type == "only") continue;
            bool type_ok = type == "all" || (type == "screen" && !env.print) || (type == "print" && env.print);
            r = type_ok ? Tri::True : Tri::False;
            if (i < t.size()) { if (!kw_at(i, "and")) continue; ++i; Tri c = eval_condition(t, i, env, false); if (i != t.size()) continue; r = tri_and(r, c); }
        } else if (kw_at(0, "not") && t.size() > 1 && t[1]->kind == ComponentValue::Preserved && t[1]->token.type == Token::Ident) {
            negate = true; i = 1;
            const std::string type = lower(t[i]->token.value); ++i;
            bool type_ok = type == "all" || (type == "screen" && !env.print) || (type == "print" && env.print);
            r = type_ok ? Tri::True : Tri::False;
            if (i < t.size()) { if (!kw_at(i, "and")) continue; ++i; Tri c = eval_condition(t, i, env, false); if (i != t.size()) continue; r = tri_and(r, c); }
        } else {
            r = eval_condition(t, i, env, true);
            if (i != t.size()) continue;
        }
        if (negate) r = tri_not(r);
        if (r == Tri::True) return true;
    }
    return false;
}

// ---------------------------------------------------------------- @supports
static bool supports_decl(const CVList &in) {
    auto t = items(in);
    if (t.size() < 2 || !(t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident) || !(t[1]->kind == ComponentValue::Preserved && t[1]->token.type == Token::Colon)) return false;
    Declaration d; d.name = t[0]->token.value;
    bool after = false; int seen = 0;
    for (auto &c : in) { if (!after) { if (!is_ws(c)) ++seen; if (seen == 2) after = true; continue; } d.value.push_back(c); }
    // !important is allowed
    auto v = items(d.value);
    if (v.size() >= 2 && v[v.size() - 2]->kind == ComponentValue::Preserved && v[v.size() - 2]->token.type == Token::Delim && v[v.size() - 2]->token.delim == '!') {
        while (!d.value.empty() && (is_ws(d.value.back()) || !(d.value.back().kind == ComponentValue::Preserved && d.value.back().token.type == Token::Delim && d.value.back().token.delim == '!'))) d.value.pop_back();
        if (!d.value.empty()) d.value.pop_back();
    }
    if (items(d.value).empty()) return d.name.rfind("--", 0) == 0;
    std::vector<LonghandDecl> out;
    if (!expand_declaration(d, out)) return false;
    for (auto &l : out) if (l.shorthand == -2) return false;   // only valid in quirks: not supported
    return true;
}
static bool supports_cond(const std::vector<const ComponentValue *> &t, size_t &i);
static bool supports_in_parens(const std::vector<const ComponentValue *> &t, size_t &i) {
    if (i >= t.size()) return false;
    const ComponentValue *c = t[i++];
    if (c->kind == ComponentValue::Block && c->token.type == Token::LParen) {
        auto inner = items(c->values);
        if (!inner.empty() && ((inner[0]->kind == ComponentValue::Block && inner[0]->token.type == Token::LParen) ||
                               (inner[0]->kind == ComponentValue::Preserved && inner[0]->token.type == Token::Ident && lower(inner[0]->token.value) == "not"))) {
            size_t j = 0; const bool r = supports_cond(inner, j); return j == inner.size() && r;
        }
        return supports_decl(c->values);
    }
    if (c->kind == ComponentValue::Func) {
        const std::string fn = lower(c->token.value);
        if (fn == "selector") { SelectorList l; return parse_selector_list(c->values, l, SelectorContext()); }
        return false;   // font-tech(), font-format(), unknown functions
    }
    return false;
}
static bool supports_cond(const std::vector<const ComponentValue *> &t, size_t &i) {
    auto is_kw = [&](const char *k) { return i < t.size() && t[i]->kind == ComponentValue::Preserved && t[i]->token.type == Token::Ident && lower(t[i]->token.value) == k; };
    if (is_kw("not")) { ++i; return !supports_in_parens(t, i); }
    bool r = supports_in_parens(t, i);
    while (i < t.size()) {
        if (is_kw("and")) { ++i; const bool b = supports_in_parens(t, i); r = r && b; }
        else if (is_kw("or")) { ++i; const bool b = supports_in_parens(t, i); r = r || b; }
        else break;
    }
    return r;
}
bool supports_matches(const CVList &prelude) { auto t = items(prelude); size_t i = 0; const bool r = supports_cond(t, i); return i == t.size() && r; }

// ---------------------------------------------------------------- stylesheets
static void absolutize_urls(CVList &l, const std::string &base);
int StyleSheetSet::layer_for(const std::string &name) {
    if (name.empty()) return 1 << 30;   // unlayered
    auto it = layer_order_.find(name);
    if (it != layer_order_.end()) return it->second;
    return layer_order_[name] = next_layer_++;
}
// a nested rule's selectors against its parent: "&" is :is(parent); without "&" the parent is prepended
static std::string nest_selector(const std::string &child, const std::string &parent_text) {
    std::vector<std::string> parts; std::string cur; int depth = 0; bool str = false; char q = 0;
    for (char c : child) {
        if (str) { cur += c; if (c == q) str = false; continue; }
        if (c == '"' || c == '\'') { str = true; q = c; cur += c; continue; }
        if (c == '(' || c == '[') ++depth; else if (c == ')' || c == ']') --depth;
        if (c == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    parts.push_back(cur);
    std::string out;
    for (auto &p : parts) {
        std::string t = p; size_t a = t.find_first_not_of(" \t\n"); t = a == std::string::npos ? "" : t.substr(a);
        std::string r;
        if (t.find('&') != std::string::npos) { for (char c : t) { if (c == '&') r += parent_text.empty() ? ":scope" : ":is(" + parent_text + ")"; else r += c; } }
        else r = parent_text.empty() ? t : ":is(" + parent_text + ") " + t;
        if (!out.empty()) out += ", ";
        out += r;
    }
    return out;
}
static void index_rule(const StyleRule &r, int ri, std::unordered_map<std::string, std::vector<std::pair<int, int>>> &by_id,
                       std::unordered_map<std::string, std::vector<std::pair<int, int>>> &by_class,
                       std::unordered_map<std::string, std::vector<std::pair<int, int>>> &by_tag, std::vector<std::pair<int, int>> &universal) {
    for (size_t si = 0; si < r.selectors.size(); ++si) {
        const ComplexSelector &cs = r.selectors[si];
        if (cs.compounds.empty()) continue;
        const Compound &subject = cs.compounds.back();
        const SimpleSelector *best = nullptr;
        for (const auto &ss : subject.simples) {
            if (ss.kind == SimpleSelector::Id) { best = &ss; break; }
            if (ss.kind == SimpleSelector::Class && (!best || best->kind == SimpleSelector::Type)) best = &ss;
            if (ss.kind == SimpleSelector::Type && !best) best = &ss;
        }
        const std::pair<int, int> key{ri, static_cast<int>(si)};
        if (!best) universal.push_back(key);
        else if (best->kind == SimpleSelector::Id) by_id[best->name].push_back(key);
        else if (best->kind == SimpleSelector::Class) by_class[best->name].push_back(key);
        else by_tag[best->name].push_back(key);
    }
}
void StyleSheetSet::add_style_rule(const Rule &r, Origin o, const Environment &env, const SelectorList *parent, SelectorContext &sctx, int layer, const std::string &layer_name) {
    (void)parent;
    StyleRule sr; sr.origin = o; sr.layer = layer;
    const std::string sel_text = serialize_component_values(r.prelude);
    if (!parse_selector_list(sel_text, sr.selectors, sctx)) return;   // an invalid selector: the whole rule is dropped
    for (const auto &d : r.declarations) { std::vector<LonghandDecl> ld; if (expand_declaration(d, ld)) sr.decls.insert(sr.decls.end(), ld.begin(), ld.end()); }
    if (!base_.empty()) for (auto &d : sr.decls) absolutize_urls(d.value, base_);
    sr.order = next_order_++;
    if (!sr.decls.empty()) { rules_.push_back(sr); index_rule(rules_.back(), static_cast<int>(rules_.size()) - 1, by_id_, by_class_, by_tag_, universal_); }
    // nested rules / nested declarations
    std::string self_text;
    {   // the selector text a child sees as "&"
        self_text = sel_text;
    }
    for (const auto &child : r.children) {
        if (!child.rule) {   // nested declarations after nested rules: same selector, later order
            StyleRule nd; nd.origin = o; nd.layer = layer; nd.selectors = sr.selectors;
            for (const auto &d : child.decls) { std::vector<LonghandDecl> ld; if (expand_declaration(d, ld)) nd.decls.insert(nd.decls.end(), ld.begin(), ld.end()); }
            nd.order = next_order_++;
            if (!nd.decls.empty()) { rules_.push_back(nd); index_rule(rules_.back(), static_cast<int>(rules_.size()) - 1, by_id_, by_class_, by_tag_, universal_); }
            continue;
        }
        const Rule &cr = *child.rule;
        if (!cr.at) {
            Rule nested = cr;
            const std::string ct = nest_selector(serialize_component_values(cr.prelude), self_text);
            nested.prelude = text_cv(ct);
            add_style_rule(nested, o, env, &sr.selectors, sctx, layer, layer_name);
        } else {
            // a conditional group rule inside a style rule: its declarations / rules apply to the parent selector
            const std::string an = lower(cr.name);
            bool ok = an == "media" ? media_matches(cr.prelude, env) : an == "supports" ? supports_matches(cr.prelude) : an == "layer" || an == "scope" || an == "container";
            if (an == "container") ok = false;
            if (!ok) continue;
            Rule wrapper; wrapper.prelude = text_cv(self_text); wrapper.has_block = true;
            for (const auto &it : cr.children) { if (!it.rule) wrapper.declarations.insert(wrapper.declarations.end(), it.decls.begin(), it.decls.end()); else wrapper.children.push_back(it); }
            add_style_rule(wrapper, o, env, &sr.selectors, sctx, layer, layer_name);
        }
    }
}
void StyleSheetSet::add_rules(const std::vector<BlockItem> *items_, const std::vector<std::shared_ptr<Rule>> *top, Origin o, const Environment &env,
                              const SelectorList *parent, SelectorContext &sctx, int layer, const std::string &layer_name) {
    std::vector<std::shared_ptr<Rule>> list;
    if (top) list = *top;
    if (items_) for (const auto &b : *items_) if (b.rule) list.push_back(b.rule);
    for (const auto &rp : list) {
        const Rule &r = *rp;
        if (!r.at) { add_style_rule(r, o, env, parent, sctx, layer, layer_name); continue; }
        const std::string n = lower(r.name);
        if (n == "media") { if (r.has_block && media_matches(r.prelude, env)) add_rules(&r.children, nullptr, o, env, parent, sctx, layer, layer_name); }
        else if (n == "supports") { if (r.has_block && supports_matches(r.prelude)) add_rules(&r.children, nullptr, o, env, parent, sctx, layer, layer_name); }
        else if (n == "layer") {
            auto t = items(r.prelude);
            if (!r.has_block) {   // @layer a, b;  (declares the order)
                std::string cur;
                for (auto *c : t) { if (c->kind == ComponentValue::Preserved && c->token.type == Token::Comma) { layer_for(layer_name.empty() ? cur : layer_name + "." + cur); cur.clear(); } else cur += serialize_component_values(CVList{*c}); }
                if (!cur.empty()) layer_for(layer_name.empty() ? cur : layer_name + "." + cur);
                continue;
            }
            std::string name = serialize_component_values(r.prelude);
            if (name.empty()) name = "@anon" + std::to_string(next_order_);
            const std::string full = layer_name.empty() ? name : layer_name + "." + name;
            add_rules(&r.children, nullptr, o, env, parent, sctx, layer_for(full), full);
        }
        else if (n == "namespace") {
            auto t = items(r.prelude);
            if (t.size() == 1) { sctx.namespaces[""] = t[0]->token.value; }
            else if (t.size() == 2 && t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident) sctx.namespaces[t[0]->token.value] = t[1]->token.value;
        }
        else if (n == "scope") { if (r.has_block) add_rules(&r.children, nullptr, o, env, parent, sctx, layer, layer_name); }
        else if (n == "import" && !r.has_block && res_ && depth_ < 8) {
            auto t = items(r.prelude);
            if (t.empty()) continue;
            std::string href;
            if (t[0]->kind == ComponentValue::Preserved && (t[0]->token.type == Token::Url || t[0]->token.type == Token::String)) href = t[0]->token.value;
            else if (t[0]->kind == ComponentValue::Func) { for (auto &x : t[0]->values) if (x.kind == ComponentValue::Preserved && x.token.type == Token::String) href = x.token.value; }
            if (href.empty()) continue;
            CVList media; bool after = false;
            for (const auto &cv : r.prelude) { if (!after) { if (&cv == t[0]) after = true; continue; } media.push_back(cv); }
            // layer() / supports() conditions: layer() is accepted (unlayered here), supports() evaluated
            CVList mq; bool ok = true;
            for (auto &cv : media) {
                if (cv.kind == ComponentValue::Func) { std::string fn = cv.token.value; for (auto &ch : fn) if (ch >= 'A' && ch <= 'Z') ch += 32; if (fn == "supports") ok = ok && supports_matches(cv.values); continue; }
                if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Ident) { std::string id = cv.token.value; for (auto &ch : id) if (ch >= 'A' && ch <= 'Z') ch += 32; if (id == "layer") continue; }
                mq.push_back(cv);
            }
            if (!ok || !media_matches(mq, env)) continue;
            const std::string url = resolve_url(base_, href);
            std::string css;
            if (res_->text(url, css)) add(css, o, env, url, res_, depth_ + 1);
        }
        else if (n == "-moz-document" || n == "document") {}
        // @import (fetched by the loader), @font-face, @keyframes, @page, @property, @counter-style, @container,
        // @starting-style, @font-feature-values: handled by their own modules (not style rules for elements)
    }
}
void StyleSheetSet::add(const std::string &css, Origin origin, const Environment &env, const std::string &base_url, Resources *res, int depth) {
    const std::string sb = base_; Resources *sr = res_; const int sd = depth_;
    base_ = base_url; res_ = res; depth_ = depth;
    const std::u32string src = decode_utf8(css);
    Parser p(tokenize(src), &src);
    auto rules = p.parse_stylesheet();
    SelectorContext sctx;
    add_rules(nullptr, &rules, origin, env, nullptr, sctx, layer_for(""), "");
    base_ = sb; res_ = sr; depth_ = sd;
}
bool media_matches(const std::string &q, const Environment &env) {
    const std::u32string s = decode_utf8(q); Parser p(tokenize(s)); return media_matches(p.parse_component_value_list(), env);
}
// url() references in a declaration value become absolute against the style sheet's URL
static void absolutize_urls(CVList &l, const std::string &base) {
    for (auto &c : l) {
        if (c.kind == ComponentValue::Preserved && c.token.type == Token::Url) c.token.value = resolve_url(base, c.token.value);
        else if (c.kind == ComponentValue::Func) {
            std::string fn = c.token.value; for (auto &ch : fn) if (ch >= 'A' && ch <= 'Z') ch += 32;
            if (fn == "url" || fn == "src") { for (auto &x : c.values) if (x.kind == ComponentValue::Preserved && x.token.type == Token::String) x.token.value = resolve_url(base, x.token.value); }
            else absolutize_urls(c.values, base);
        } else if (c.kind == ComponentValue::Block) absolutize_urls(c.values, base);
    }
}
void load_document_styles(Document *doc, const std::string &doc_url, Resources &res, StyleSheetSet &sheets, const Environment &env) {
    std::string base = doc_url;
    std::function<void(Node *)> find_base = [&](Node *n) { for (Node *c = n->first_child; c; c = c->next) { if (!c->is_element()) continue; Element *e = c->as_element(); if (e->is_html("base") && e->attr("href")) { base = resolve_url(doc_url, *e->attr("href")); return; } find_base(c); } };
    find_base(doc);
    std::function<void(Node *)> walk = [&](Node *n) {
        for (Node *c = n->first_child; c; c = c->next) {
            if (!c->is_element()) continue;
            Element *e = c->as_element();
            if (e->ns == NS::HTML && e->local_name == "style") {
                if (!(e->attr("media") && !media_matches(*e->attr("media"), env))) {
                    std::string css; for (Node *t = e->first_child; t; t = t->next) if (t->type == NodeType::Text) css += t->data;
                    sheets.add(css, Author, env, base, &res);
                }
            } else if (e->ns == NS::HTML && e->local_name == "link" && e->attr("href") && !e->attr("disabled")) {
                std::string rel = e->attr("rel") ? *e->attr("rel") : std::string(); for (auto &ch : rel) if (ch >= 'A' && ch <= 'Z') ch += 32;
                const bool sheet = (" " + rel + " ").find(" stylesheet ") != std::string::npos && (" " + rel + " ").find(" alternate ") == std::string::npos;
                if (sheet && !(e->attr("media") && !media_matches(*e->attr("media"), env))) {
                    const std::string url = resolve_url(base, *e->attr("href"));
                    std::string css; if (res.text(url, css)) sheets.add(css, Author, env, url, &res);
                }
            }
            walk(c);
        }
    };
    walk(doc);
}
void StyleSheetSet::candidates(const Element *e, std::vector<std::pair<int, int>> &out) const {
    out.clear();
    out.insert(out.end(), universal_.begin(), universal_.end());
    if (const std::string *id = e->attr("id")) { auto it = by_id_.find(*id); if (it != by_id_.end()) out.insert(out.end(), it->second.begin(), it->second.end()); }
    if (const std::string *cls = e->attr("class")) {
        const std::string &s = *cls; size_t i = 0; std::set<std::string> seen;
        while (i < s.size()) {
            while (i < s.size() && strchr(" \t\n\f\r", s[i])) ++i;
            size_t j = i; while (j < s.size() && !strchr(" \t\n\f\r", s[j])) ++j;
            if (j > i) { const std::string c = s.substr(i, j - i); if (seen.insert(c).second) { auto it = by_class_.find(c); if (it != by_class_.end()) out.insert(out.end(), it->second.begin(), it->second.end()); } }
            i = j;
        }
    }
    { std::string t = e->local_name; if (e->ns == NS::HTML) t = lower(t); auto it = by_tag_.find(t); if (it != by_tag_.end()) out.insert(out.end(), it->second.begin(), it->second.end()); }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}

// ---------------------------------------------------------------- var() substitution
namespace {
using CustomMap = std::map<std::string, CVList>;
bool substitute(const CVList &in, const CustomMap &vars, const Element *e, CVList &out, int depth = 0);
bool substitute_fn(const ComponentValue &c, const CustomMap &vars, const Element *e, CVList &out, int depth) {
    const std::string fn = lower(c.token.value);
    // split var(--name [, fallback])
    CVList name_part, fallback; bool comma = false;
    for (auto &x : c.values) { if (!comma && x.kind == ComponentValue::Preserved && x.token.type == Token::Comma) { comma = true; continue; } (comma ? fallback : name_part).push_back(x); }
    auto n = items(name_part);
    if (fn == "var") {
        if (n.size() != 1 || n[0]->kind != ComponentValue::Preserved || n[0]->token.type != Token::Ident || n[0]->token.value.rfind("--", 0) != 0) return false;
        auto it = vars.find(n[0]->token.value);
        if (it != vars.end()) { out.insert(out.end(), it->second.begin(), it->second.end()); return true; }
        if (!comma) return false;
        return substitute(fallback, vars, e, out, depth + 1);
    }
    if (fn == "env") {
        if (n.size() != 1 || n[0]->kind != ComponentValue::Preserved || n[0]->token.type != Token::Ident) return false;
        const std::string v = lower(n[0]->token.value);
        if (v.rfind("safe-area-inset-", 0) == 0 || v.rfind("safe-area-max-inset-", 0) == 0 || v.rfind("keyboard-inset-", 0) == 0) { auto z = text_cv("0px"); out.insert(out.end(), z.begin(), z.end()); return true; }
        if (!comma) return false;
        return substitute(fallback, vars, e, out, depth + 1);
    }
    // attr(name [type]? [, fallback]?)
    if (n.empty() || n[0]->kind != ComponentValue::Preserved || n[0]->token.type != Token::Ident) return false;
    const std::string *av = e ? e->attr(lower(n[0]->token.value)) : nullptr;
    if (av) { ComponentValue s; s.kind = ComponentValue::Preserved; s.token.type = Token::String; s.token.value = *av; out.push_back(s); return true; }
    if (comma) return substitute(fallback, vars, e, out, depth + 1);
    ComponentValue s; s.kind = ComponentValue::Preserved; s.token.type = Token::String; out.push_back(s);
    return true;
}
bool substitute(const CVList &in, const CustomMap &vars, const Element *e, CVList &out, int depth) {
    if (depth > 64) return false;
    for (const auto &c : in) {
        if (c.kind == ComponentValue::Func) {
            const std::string fn = lower(c.token.value);
            if (fn == "var" || fn == "env" || fn == "attr") { if (!substitute_fn(c, vars, e, out, depth)) return false; continue; }
            ComponentValue f = c; f.values.clear();
            if (!substitute(c.values, vars, e, f.values, depth + 1)) return false;
            out.push_back(f); continue;
        }
        if (c.kind == ComponentValue::Block) {
            ComponentValue b = c; b.values.clear();
            if (!substitute(c.values, vars, e, b.values, depth + 1)) return false;
            out.push_back(b); continue;
        }
        out.push_back(c);
    }
    return true;
}
bool mentions_var(const CVList &l) {
    for (auto &c : l) { if (c.kind == ComponentValue::Func && (lower(c.token.value) == "var" || lower(c.token.value) == "env" || lower(c.token.value) == "attr")) return true; if ((c.kind == ComponentValue::Func || c.kind == ComponentValue::Block) && mentions_var(c.values)) return true; }
    return false;
}
} // namespace

double ComputedStyle::font_size() const { const int id = prop_id("font-size"); return v.empty() ? 16 : v[static_cast<size_t>(id)].len.px; }

// ---------------------------------------------------------------- the cascade
void compute_style(const Element *e, const ComputedStyle *parent, const StyleContext &ctx, ComputedStyle &out, const char *pseudo) {
    const int N = prop_count();
    out.v.assign(static_cast<size_t>(N), CValue());
    out.custom.clear();
    // 1. the matched declarations, with their cascade sort keys
    struct Entry { const LonghandDecl *d; unsigned long long key; int seq; };
    std::vector<Entry> entries;
    std::vector<LonghandDecl> inline_decls;
    std::vector<std::pair<int, int>> cand;
    MatchContext mc; mc.quirks = ctx.quirks; mc.for_pseudo = pseudo != nullptr;
    auto make_key = [](int origin, bool important, int layer, uint32_t spec, int order, bool inl) -> unsigned long long {
        // origin + importance rank (UA normal < author normal < author important < UA important)
        int rank = !important ? (origin == UserAgent ? 0 : 1) : (origin == Author ? 2 : 3);
        // layers: for normal declarations a later (higher) layer wins and unlayered is highest; reversed for important
        const int lay = !important ? layer : (1 << 30) - layer;
        unsigned long long k = static_cast<unsigned long long>(rank);
        k = (k << 31) | (lay & 0x7fffffff);
        k = (k << 1) | (inl ? 1 : 0);
        k = (k << 30) | (spec & 0x3fffffff);
        (void)order;
        return k;
    };
    if (ctx.sheets) {
        ctx.sheets->candidates(e, cand);
        int last_rule = -1;
        for (auto &rs : cand) {
            const StyleRule &r = ctx.sheets->rules()[static_cast<size_t>(rs.first)];
            const ComplexSelector &cs = r.selectors[static_cast<size_t>(rs.second)];
            if (pseudo ? cs.pseudo_element != pseudo : !cs.pseudo_element.empty()) continue;
            if (!matches(cs, e, mc)) continue;
            if (rs.first == last_rule) continue;   // one selector of a rule matching is enough (the candidates are sorted; specificity: max below)
            uint32_t spec = 0;
            for (const auto &s2 : r.selectors) if ((pseudo ? s2.pseudo_element == pseudo : s2.pseudo_element.empty()) && s2.specificity > spec && matches(s2, e, mc)) spec = s2.specificity;
            last_rule = rs.first;
            for (const auto &d : r.decls) entries.push_back({&d, make_key(r.origin, d.important, r.layer, spec, r.order, false), r.order});
        }
    }
    // presentational hints: author origin, specificity 0, before every author style sheet (the lowest "layer")
    std::vector<LonghandDecl> hint_decls;
    {
        const std::string h = pseudo ? std::string() : presentational_hints(e, ctx.quirks);
        if (!h.empty()) {
            const std::u32string src = decode_utf8(h);
            Parser p(tokenize(src), &src);
            for (auto &bi : p.parse_block_contents()) for (auto &d : bi.decls) expand_declaration(d, hint_decls);
            for (const auto &d : hint_decls) entries.push_back({&d, make_key(Author, false, 0, 0, -1, false), -1});
        }
    }
    if (const std::string *style = pseudo ? nullptr : e->attr("style")) {
        const std::u32string src = decode_utf8(*style);
        Parser p(tokenize(src), &src);
        auto items_ = p.parse_block_contents();
        for (auto &bi : items_) for (auto &d : bi.decls) expand_declaration(d, inline_decls);
        for (const auto &d : inline_decls) entries.push_back({&d, make_key(Author, d.important, 1 << 30, 0, 1 << 30, true), 1 << 30});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.key != b.key ? a.key < b.key : a.seq < b.seq; });

    // 2. custom properties: inherited, then the cascaded ones (var() inside them substituted, cycles -> invalid)
    if (parent) out.custom = parent->custom;
    {
        std::map<std::string, const LonghandDecl *> winners;
        for (auto &en : entries) if (!en.d->custom.empty() && en.d->custom.rfind("--", 0) == 0) winners[en.d->custom] = en.d;
        std::map<std::string, int> state;   // 1 resolving, 2 done
        std::function<void(const std::string &)> resolve = [&](const std::string &name) {
            auto w = winners.find(name);
            if (w == winners.end() || state[name] == 2) return;
            if (state[name] == 1) { out.custom.erase(name); state[name] = 2; return; }   // a cycle
            state[name] = 1;
            const CVList &val = w->second->value;
            auto t = items(val);
            std::string kw;
            if (t.size() == 1 && t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident) kw = lower(t[0]->token.value);
            if (kw == "initial") out.custom.erase(name);
            else if (kw == "inherit" || kw == "unset" || kw == "revert" || kw == "revert-layer") { if (parent && parent->custom.count(name)) out.custom[name] = parent->custom.at(name); else out.custom.erase(name); }
            else {
                // dependencies first
                std::function<void(const CVList &)> deps = [&](const CVList &l) {
                    for (auto &c : l) {
                        if (c.kind == ComponentValue::Func && lower(c.token.value) == "var") { for (auto &x : c.values) if (x.kind == ComponentValue::Preserved && x.token.type == Token::Ident && x.token.value.rfind("--", 0) == 0) { if (state[x.token.value] == 1) { state[name] = 3; } resolve(x.token.value); break; } }
                        if (c.kind == ComponentValue::Func || c.kind == ComponentValue::Block) deps(c.values);
                    }
                };
                deps(val);
                if (state[name] == 3 || state[name] == 2) { out.custom.erase(name); state[name] = 2; return; }
                CVList sub;
                if (substitute(val, out.custom, e, sub)) out.custom[name] = sub; else out.custom.erase(name);
            }
            state[name] = 2;
        };
        for (auto &w : winners) resolve(w.first);
    }
    // 3. writing mode and direction decide the logical -> physical mapping
    const int WM = prop_id("writing-mode"), DIR = prop_id("direction"), FS = prop_id("font-size"), LH = prop_id("line-height"), COLOR = prop_id("color"), DISPLAY = prop_id("display");
    // per property: the winning value (after expansion of var() shorthands), and whether it came from the author origin
    std::vector<const CVList *> win(static_cast<size_t>(N), nullptr);
    std::vector<CVList> owned; owned.reserve(entries.size() * 2 + 8);
    std::vector<int> win_origin(static_cast<size_t>(N), -1);
    std::vector<bool> win_invalid(static_cast<size_t>(N), false);
    bool vertical = false, rtl = false;
    auto apply = [&](bool phase_dir) {
        for (auto &en : entries) {
            const LonghandDecl &d = *en.d;
            if (!d.custom.empty() && d.custom.rfind("@sh:", 0) != 0) continue;   // custom property
            std::vector<LonghandDecl> expanded;
            const LonghandDecl *list = &d; size_t count = 1;
            if (d.pending_var) {
                CVList sub;
                const bool ok = substitute(d.value, out.custom, e, sub);
                if (d.custom.rfind("@sh:", 0) == 0) {
                    Declaration sd; sd.name = d.custom.substr(4); sd.value = sub; sd.important = d.important;
                    if (!ok || !expand_declaration(sd, expanded)) {
                        // the shorthand's longhands become unset: expand a dummy to learn which
                        Declaration probe; probe.name = sd.name; probe.value = text_cv("initial");
                        expanded.clear(); expand_declaration(probe, expanded);
                        for (auto &x : expanded) x.value = text_cv("unset");
                    }
                } else {
                    LonghandDecl x = d; x.pending_var = false; x.value = ok ? sub : text_cv("unset");
                    if (ok) { ComputeContext cc; cc.quirks = ctx.quirks; CValue tmp; auto vi = items(sub); std::string k; const bool wide = vi.size() == 1 && vi[0]->kind == ComponentValue::Preserved && vi[0]->token.type == Token::Ident && (k = lower(vi[0]->token.value), k == "inherit" || k == "initial" || k == "unset" || k == "revert" || k == "revert-layer");
                        if (!wide && !compute_value(x.id, sub, cc, nullptr, tmp)) x.value = text_cv("unset"); }
                    expanded.push_back(x);
                }
                list = expanded.data(); count = expanded.size();
            }
            for (size_t k = 0; k < count; ++k) {
                const LonghandDecl &l = list[k];
                if (l.id < 0) continue;
                int id = l.id;
                if (phase_dir != (id == WM || id == DIR)) continue;
                if (is_logical(id)) id = logical_to_physical(id, vertical, rtl);
                if (l.shorthand == -2 && !ctx.quirks) continue;   // valid only in quirks mode
                if (count > 1 || d.pending_var) { owned.push_back(l.value); win[static_cast<size_t>(id)] = &owned.back(); }
                else win[static_cast<size_t>(id)] = &l.value;
                win_origin[static_cast<size_t>(id)] = static_cast<int>((en.key >> 62) & 3);
            }
        }
    };
    apply(true);
    // 4. computing: inherit / initial / the value
    ComputeContext cc;
    cc.quirks = ctx.quirks;
    cc.parent = parent ? parent->v.data() : nullptr;
    cc.parent_font_size = parent ? parent->font_size() : 16;
    cc.units.root_font_size = parent ? ctx.root_font_size : 16;
    cc.units.root_line_height = ctx.root_line_height;
    cc.units.vw = ctx.env.width; cc.units.vh = ctx.env.height;
    cc.units.font_size = cc.parent_font_size; cc.units.ex = cc.units.ch = cc.parent_font_size * 0.5;
    auto compute_one = [&](int id) {
        const PropInfo &p = prop(id);
        const CVList *val = win[static_cast<size_t>(id)];
        std::string kw;
        if (val) { auto t = items(*val); if (t.size() == 1 && t[0]->kind == ComponentValue::Preserved && t[0]->token.type == Token::Ident) kw = lower(t[0]->token.value); }
        if (kw == "revert" || kw == "revert-layer") kw = "unset";   // (no user origin; author revert -> the UA value below is approximated by unset)
        const bool inherit = kw == "inherit" || (kw == "unset" && p.inherited) || (!val && p.inherited);
        if (inherit) { if (parent) { out.v[static_cast<size_t>(id)] = parent->v[static_cast<size_t>(id)]; return; } initial_value(id, cc, out.v[static_cast<size_t>(id)]); return; }
        if (!val || kw == "initial" || kw == "unset") { initial_value(id, cc, out.v[static_cast<size_t>(id)]); return; }
        CValue r;
        if (compute_value(id, *val, cc, out.v.data(), r)) out.v[static_cast<size_t>(id)] = r;
        else if (p.inherited && parent) out.v[static_cast<size_t>(id)] = parent->v[static_cast<size_t>(id)];
        else initial_value(id, cc, out.v[static_cast<size_t>(id)]);
    };
    compute_one(WM); compute_one(DIR);
    vertical = out.v[static_cast<size_t>(WM)].kw != "horizontal-tb";
    rtl = out.v[static_cast<size_t>(DIR)].kw == "rtl";
    apply(false);
    // font-size first (em of the parent), then the element's own font-relative units are known
    compute_one(FS);
    cc.units.font_size = out.font_size(); cc.units.ex = cc.units.ch = cc.units.font_size * 0.5; cc.units.cap = cc.units.font_size * 0.7; cc.units.ic = cc.units.font_size;
    if (!parent) cc.units.root_font_size = cc.units.font_size;
    compute_one(LH);
    {   const CValue &lh = out.v[static_cast<size_t>(LH)];
        cc.units.line_height = lh.type == CValue::Number ? lh.num * cc.units.font_size : lh.type == CValue::Length ? lh.len.px : cc.units.font_size * 1.2;
        if (!parent) cc.units.root_line_height = cc.units.line_height; }
    compute_one(COLOR);
    // border / outline / column-rule styles before their widths
    for (const char *n : {"border-top-style","border-right-style","border-bottom-style","border-left-style","outline-style","column-rule-style"}) compute_one(prop_id(n));
    for (int id = 0; id < N; ++id) {
        if (id == WM || id == DIR || id == FS || id == LH || id == COLOR || is_logical(id)) continue;
        const std::string n = prop(id).name;
        if (n == "border-top-style" || n == "border-right-style" || n == "border-bottom-style" || n == "border-left-style" || n == "outline-style" || n == "column-rule-style") continue;
        compute_one(id);
    }
    // (CSS UI 4: outline-width is no longer zeroed by outline-style: none; borders and column rules still are)
    for (const char *side : {"border-top","border-right","border-bottom","border-left","column-rule"}) {
        const std::string sn = std::string(side) + "-style", wn = std::string(side) + "-width";
        const CValue &st = out.v[static_cast<size_t>(prop_id(sn))];
        if (st.type == CValue::Keyword && (st.kw == "none" || st.kw == "hidden")) { CValue &w = out.v[static_cast<size_t>(prop_id(wn))]; w.type = CValue::Length; w.len = LengthPct(); }
    }
    // text-align: match-parent -> the parent's alignment, start / end made absolute with the parent's direction
    {
        CValue &ta = out.v[static_cast<size_t>(prop_id("text-align"))];
        if (ta.type == CValue::Keyword && ta.kw == "match-parent") {
            const std::string pk = parent ? parent->v[static_cast<size_t>(prop_id("text-align"))].kw : std::string("start");
            const bool prtl = parent && parent->v[static_cast<size_t>(DIR)].kw == "rtl";
            ta.kw = pk == "start" ? (prtl ? "right" : "left") : pk == "end" ? (prtl ? "left" : "right") : pk;
        }
    }
    // 5. display: blockification (root, floats, absolutely positioned boxes, flex / grid items) and float with position
    {
        CValue &d = out.v[static_cast<size_t>(DISPLAY)];
        const std::string pos = out.v[static_cast<size_t>(prop_id("position"))].kw;
        CValue &fl = out.v[static_cast<size_t>(prop_id("float"))];
        const bool abspos = pos == "absolute" || pos == "fixed";
        if (abspos) { fl.kw = "none"; }
        const std::string pd = parent ? parent->v[static_cast<size_t>(DISPLAY)].kw : std::string();
        const bool flex_or_grid_item = parent && (pd == "flex" || pd == "inline-flex" || pd == "grid" || pd == "inline-grid");
        const bool blockify = !parent || abspos || fl.kw != "none" || flex_or_grid_item;
        out.original_display = d.kw;
        if (blockify && d.type == CValue::Keyword) {
            std::string &k = d.kw;
            if (!parent && k == "contents") k = "block";
            if (k == "inline" || k == "inline-block" || k == "run-in" || k == "table-row-group" || k == "table-column" || k == "table-column-group" ||
                k == "table-header-group" || k == "table-footer-group" || k == "table-row" || k == "table-cell" || k == "table-caption") k = "block";
            else if (k == "inline-flex") k = "flex"; else if (k == "inline-grid") k = "grid"; else if (k == "inline-table") k = "table";
            else if (k == "-webkit-inline-box") k = "-webkit-box"; else if (k == "ruby") k = "block ruby";
            else if (k.rfind("inline ", 0) == 0) k = "block" + k.substr(6);
        }
    }
}

}} // namespace ppe::css

namespace ppe { namespace css {
bool compute_pseudo_style(const Element *e, const char *pseudo, const ComputedStyle &element_style, const StyleContext &ctx, ComputedStyle &out) {
    // quick reject: does any rule target this pseudo-element for e?
    if (!ctx.sheets) return false;
    std::vector<std::pair<int, int>> cand; ctx.sheets->candidates(e, cand);
    MatchContext mc; mc.quirks = ctx.quirks; mc.for_pseudo = true;
    bool any = false;
    for (auto &rs : cand) { const ComplexSelector &cs = ctx.sheets->rules()[static_cast<size_t>(rs.first)].selectors[static_cast<size_t>(rs.second)]; if (cs.pseudo_element == pseudo && matches(cs, e, mc)) { any = true; break; } }
    if (!any) return false;
    compute_style(e, &element_style, ctx, out, pseudo);
    const CValue &c = out.v[static_cast<size_t>(prop_id("content"))];
    if (c.type == CValue::Raw && (c.raw == "normal" || c.raw == "none")) return false;
    if (c.type != CValue::Raw) return false;
    return out.v[static_cast<size_t>(prop_id("display"))].kw != "none";
}
}}
