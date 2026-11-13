// ppengine - stylesheets, media queries, the cascade and computed styles (CSS Cascade 5 / Nesting / Media Queries 4).
#pragma once
#include "css_props.hpp"
#include "css_selectors.hpp"
#include "dom.hpp"
#include "resources.hpp"
#include <map>
#include <unordered_map>

namespace ppe { namespace css {

enum Origin : uint8_t { UserAgent = 0, Author = 2 };
struct Environment {          // what media queries and viewport units see
    double width = 1280, height = 720, dppx = 1;
    bool scripting = true, dark = false, reduced_motion = false, hover = true, fine_pointer = true, print = false;
};
struct StyleRule {
    SelectorList selectors;
    std::vector<LonghandDecl> decls;
    Origin origin = Author;
    int order = 0;            // source order across all sheets
    int layer = 0;            // cascade layer order (higher wins for normal declarations; unlayered is highest)
};
class StyleSheetSet {
public:
    void add(const std::string &css, Origin origin, const Environment &env, const std::string &base_url = std::string(), Resources *res = nullptr, int depth = 0);
    const std::vector<StyleRule> &rules() const { return rules_; }
    // the rules that may match an element (by id / class / tag of their selectors' subjects)
    void candidates(const Element *e, std::vector<std::pair<int, int>> &out) const;   // (rule index, selector index)
private:
    std::vector<StyleRule> rules_;
    std::unordered_map<std::string, std::vector<std::pair<int, int>>> by_id_, by_class_, by_tag_;
    std::vector<std::pair<int, int>> universal_;
    std::map<std::string, int> layer_order_;
    int next_order_ = 0, next_layer_ = 1;
    std::string base_; Resources *res_ = nullptr; int depth_ = 0;
    void add_rules(const std::vector<BlockItem> *items, const std::vector<std::shared_ptr<Rule>> *top, Origin o, const Environment &env,
                   const SelectorList *parent, SelectorContext &sctx, int layer, const std::string &layer_name);
    void add_style_rule(const Rule &r, Origin o, const Environment &env, const SelectorList *parent, SelectorContext &sctx, int layer, const std::string &layer_name);
    int layer_for(const std::string &name);
};
bool media_matches(const CVList &prelude, const Environment &env);
bool media_matches(const std::string &query, const Environment &env);
// every <style> and <link rel=stylesheet> of the document in tree order (with <base href>, media, @import)
void load_document_styles(Document *doc, const std::string &doc_url, Resources &res, StyleSheetSet &sheets, const Environment &env);
bool supports_matches(const CVList &prelude);

struct ComputedStyle {
    std::vector<CValue> v;                         // by property id
    std::map<std::string, CVList> custom;          // custom properties (inherited), with var() substituted
    std::string original_display;                  // display before blockification (static positions of abspos boxes)
    double font_size() const;
    const CValue &operator[](int id) const { return v[static_cast<size_t>(id)]; }
};
struct StyleContext {
    const StyleSheetSet *sheets = nullptr;
    Environment env;
    bool quirks = false;
    double root_font_size = 16, root_line_height = 19.2;
};
// the computed style of e (parent: the parent element's computed style, nullptr for the root)
void compute_style(const Element *e, const ComputedStyle *parent, const StyleContext &ctx, ComputedStyle &out, const char *pseudo = nullptr);
// a ::before / ::after style (parent: the element's own style); false when no rule gives it content
bool compute_pseudo_style(const Element *e, const char *pseudo, const ComputedStyle &element_style, const StyleContext &ctx, ComputedStyle &out);

}} // namespace ppe::css
