// ppengine - Selectors Level 4: parsing (from CSS component values), specificity, and matching against the native DOM.
#pragma once
#include "css_syntax.hpp"
#include "dom.hpp"
#include <functional>
#include <map>

namespace ppe { namespace css {

enum class Combinator : uint8_t { None, Descendant, Child, NextSibling, SubsequentSibling };
struct ComplexSelector;
struct SimpleSelector {
    enum Kind : uint8_t { Type, Universal, Id, Class, Attribute, PseudoClass, PseudoElement } kind = Universal;
    enum AttrOp : uint8_t { Exists, Equals, Includes, DashMatch, Prefix, Suffix, Substring } op = Exists;
    enum NsMode : uint8_t { NsDefault, NsAny, NsNone, NsNamed } ns = NsDefault;
    std::string ns_uri;          // NsNamed
    std::string name;            // type (lowercased), id, class, attribute name (lowercased), pseudo name (lowercased)
    std::string value;           // attribute value; :lang / :dir argument
    char case_flag = 0;          // 'i' / 's' / 0 (attribute)
    std::vector<ComplexSelector> args;   // :is :where :not :has (relative) :nth-*(... of S)
    long a = 0, b = 0;           // :nth-*
    std::vector<std::string> langs;      // :lang() ranges
};
struct Compound { std::vector<SimpleSelector> simples; };
struct ComplexSelector {
    std::vector<Compound> compounds;           // left to right
    std::vector<Combinator> combinators;       // combinators[i] joins compounds[i] and compounds[i+1]
    Combinator leading = Combinator::None;     // relative selectors (:has)
    std::string pseudo_element;                // the subject's pseudo-element, if any ("before", ...)
    uint32_t specificity = 0;                  // a << 20 | b << 10 | c
};
using SelectorList = std::vector<ComplexSelector>;

struct SelectorContext {
    std::map<std::string, std::string> namespaces;   // @namespace prefixes; "" = the default namespace
    bool quirks = false;
};
// false: invalid selector list (a SyntaxError for querySelectorAll)
bool parse_selector_list(const std::string &text, SelectorList &out, const SelectorContext &ctx = SelectorContext());
bool parse_selector_list(const CVList &in, SelectorList &out, const SelectorContext &ctx);

// element states that the DOM does not tell (hover, focus, ...): the engine answers them
enum class ElementState : uint8_t { Hover, Active, Focus, FocusVisible, FocusWithin, Visited, Target, Checked, Indeterminate };
struct MatchContext {
    const Element *scope = nullptr;                  // :scope (null: the root element)
    bool quirks = false;
    bool for_pseudo = false;                         // matching a ::before / ::after rule: its pseudo-element part is the box being styled
    std::function<bool(const Element *, ElementState)> state;
};
bool matches(const ComplexSelector &s, const Element *e, const MatchContext &ctx);
bool matches_any(const SelectorList &l, const Element *e, const MatchContext &ctx);   // pseudo-element selectors never match an element

}} // namespace ppe::css
