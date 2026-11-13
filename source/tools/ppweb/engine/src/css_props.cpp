// ppengine - CSS property database (longhands, shorthands, logical properties) and computed values.
#include "css_props.hpp"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <functional>

namespace ppe { namespace css {

#define LP_SIZING "auto min-content max-content fit-content -webkit-fill-available stretch"
static const PropInfo kProps[] = {
    // name, inherited, initial, kind, keywords, flags
    {"display", false, "inline", Kind::Display, "", 0},
    {"position", false, "static", Kind::Keyword, "static relative absolute fixed sticky", 0},
    {"float", false, "none", Kind::Keyword, "none left right inline-start inline-end", 0},
    {"clear", false, "none", Kind::Keyword, "none left right both inline-start inline-end", 0},
    {"visibility", true, "visible", Kind::Keyword, "visible hidden collapse", 0},
    {"box-sizing", false, "content-box", Kind::Keyword, "content-box border-box", 0},
    {"overflow-x", false, "visible", Kind::Keyword, "visible hidden clip scroll auto overlay", 0},
    {"overflow-y", false, "visible", Kind::Keyword, "visible hidden clip scroll auto overlay", 0},
    {"top", false, "auto", Kind::LengthPct, "auto", 0},
    {"right", false, "auto", Kind::LengthPct, "auto", 0},
    {"bottom", false, "auto", Kind::LengthPct, "auto", 0},
    {"left", false, "auto", Kind::LengthPct, "auto", 0},
    {"width", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"height", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"min-width", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"min-height", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"max-width", false, "none", Kind::LengthPct, "none min-content max-content fit-content -webkit-fill-available stretch", NonNeg},
    {"max-height", false, "none", Kind::LengthPct, "none min-content max-content fit-content -webkit-fill-available stretch", NonNeg},
    {"margin-top", false, "0px", Kind::LengthPct, "auto", 0},
    {"margin-right", false, "0px", Kind::LengthPct, "auto", 0},
    {"margin-bottom", false, "0px", Kind::LengthPct, "auto", 0},
    {"margin-left", false, "0px", Kind::LengthPct, "auto", 0},
    {"padding-top", false, "0px", Kind::LengthPct, "", NonNeg},
    {"padding-right", false, "0px", Kind::LengthPct, "", NonNeg},
    {"padding-bottom", false, "0px", Kind::LengthPct, "", NonNeg},
    {"padding-left", false, "0px", Kind::LengthPct, "", NonNeg},
    {"border-top-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-right-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-bottom-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-left-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-top-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-right-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-bottom-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-left-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-top-color", false, "currentcolor", Kind::Color, "", 0},
    {"border-right-color", false, "currentcolor", Kind::Color, "", 0},
    {"border-bottom-color", false, "currentcolor", Kind::Color, "", 0},
    {"border-left-color", false, "currentcolor", Kind::Color, "", 0},
    {"border-top-left-radius", false, "0px", Kind::Raw, "", 0},
    {"border-top-right-radius", false, "0px", Kind::Raw, "", 0},
    {"border-bottom-right-radius", false, "0px", Kind::Raw, "", 0},
    {"border-bottom-left-radius", false, "0px", Kind::Raw, "", 0},
    {"border-image-source", false, "none", Kind::Raw, "", 0},
    {"border-image-slice", false, "100%", Kind::Raw, "", 0},
    {"border-image-width", false, "1", Kind::Raw, "", 0},
    {"border-image-outset", false, "0", Kind::Raw, "", 0},
    {"border-image-repeat", false, "stretch", Kind::Raw, "", 0},
    {"color", true, "canvastext", Kind::Color, "", 0},
    {"background-color", false, "transparent", Kind::Color, "", 0},
    {"background-image", false, "none", Kind::Raw, "", 0},
    {"background-repeat", false, "repeat", Kind::Raw, "", 0},
    {"background-position-x", false, "0%", Kind::Raw, "", 0},
    {"background-position-y", false, "0%", Kind::Raw, "", 0},
    {"background-size", false, "auto", Kind::Raw, "", 0},
    {"background-attachment", false, "scroll", Kind::Raw, "", 0},
    {"background-clip", false, "border-box", Kind::Raw, "", 0},
    {"background-origin", false, "padding-box", Kind::Raw, "", 0},
    {"font-family", true, "serif", Kind::Raw, "", 0},
    {"font-style", true, "normal", Kind::Raw, "", 0},
    {"font-weight", true, "400", Kind::FontWeight, "", 0},
    {"font-size", true, "medium", Kind::FontSize, "", NonNeg},
    {"font-variant-caps", true, "normal", Kind::Keyword, "normal small-caps all-small-caps petite-caps all-petite-caps unicase titling-caps", 0},
    {"font-variant-ligatures", true, "normal", Kind::Raw, "", 0},
    {"font-variant-numeric", true, "normal", Kind::Raw, "", 0},
    {"font-variant-east-asian", true, "normal", Kind::Raw, "", 0},
    {"font-variant-position", true, "normal", Kind::Keyword, "normal sub super", 0},
    {"font-variant-alternates", true, "normal", Kind::Raw, "", 0},
    {"font-stretch", true, "100%", Kind::Raw, "", 0},
    {"font-kerning", true, "auto", Kind::Keyword, "auto normal none", 0},
    {"font-feature-settings", true, "normal", Kind::Raw, "", 0},
    {"font-variation-settings", true, "normal", Kind::Raw, "", 0},
    {"font-optical-sizing", true, "auto", Kind::Keyword, "auto none", 0},
    {"font-size-adjust", true, "none", Kind::Raw, "", 0},
    {"font-synthesis-weight", true, "auto", Kind::Keyword, "auto none", 0},
    {"font-synthesis-style", true, "auto", Kind::Keyword, "auto none", 0},
    {"line-height", true, "normal", Kind::LineHeight, "", NonNeg},
    {"text-align", true, "start", Kind::Keyword, "start end left right center justify match-parent -webkit-center -webkit-left -webkit-right", 0},
    {"text-align-last", true, "auto", Kind::Keyword, "auto start end left right center justify match-parent", 0},
    {"text-indent", true, "0px", Kind::LengthPct, "", 0},
    {"text-transform", true, "none", Kind::Keyword, "none capitalize uppercase lowercase full-width full-size-kana", 0},
    {"text-decoration-line", false, "none", Kind::KeywordList, "underline overline line-through blink spelling-error grammar-error", 0},
    {"text-decoration-style", false, "solid", Kind::Keyword, "solid double dotted dashed wavy", 0},
    {"text-decoration-color", false, "currentcolor", Kind::Color, "", 0},
    {"text-decoration-thickness", false, "auto", Kind::Raw, "", 0},
    {"text-underline-offset", true, "auto", Kind::Raw, "", 0},
    {"text-underline-position", true, "auto", Kind::Raw, "", 0},
    {"white-space-collapse", true, "collapse", Kind::Keyword, "collapse preserve preserve-breaks preserve-spaces break-spaces discard", 0},
    {"text-wrap-mode", true, "wrap", Kind::Keyword, "wrap nowrap", 0},
    {"text-wrap-style", true, "auto", Kind::Keyword, "auto balance stable pretty", 0},
    {"letter-spacing", true, "normal", Kind::Length, "normal", 0},
    {"word-spacing", true, "0px", Kind::Length, "normal", 0},
    {"vertical-align", false, "baseline", Kind::LengthPct, "baseline sub super text-top text-bottom middle top bottom", 0},
    {"direction", true, "ltr", Kind::Keyword, "ltr rtl", 0},
    {"unicode-bidi", false, "normal", Kind::Keyword, "normal embed isolate bidi-override isolate-override plaintext", 0},
    {"writing-mode", true, "horizontal-tb", Kind::Keyword, "horizontal-tb vertical-rl vertical-lr sideways-rl sideways-lr", 0},
    {"text-orientation", true, "mixed", Kind::Keyword, "mixed upright sideways", 0},
    {"list-style-type", true, "disc", Kind::Raw, "", 0},
    {"list-style-position", true, "outside", Kind::Keyword, "outside inside", 0},
    {"list-style-image", true, "none", Kind::Raw, "", 0},
    {"z-index", false, "auto", Kind::Integer, "auto", 0},
    {"opacity", false, "1", Kind::Number, "", Clamp01 | PctNumber},
    {"flex-direction", false, "row", Kind::Keyword, "row row-reverse column column-reverse", 0},
    {"flex-wrap", false, "nowrap", Kind::Keyword, "nowrap wrap wrap-reverse", 0},
    {"flex-grow", false, "0", Kind::Number, "", NonNeg},
    {"flex-shrink", false, "1", Kind::Number, "", NonNeg},
    {"flex-basis", false, "auto", Kind::LengthPct, "auto content min-content max-content fit-content", NonNeg},
    {"order", false, "0", Kind::Integer, "", 0},
    {"justify-content", false, "normal", Kind::Raw, "", 0},
    {"align-content", false, "normal", Kind::Raw, "", 0},
    {"align-items", false, "normal", Kind::Raw, "", 0},
    {"align-self", false, "auto", Kind::Raw, "", 0},
    {"justify-items", false, "legacy", Kind::Raw, "", 0},
    {"justify-self", false, "auto", Kind::Raw, "", 0},
    {"row-gap", false, "normal", Kind::LengthPct, "normal", NonNeg},
    {"column-gap", false, "normal", Kind::LengthPct, "normal", NonNeg},
    {"grid-template-columns", false, "none", Kind::Raw, "", 0},
    {"grid-template-rows", false, "none", Kind::Raw, "", 0},
    {"grid-template-areas", false, "none", Kind::Raw, "", 0},
    {"grid-auto-flow", false, "row", Kind::Raw, "", 0},
    {"grid-auto-columns", false, "auto", Kind::Raw, "", 0},
    {"grid-auto-rows", false, "auto", Kind::Raw, "", 0},
    {"grid-row-start", false, "auto", Kind::Raw, "", 0},
    {"grid-row-end", false, "auto", Kind::Raw, "", 0},
    {"grid-column-start", false, "auto", Kind::Raw, "", 0},
    {"grid-column-end", false, "auto", Kind::Raw, "", 0},
    {"cursor", true, "auto", Kind::Raw, "", 0},
    {"pointer-events", true, "auto", Kind::Keyword, "auto none visiblepainted visiblefill visiblestroke visible painted fill stroke all bounding-box", 0},
    {"user-select", false, "auto", Kind::Keyword, "auto text none contain all", 0},
    {"content", false, "normal", Kind::Raw, "", 0},
    {"quotes", true, "auto", Kind::Raw, "", 0},
    {"counter-reset", false, "none", Kind::Raw, "", 0},
    {"counter-increment", false, "none", Kind::Raw, "", 0},
    {"counter-set", false, "none", Kind::Raw, "", 0},
    {"transform", false, "none", Kind::Raw, "", 0},
    {"transform-origin", false, "50% 50% 0px", Kind::Raw, "", 0},
    {"transform-style", false, "flat", Kind::Keyword, "flat preserve-3d", 0},
    {"translate", false, "none", Kind::Raw, "", 0},
    {"rotate", false, "none", Kind::Raw, "", 0},
    {"scale", false, "none", Kind::Raw, "", 0},
    {"perspective", false, "none", Kind::Raw, "", 0},
    {"perspective-origin", false, "50% 50%", Kind::Raw, "", 0},
    {"backface-visibility", false, "visible", Kind::Keyword, "visible hidden", 0},
    {"filter", false, "none", Kind::Raw, "", 0},
    {"backdrop-filter", false, "none", Kind::Raw, "", 0},
    {"mix-blend-mode", false, "normal", Kind::Keyword, "normal multiply screen overlay darken lighten color-dodge color-burn hard-light soft-light difference exclusion hue saturation color luminosity plus-darker plus-lighter", 0},
    {"isolation", false, "auto", Kind::Keyword, "auto isolate", 0},
    {"clip-path", false, "none", Kind::Raw, "", 0},
    {"clip", false, "auto", Kind::Raw, "", 0},
    {"mask-image", false, "none", Kind::Raw, "", 0},
    {"box-shadow", false, "none", Kind::Raw, "", 0},
    {"text-shadow", true, "none", Kind::Raw, "", 0},
    {"outline-style", false, "none", Kind::Keyword, "none auto hidden dotted dashed solid double groove ridge inset outset", 0},
    {"outline-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"outline-color", false, "currentcolor", Kind::Color, "auto", 0},
    {"outline-offset", false, "0px", Kind::Length, "", 0},
    {"table-layout", false, "auto", Kind::Keyword, "auto fixed", 0},
    {"border-collapse", true, "separate", Kind::Keyword, "separate collapse", 0},
    {"border-spacing", true, "0px 0px", Kind::Raw, "", 0},
    {"caption-side", true, "top", Kind::Keyword, "top bottom", 0},
    {"empty-cells", true, "show", Kind::Keyword, "show hide", 0},
    {"object-fit", false, "fill", Kind::Keyword, "fill contain cover none scale-down", 0},
    {"object-position", false, "50% 50%", Kind::Raw, "", 0},
    {"overflow-wrap", true, "normal", Kind::Keyword, "normal break-word anywhere", 0},
    {"word-break", true, "normal", Kind::Keyword, "normal break-all keep-all break-word auto-phrase", 0},
    {"line-break", true, "auto", Kind::Keyword, "auto loose normal strict anywhere", 0},
    {"hyphens", true, "manual", Kind::Keyword, "none manual auto", 0},
    {"tab-size", true, "8", Kind::Raw, "", 0},
    {"text-overflow", false, "clip", Kind::Raw, "", 0},
    {"aspect-ratio", false, "auto", Kind::Raw, "", 0},
    {"contain", false, "none", Kind::Raw, "", 0},
    {"content-visibility", false, "visible", Kind::Keyword, "visible auto hidden", 0},
    {"will-change", false, "auto", Kind::Raw, "", 0},
    {"appearance", false, "none", Kind::Raw, "", 0},
    {"resize", false, "none", Kind::Keyword, "none both horizontal vertical block inline", 0},
    {"column-count", false, "auto", Kind::Raw, "", 0},
    {"column-width", false, "auto", Kind::Raw, "", 0},
    {"column-rule-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"column-rule-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"column-rule-color", false, "currentcolor", Kind::Color, "", 0},
    {"column-span", false, "none", Kind::Keyword, "none all", 0},
    {"column-fill", false, "balance", Kind::Keyword, "auto balance balance-all", 0},
    {"scroll-behavior", false, "auto", Kind::Keyword, "auto smooth", 0},
    {"overscroll-behavior-x", false, "auto", Kind::Keyword, "auto contain none", 0},
    {"overscroll-behavior-y", false, "auto", Kind::Keyword, "auto contain none", 0},
    {"scrollbar-width", false, "auto", Kind::Keyword, "auto thin none", 0},
    {"scrollbar-gutter", false, "auto", Kind::Raw, "", 0},
    {"accent-color", true, "auto", Kind::Raw, "", 0},
    {"caret-color", true, "auto", Kind::Raw, "", 0},
    {"color-scheme", true, "normal", Kind::Raw, "", 0},
    {"image-rendering", true, "auto", Kind::Keyword, "auto smooth high-quality pixelated crisp-edges -webkit-optimize-contrast", 0},
    {"text-rendering", true, "auto", Kind::Keyword, "auto optimizespeed optimizelegibility geometricprecision", 0},
    {"-webkit-font-smoothing", true, "auto", Kind::Raw, "", 0},
    {"transition-property", false, "all", Kind::Raw, "", 0},
    {"transition-duration", false, "0s", Kind::Raw, "", 0},
    {"transition-timing-function", false, "ease", Kind::Raw, "", 0},
    {"transition-delay", false, "0s", Kind::Raw, "", 0},
    {"transition-behavior", false, "normal", Kind::Raw, "", 0},
    {"animation-name", false, "none", Kind::Raw, "", 0},
    {"animation-duration", false, "0s", Kind::Raw, "", 0},
    {"animation-timing-function", false, "ease", Kind::Raw, "", 0},
    {"animation-delay", false, "0s", Kind::Raw, "", 0},
    {"animation-iteration-count", false, "1", Kind::Raw, "", 0},
    {"animation-direction", false, "normal", Kind::Raw, "", 0},
    {"animation-fill-mode", false, "none", Kind::Raw, "", 0},
    {"animation-play-state", false, "running", Kind::Raw, "", 0},
    {"field-sizing", false, "fixed", Kind::Keyword, "fixed content", 0},
    {"overflow-clip-margin", false, "0px", Kind::Raw, "", 0},
    {"contain-intrinsic-width", false, "none", Kind::Raw, "", 0},
    {"contain-intrinsic-height", false, "none", Kind::Raw, "", 0},
    {"inset-area", false, "none", Kind::Raw, "", 0},
    {"position-area", false, "none", Kind::Raw, "", 0},
    {"position-try-fallbacks", false, "none", Kind::Raw, "", 0},
    {"position-try-order", false, "normal", Kind::Raw, "", 0},
    {"text-size-adjust", true, "auto", Kind::Raw, "", 0},
    {"-webkit-text-size-adjust", true, "auto", Kind::Raw, "", 0},
    {"-webkit-tap-highlight-color", true, "transparent", Kind::Raw, "", 0},
    {"-webkit-line-clamp", false, "none", Kind::Raw, "", 0},
    {"-webkit-box-orient", false, "horizontal", Kind::Raw, "", 0},
    {"zoom", false, "1", Kind::Raw, "", 0},
    {"fill", true, "black", Kind::Raw, "", 0},
    {"fill-opacity", true, "1", Kind::Raw, "", 0},
    {"fill-rule", true, "nonzero", Kind::Raw, "", 0},
    {"stroke", true, "none", Kind::Raw, "", 0},
    {"stroke-width", true, "1px", Kind::Raw, "", 0},
    {"stroke-opacity", true, "1", Kind::Raw, "", 0},
    {"stroke-linecap", true, "butt", Kind::Raw, "", 0},
    {"stroke-linejoin", true, "miter", Kind::Raw, "", 0},
    // logical longhands (mapped to physical at cascade time)
    {"margin-block-start", false, "0px", Kind::LengthPct, "auto", 0}, {"margin-block-end", false, "0px", Kind::LengthPct, "auto", 0},
    {"margin-inline-start", false, "0px", Kind::LengthPct, "auto", 0}, {"margin-inline-end", false, "0px", Kind::LengthPct, "auto", 0},
    {"padding-block-start", false, "0px", Kind::LengthPct, "", NonNeg}, {"padding-block-end", false, "0px", Kind::LengthPct, "", NonNeg},
    {"padding-inline-start", false, "0px", Kind::LengthPct, "", NonNeg}, {"padding-inline-end", false, "0px", Kind::LengthPct, "", NonNeg},
    {"inset-block-start", false, "auto", Kind::LengthPct, "auto", 0}, {"inset-block-end", false, "auto", Kind::LengthPct, "auto", 0},
    {"inset-inline-start", false, "auto", Kind::LengthPct, "auto", 0}, {"inset-inline-end", false, "auto", Kind::LengthPct, "auto", 0},
    {"block-size", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg}, {"inline-size", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"min-block-size", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg}, {"min-inline-size", false, "auto", Kind::LengthPct, LP_SIZING, NonNeg},
    {"max-block-size", false, "none", Kind::LengthPct, "none min-content max-content fit-content", NonNeg},
    {"max-inline-size", false, "none", Kind::LengthPct, "none min-content max-content fit-content", NonNeg},
    {"border-block-start-width", false, "medium", Kind::BorderWidth, "", NonNeg}, {"border-block-end-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-inline-start-width", false, "medium", Kind::BorderWidth, "", NonNeg}, {"border-inline-end-width", false, "medium", Kind::BorderWidth, "", NonNeg},
    {"border-block-start-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-block-end-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-inline-start-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-inline-end-style", false, "none", Kind::Keyword, "none hidden dotted dashed solid double groove ridge inset outset", 0},
    {"border-block-start-color", false, "currentcolor", Kind::Color, "", 0}, {"border-block-end-color", false, "currentcolor", Kind::Color, "", 0},
    {"border-inline-start-color", false, "currentcolor", Kind::Color, "", 0}, {"border-inline-end-color", false, "currentcolor", Kind::Color, "", 0},
};
static const int kPropCount = sizeof(kProps) / sizeof(kProps[0]);
int prop_count() { return kPropCount; }
const PropInfo &prop(int id) { return kProps[id]; }
int prop_id(const std::string &name) {
    static std::unordered_map<std::string, int> m;
    if (m.empty()) for (int i = 0; i < kPropCount; ++i) m[kProps[i].name] = i;
    auto it = m.find(name);
    if (it != m.end()) return it->second;
    // legacy aliases
    static const std::unordered_map<std::string, std::string> alias = {{"word-wrap","overflow-wrap"},{"-webkit-box-sizing","box-sizing"},
        {"-webkit-transform","transform"},{"-webkit-transform-origin","transform-origin"},{"-webkit-user-select","user-select"},
        {"-webkit-appearance","appearance"},{"-moz-appearance","appearance"},{"grid-row-gap","row-gap"},{"grid-column-gap","column-gap"},
        {"-webkit-flex-direction","flex-direction"},{"-webkit-flex-wrap","flex-wrap"},{"-webkit-flex-grow","flex-grow"},
        {"-webkit-flex-shrink","flex-shrink"},{"-webkit-flex-basis","flex-basis"},{"-webkit-order","order"},
        {"-webkit-justify-content","justify-content"},{"-webkit-align-items","align-items"},{"-webkit-align-self","align-self"},
        {"-webkit-align-content","align-content"},{"-webkit-filter","filter"},{"-webkit-backdrop-filter","backdrop-filter"},
        {"-webkit-clip-path","clip-path"},{"-webkit-mask-image","mask-image"},{"-webkit-box-shadow","box-shadow"},
        {"-webkit-transition-property","transition-property"},{"-webkit-transition-duration","transition-duration"},
        {"-webkit-animation-name","animation-name"},{"-webkit-text-decoration-line","text-decoration-line"},
        {"-webkit-font-feature-settings","font-feature-settings"},{"-webkit-hyphens","hyphens"},{"-webkit-writing-mode","writing-mode"},
        {"-webkit-perspective","perspective"},{"-webkit-backface-visibility","backface-visibility"},{"-webkit-text-align-last","text-align-last"}};
    auto a = alias.find(name);
    if (a != alias.end()) return prop_id(a->second);
    return -1;
}
static bool kw_in(const std::string &k, const char *list) {
    const size_t n = k.size(); const char *p = list;
    while (*p) {
        const char *e = p; while (*e && *e != ' ') ++e;
        if (static_cast<size_t>(e - p) == n && strncmp(p, k.c_str(), n) == 0) return true;
        p = *e ? e + 1 : e;
    }
    return false;
}
static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static bool is_ws(const ComponentValue &c) { return c.kind == ComponentValue::Preserved && c.token.type == Token::Whitespace; }
static std::vector<const ComponentValue *> items(const CVList &v) { std::vector<const ComponentValue *> o; for (auto &c : v) if (!is_ws(c)) o.push_back(&c); return o; }
static bool ident(const ComponentValue *c, std::string *out = nullptr) {
    if (!c || c->kind != ComponentValue::Preserved || c->token.type != Token::Ident) return false;
    if (out) *out = lower(c->token.value);
    return true;
}

// ---------------------------------------------------------------- serialization of component values
static void ser_cv(std::string &o, const ComponentValue &c) {
    if (c.kind == ComponentValue::Block) {
        const char open = c.token.type == Token::LBrace ? '{' : c.token.type == Token::LBracket ? '[' : '(';
        const char close = open == '{' ? '}' : open == '[' ? ']' : ')';
        o += open; for (auto &k : c.values) ser_cv(o, k); o += close; return;
    }
    if (c.kind == ComponentValue::Func) { o += c.token.value + "("; for (auto &k : c.values) ser_cv(o, k); o += ")"; return; }
    const Token &t = c.token;
    switch (t.type) {
    case Token::Ident: o += t.value; break;
    case Token::AtKeyword: o += "@" + t.value; break;
    case Token::Hash: o += "#" + t.value; break;
    case Token::String: { o += '"'; for (char ch : t.value) { if (ch == '"' || ch == '\\') o += '\\'; o += ch; } o += '"'; break; }
    case Token::Url: o += "url(" + t.value + ")"; break;
    case Token::Delim: { std::u32string d(1, (char32_t)t.delim); o += encode_utf8(d); break; }
    case Token::Number: o += t.repr; break;
    case Token::Percentage: o += t.repr + "%"; break;
    case Token::Dimension: o += t.repr + t.unit; break;
    case Token::Whitespace: if (o.empty() || o.back() != ' ') o += ' '; break;
    case Token::Colon: o += ':'; break; case Token::Semicolon: o += ';'; break; case Token::Comma: o += ','; break;
    case Token::CDO: o += "<!--"; break; case Token::CDC: o += "-->"; break;
    case Token::RParen: o += ')'; break; case Token::RBracket: o += ']'; break; case Token::RBrace: o += '}'; break;
    default: break;
    }
}
std::string serialize_component_values(const CVList &l) {
    std::string o; for (auto &c : l) ser_cv(o, c);
    while (!o.empty() && o.back() == ' ') o.pop_back();
    size_t a = 0; while (a < o.size() && o[a] == ' ') ++a;
    return o.substr(a);
}

// ---------------------------------------------------------------- computing values
static const PctAs pct_for(const PropInfo &p) { (void)p; return PctAs::Length; }
static bool one_length(const CVList &v, const ComputeContext &ctx, bool pct_ok, bool nonneg, LengthPct &out, bool quirks_unitless = false) {
    auto it = items(v);
    if (it.size() != 1) return false;
    NumericValue n;
    if (!parse_numeric(*it[0], n, pct_ok ? PctAs::Length : PctAs::None)) return false;
    // quirks mode: unitless lengths are px for some properties
    if (quirks_unitless && n.type.is_number() && !n.is_calc && n.node->op == CalcNode::Leaf) { n.node->unit = Unit::Px; n.type.length = 1; }
    if (!compute_length(n, ctx.units, out)) return false;
    if (!pct_ok && out.has_pct) return false;
    if (nonneg && !n.is_calc && n.node->op == CalcNode::Leaf && n.node->value < 0) return false;
    if (nonneg && n.is_calc && !out.has_pct && !out.tree && out.px < 0) out.px = 0;   // calc() clamps at computed time
    return true;
}
static bool quirky(const char *name) {
    static const char *const k[] = {"width","height","min-width","min-height","max-width","max-height","top","right","bottom","left",
        "margin-top","margin-right","margin-bottom","margin-left","padding-top","padding-right","padding-bottom","padding-left",
        "font-size","border-top-width","border-right-width","border-bottom-width","border-left-width","letter-spacing","word-spacing",
        "text-indent","vertical-align","line-height", nullptr};
    for (int i = 0; k[i]; ++i) if (!strcmp(k[i], name)) return true;
    return false;
}
static bool parse_display(const CVList &v, std::string &out) {
    auto it = items(v);
    if (it.empty() || it.size() > 3) return false;
    std::vector<std::string> k;
    for (auto *c : it) { std::string s; if (!ident(c, &s)) return false; k.push_back(s); }
    if (k.size() == 1) {
        static const char *const single = "none contents block inline inline-block flex inline-flex grid inline-grid flow-root table inline-table "
            "table-row-group table-header-group table-footer-group table-row table-cell table-column-group table-column table-caption "
            "list-item ruby ruby-base ruby-text ruby-base-container ruby-text-container run-in math -webkit-box -webkit-inline-box flow";
        if (!kw_in(k[0], single)) return false;
        out = k[0] == "flow" ? "block" : k[0];
        return true;
    }
    std::string outer, inner, li;
    for (auto &s : k) {
        if (s == "block" || s == "inline" || s == "run-in") { if (!outer.empty()) return false; outer = s; }
        else if (s == "flow" || s == "flow-root" || s == "table" || s == "flex" || s == "grid" || s == "ruby") { if (!inner.empty()) return false; inner = s; }
        else if (s == "list-item") { if (!li.empty()) return false; li = s; }
        else return false;
    }
    if (!li.empty() && !inner.empty() && inner != "flow" && inner != "flow-root") return false;
    if (outer.empty()) outer = inner == "ruby" ? "inline" : "block";
    if (inner.empty()) inner = "flow";
    if (!li.empty()) { out = outer == "block" && inner == "flow" ? "list-item" : outer + " " + inner + " list-item"; if (out == "block flow list-item") out = "list-item"; return true; }
    if (inner == "flow") out = outer == "block" ? "block" : outer == "inline" ? "inline" : "run-in";
    else if (inner == "flow-root") out = outer == "block" ? "flow-root" : "inline-block";
    else if (inner == "ruby") out = outer == "inline" ? "ruby" : "block ruby";
    else out = outer == "block" ? inner : "inline-" + inner;
    return true;
}
static double font_kw_size(const std::string &k) {
    if (k == "xx-small") return 9; if (k == "x-small") return 10; if (k == "small") return 13; if (k == "medium") return 16;
    if (k == "large") return 18; if (k == "x-large") return 24; if (k == "xx-large") return 32; if (k == "xxx-large") return 48;
    return -1;
}
static int font_weight_rel(double parent, bool bolder) {
    if (bolder) return parent < 350 ? 400 : parent < 550 ? 700 : 900;
    return parent < 550 ? 100 : parent < 750 ? 400 : 700;
}
static int prop_by(const char *n) { return prop_id(n); }

bool compute_value(int id, const CVList &value, const ComputeContext &ctx, const CValue *self, CValue &out) {
    const PropInfo &p = kProps[id];
    out = CValue();
    auto it = items(value);
    if (it.empty()) return false;
    std::string kw;
    const bool single_ident = it.size() == 1 && ident(it[0], &kw);
    switch (p.kind) {
    case Kind::Keyword:
        if (!single_ident || !kw_in(kw, p.keywords)) return false;
        out.type = CValue::Keyword; out.kw = kw; return true;
    case Kind::KeywordList: {
        if (single_ident && kw == "none") { out.type = CValue::Keyword; out.kw = "none"; return true; }
        std::vector<std::string> seen;
        for (auto *c : it) { std::string s; if (!ident(c, &s) || !kw_in(s, p.keywords) || std::find(seen.begin(), seen.end(), s) != seen.end()) return false; seen.push_back(s); }
        // canonical order
        std::string o; for (const char *w : {"underline", "overline", "line-through", "blink", "spelling-error", "grammar-error"}) if (std::find(seen.begin(), seen.end(), w) != seen.end()) o += (o.empty() ? std::string() : std::string(" ")) + w;
        out.type = CValue::Keyword; out.kw = o; return true;
    }
    case Kind::Display: { std::string d; if (!parse_display(value, d)) return false; out.type = CValue::Keyword; out.kw = d; return true; }
    case Kind::LengthPct:
    case Kind::Length: {
        if (single_ident) { if (!kw_in(kw, p.keywords)) return false; out.type = CValue::Keyword; out.kw = kw; return true; }
        if (it.size() == 1 && it[0]->kind == ComponentValue::Func) {
            const std::string fn = lower(it[0]->token.value);
            if (fn == "fit-content" && kw_in("fit-content", p.keywords)) { out.type = CValue::Raw; out.raw = serialize_component_values(value); return true; }
        }
        LengthPct l;
        if (!one_length(value, ctx, p.kind == Kind::LengthPct, p.flags & NonNeg, l, ctx.quirks && quirky(p.name))) return false;
        out.type = CValue::Length; out.len = l; return true;
    }
    case Kind::Number: case Kind::Integer: {
        if (single_ident && kw_in(kw, p.keywords)) { out.type = CValue::Keyword; out.kw = kw; return true; }
        if (it.size() != 1) return false;
        NumericValue n;
        if (!parse_numeric(*it[0], n, (p.flags & PctNumber) ? PctAs::Number : PctAs::None)) return false;
        double x;
        if (n.type.is_number()) x = [&]{ double r; compute_number(n, ctx.units, r); return r; }();   // (with PctAs::Number, 50% -> 0.5)
        else if ((p.flags & PctNumber) && n.type.percent == 0 && it[0]->kind == ComponentValue::Preserved && it[0]->token.type == Token::Percentage) x = it[0]->token.num / 100;
        else if ((p.flags & PctNumber) && it[0]->kind == ComponentValue::Preserved && it[0]->token.type == Token::Percentage) x = it[0]->token.num / 100;
        else return false;
        if (p.kind == Kind::Integer) {
            if (!n.is_calc && !(it[0]->kind == ComponentValue::Preserved && it[0]->token.type == Token::Number && it[0]->token.integer)) return false;
            x = std::round(x);
        }
        if ((p.flags & NonNeg) && x < 0) { if (!n.is_calc) return false; x = 0; }
        if (p.flags & Clamp01) x = std::max(0.0, std::min(1.0, x));
        out.type = CValue::Number; out.num = x; return true;
    }
    case Kind::Color: {
        if (single_ident && kw_in(kw, p.keywords)) { out.type = CValue::Keyword; out.kw = kw; return true; }
        if (it.size() != 1) return false;
        Color c;
        if (!parse_color(*it[0], c, 5)) {
            // quirks mode: hex digits without '#'
            if (ctx.quirks && it[0]->kind == ComponentValue::Preserved && (it[0]->token.type == Token::Ident || it[0]->token.type == Token::Number || it[0]->token.type == Token::Dimension)) {
                std::string h = it[0]->token.type == Token::Ident ? it[0]->token.value : it[0]->token.repr + it[0]->token.unit;
                if ((h.size() == 3 || h.size() == 6) && h.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos && parse_color("#" + h, c, 5)) { out.type = CValue::ColorV; out.color = c; return true; }
            }
            return false;
        }
        // "color: currentcolor" is "inherit"
        if (c.space == Color::CurrentColor && !strcmp(p.name, "color")) {
            if (ctx.parent) { out = ctx.parent[id]; return true; }
            initial_value(id, ctx, out); return true;
        }
        out.type = CValue::ColorV; out.color = c; return true;
    }
    case Kind::FontSize: {
        ComputeContext pc = ctx;
        pc.units.font_size = ctx.parent_font_size;       // em / % / ex of the parent
        pc.units.ex = ctx.parent_font_size * 0.5; pc.units.ch = ctx.parent_font_size * 0.5;
        if (single_ident) {
            double s = font_kw_size(kw);
            if (kw == "larger") s = ctx.parent_font_size * 1.2;
            else if (kw == "smaller") s = ctx.parent_font_size / 1.2;
            else if (kw == "math") s = ctx.parent_font_size;
            if (s < 0) return false;
            out.type = CValue::Length; out.len.px = s; return true;
        }
        LengthPct l;
        if (!one_length(value, pc, true, true, l, ctx.quirks)) return false;
        out.type = CValue::Length; out.len.px = std::max(0.0, l.resolve(ctx.parent_font_size)); return true;
    }
    case Kind::LineHeight: {
        if (single_ident) { if (kw != "normal") return false; out.type = CValue::Keyword; out.kw = "normal"; return true; }
        if (it.size() != 1) return false;
        NumericValue n;
        if (!parse_numeric(*it[0], n, PctAs::Length)) return false;
        if (n.type.is_number()) { double x; compute_number(n, ctx.units, x); if (x < 0) { if (!n.is_calc) return false; x = 0; } out.type = CValue::Number; out.num = x; return true; }
        LengthPct l;
        if (!compute_length(n, ctx.units, l)) return false;
        if (!n.is_calc && n.node->op == CalcNode::Leaf && n.node->value < 0) return false;
        out.type = CValue::Length; out.len.px = std::max(0.0, l.resolve(ctx.units.font_size)); return true;
    }
    case Kind::FontWeight: {
        const double parent = ctx.parent ? ctx.parent[id].num : 400;
        if (single_ident) {
            double w = kw == "normal" ? 400 : kw == "bold" ? 700 : kw == "bolder" ? font_weight_rel(parent, true) : kw == "lighter" ? font_weight_rel(parent, false) : -1;
            if (w < 0) return false;
            out.type = CValue::Number; out.num = w; return true;
        }
        if (it.size() != 1) return false;
        NumericValue n; if (!parse_numeric(*it[0], n, PctAs::None) || !n.type.is_number()) return false;
        double w; compute_number(n, ctx.units, w);
        if (w < 1 || w > 1000) { if (!n.is_calc) return false; w = std::max(1.0, std::min(1000.0, w)); }
        out.type = CValue::Number; out.num = w; return true;
    }
    case Kind::BorderWidth: {
        double w;
        if (single_ident) { w = kw == "thin" ? 1 : kw == "medium" ? 3 : kw == "thick" ? 5 : -1; if (w < 0) return false; }
        else { LengthPct l; if (!one_length(value, ctx, false, true, l, ctx.quirks && quirky(p.name))) return false; w = l.px; }
        // used / computed snapping as browsers do: widths in (0, 1) become 1px, others floor to whole px
        if (w > 0 && w < 1) w = 1; else w = std::floor(w);
        // a border whose style is none / hidden has width 0 (the style is computed before the width)
        if (self) {
            const char *style = nullptr;
            const std::string n = p.name;
            if (n == "outline-width") style = "outline-style";
            else if (n == "column-rule-width") style = "column-rule-style";
            else if (n.rfind("border-", 0) == 0) { static std::string st; st = n.substr(0, n.size() - 5) + "style"; style = st.c_str(); }
            if (style) { const int sid = prop_by(style); if (sid >= 0 && self[sid].type == CValue::Keyword && (self[sid].kw == "none" || self[sid].kw == "hidden")) w = 0; }
        }
        out.type = CValue::Length; out.len.px = w; return true;
    }
    case Kind::Raw:
        out.type = CValue::Raw; out.raw = serialize_component_values(value);
        return !out.raw.empty();
    }
    return false;
}
void initial_value(int id, const ComputeContext &ctx, CValue &out) {
    const std::u32string s = decode_utf8(kProps[id].initial);
    Parser p(tokenize(s));
    ComputeContext c = ctx; c.parent = nullptr; c.quirks = false;
    if (!compute_value(id, p.parse_component_value_list(), c, nullptr, out)) { out = CValue(); out.type = CValue::Raw; out.raw = kProps[id].initial; }
}

std::string serialize_value(int id, const CValue &v, const CValue *all) {
    switch (v.type) {
    case CValue::Keyword:
        if (!strcmp(kProps[id].name, "word-spacing") && v.kw == "normal") return "0px";
        if (kProps[id].kind == Kind::Color && v.kw == "auto" && all) { /* outline-color: auto -> currentcolor */
            CValue c = all[prop_id("color")]; return serialize_value(prop_id("color"), c, all); }
        return v.kw;
    case CValue::Length: return serialize_length(v.len);
    case CValue::Number:
        if (!strcmp(kProps[id].name, "line-height") && all) return fmt_number(v.num * all[prop_id("font-size")].len.px) + "px";
        return fmt_number(v.num);
    case CValue::ColorV: {
        Color c = v.color;
        if (c.space == Color::CurrentColor && all) c = all[prop_id("color")].color;
        if (c.space == Color::System || c.space == Color::LightDark) {   // resolved: the sRGB color
            double rgba[4]; color_to_srgba(c, rgba);
            Color r; r.space = Color::Legacy; for (int i = 0; i < 3; ++i) r.c[i] = rgba[i] * 255; r.alpha = rgba[3]; c = r;
        }
        if (c.space == Color::Legacy) {
            for (int i = 0; i < 3; ++i) c.c[i] = std::round(c.c[i]);
            const double a8 = std::round(c.alpha * 255);
            const double two = std::round(a8 / 255 * 100) / 100;
            c.alpha = std::round(two * 255) == a8 ? two : std::round(a8 / 255 * 1000) / 1000;
        }
        return serialize_color(c, 4);
    }
    case CValue::Raw: return v.raw;
    default: return "";
    }
}

// ---------------------------------------------------------------- logical properties
static const char *const kLogical[][5] = {
    // logical, horizontal-tb ltr, horizontal-tb rtl, vertical (lr / rl) ltr, vertical rtl
    {"margin-block-start","margin-top","margin-top","margin-left","margin-left"}, {"margin-block-end","margin-bottom","margin-bottom","margin-right","margin-right"},
    {"margin-inline-start","margin-left","margin-right","margin-top","margin-bottom"}, {"margin-inline-end","margin-right","margin-left","margin-bottom","margin-top"},
    {"padding-block-start","padding-top","padding-top","padding-left","padding-left"}, {"padding-block-end","padding-bottom","padding-bottom","padding-right","padding-right"},
    {"padding-inline-start","padding-left","padding-right","padding-top","padding-bottom"}, {"padding-inline-end","padding-right","padding-left","padding-bottom","padding-top"},
    {"inset-block-start","top","top","left","left"}, {"inset-block-end","bottom","bottom","right","right"},
    {"inset-inline-start","left","right","top","bottom"}, {"inset-inline-end","right","left","bottom","top"},
    {"block-size","height","height","width","width"}, {"inline-size","width","width","height","height"},
    {"min-block-size","min-height","min-height","min-width","min-width"}, {"min-inline-size","min-width","min-width","min-height","min-height"},
    {"max-block-size","max-height","max-height","max-width","max-width"}, {"max-inline-size","max-width","max-width","max-height","max-height"},
    {"border-block-start-width","border-top-width","border-top-width","border-left-width","border-left-width"},
    {"border-block-end-width","border-bottom-width","border-bottom-width","border-right-width","border-right-width"},
    {"border-inline-start-width","border-left-width","border-right-width","border-top-width","border-bottom-width"},
    {"border-inline-end-width","border-right-width","border-left-width","border-bottom-width","border-top-width"},
    {"border-block-start-style","border-top-style","border-top-style","border-left-style","border-left-style"},
    {"border-block-end-style","border-bottom-style","border-bottom-style","border-right-style","border-right-style"},
    {"border-inline-start-style","border-left-style","border-right-style","border-top-style","border-bottom-style"},
    {"border-inline-end-style","border-right-style","border-left-style","border-bottom-style","border-top-style"},
    {"border-block-start-color","border-top-color","border-top-color","border-left-color","border-left-color"},
    {"border-block-end-color","border-bottom-color","border-bottom-color","border-right-color","border-right-color"},
    {"border-inline-start-color","border-left-color","border-right-color","border-top-color","border-bottom-color"},
    {"border-inline-end-color","border-right-color","border-left-color","border-bottom-color","border-top-color"},
};
bool is_logical(int id) { for (auto &r : kLogical) if (!strcmp(r[0], kProps[id].name)) return true; return false; }
int logical_to_physical(int id, bool vertical, bool rtl) {
    for (auto &r : kLogical) if (!strcmp(r[0], kProps[id].name)) return prop_id(r[1 + (vertical ? 2 : 0) + (rtl ? 1 : 0)]);
    return id;
}

// ---------------------------------------------------------------- shorthands
namespace {
CVList one(const ComponentValue *c) { return CVList{*c}; }
CVList text(const char *t) { const std::u32string s = decode_utf8(t); Parser p(tokenize(s)); return p.parse_component_value_list(); }
bool g_quirks_probe = false;   // set while a shorthand is re-validated with the quirks-mode rules
bool valid_for(const char *prop_name, const CVList &v) {
    const int id = prop_id(prop_name); if (id < 0) return false;
    ComputeContext c; c.quirks = g_quirks_probe; CValue o;
    return compute_value(id, v, c, nullptr, o);
}
void push(std::vector<LonghandDecl> &out, const char *name, const CVList &v, bool imp, int sh) {
    LonghandDecl d; d.id = prop_id(name); d.value = v; d.important = imp; d.shorthand = sh; out.push_back(d);
}
// 1 - 4 values onto top right bottom left
bool box(const CVList &v, const char *const names[4], bool imp, std::vector<LonghandDecl> &out) {
    auto it = items(v);
    if (it.empty() || it.size() > 4) return false;
    for (size_t i = 0; i < it.size(); ++i) if (!valid_for(names[i], one(it[i]))) return false;
    const ComponentValue *t = it[0], *r = it.size() > 1 ? it[1] : t, *b = it.size() > 2 ? it[2] : t, *l = it.size() > 3 ? it[3] : r;
    push(out, names[0], one(t), imp, 0); push(out, names[1], one(r), imp, 0); push(out, names[2], one(b), imp, 0); push(out, names[3], one(l), imp, 0);
    return true;
}
bool pair(const CVList &v, const char *a, const char *b, bool imp, std::vector<LonghandDecl> &out) {
    auto it = items(v);
    if (it.empty() || it.size() > 2) return false;
    if (!valid_for(a, one(it[0])) || !valid_for(b, one(it.back()))) return false;
    push(out, a, one(it[0]), imp, 0); push(out, b, one(it.back()), imp, 0);
    return true;
}
// [width || style || color] for a border side (or outline)
bool border_side(const CVList &v, const char *w, const char *s, const char *c, bool imp, std::vector<LonghandDecl> &out) {
    auto it = items(v);
    if (it.empty() || it.size() > 3) return false;
    const ComponentValue *W = nullptr, *S = nullptr, *C = nullptr;
    for (auto *x : it) {
        if (!S && valid_for(s, one(x))) S = x;
        else if (!W && valid_for(w, one(x))) W = x;
        else if (!C && valid_for(c, one(x))) C = x;
        else return false;
    }
    push(out, w, W ? one(W) : text("medium"), imp, 0); push(out, s, S ? one(S) : text("none"), imp, 0); push(out, c, C ? one(C) : text("currentcolor"), imp, 0);
    return true;
}
} // namespace

bool expand_declaration(const Declaration &d, std::vector<LonghandDecl> &out) {
    std::string name = lower(d.name);
    if (d.name.rfind("--", 0) == 0) { LonghandDecl l; l.custom = d.name; l.value = d.value; l.important = d.important; out.push_back(l); return true; }
    const bool imp = d.important;
    const CVList &v = d.value;
    // a value with var() / env() / attr(): kept whole, expanded after substitution
    std::function<bool(const CVList &)> has_var = [&](const CVList &l) {
        for (auto &c : l) { if (c.kind == ComponentValue::Func) { const std::string f = lower(c.token.value); if (f == "var" || f == "env" || f == "attr") return true; } if ((c.kind == ComponentValue::Func || c.kind == ComponentValue::Block) && has_var(c.values)) return true; }
        return false;
    };
    auto it = items(v);
    if (it.empty()) return false;
    const int id = prop_id(name);
    if (has_var(v)) {
        LonghandDecl l; l.id = id; l.custom = id < 0 ? name : std::string(); l.value = v; l.important = imp; l.pending_var = true;
        if (id < 0) { // a shorthand: remember its name to expand after substitution
            static const char *const sh[] = {"margin","padding","inset","border","border-width","border-style","border-color","border-top","border-right","border-bottom","border-left",
                "border-radius","outline","background","font","flex","flex-flow","gap","grid-gap","place-content","place-items","place-self","overflow","list-style","text-decoration",
                "white-space","grid-row","grid-column","grid-area","margin-block","margin-inline","padding-block","padding-inline","inset-block","inset-inline","overscroll-behavior",
                "border-block","border-inline","border-block-start","border-block-end","border-inline-start","border-inline-end","border-block-width","border-inline-width",
                "border-block-style","border-inline-style","border-block-color","border-inline-color","columns","column-rule","transition","animation","grid-template","grid",
                "background-position","contain-intrinsic-size","text-wrap","font-variant","font-synthesis","mask","border-image", nullptr};
            bool known = false; for (int i = 0; sh[i]; ++i) if (name == sh[i]) known = true;
            if (!known) return false;
            l.custom = "@sh:" + name;
        }
        out.push_back(l);
        return true;
    }
    // CSS-wide keywords on any property (shorthand: every longhand)
    std::string kw;
    if (it.size() == 1 && ident(it[0], &kw) && (kw == "initial" || kw == "inherit" || kw == "unset" || kw == "revert" || kw == "revert-layer")) {
        if (id >= 0) { push(out, kProps[id].name, v, imp, -1); return true; }
        std::vector<LonghandDecl> tmp;
        Declaration probe; probe.name = name;
        // find the longhands by expanding a representative value
        static const std::unordered_map<std::string, const char *> rep = {{"margin","0"},{"padding","0"},{"inset","0"},{"border","none"},{"border-width","0"},{"border-style","none"},
            {"border-color","red"},{"border-top","none"},{"border-right","none"},{"border-bottom","none"},{"border-left","none"},{"outline","none"},{"background","none"},
            {"font","12px a"},{"flex","1"},{"flex-flow","row"},{"gap","0"},{"overflow","auto"},{"list-style","none"},{"text-decoration","none"},{"white-space","normal"},
            {"place-items","normal"},{"place-content","normal"},{"place-self","auto"},{"grid-row","auto"},{"grid-column","auto"},{"grid-area","auto"},{"border-radius","0"},
            {"margin-block","0"},{"margin-inline","0"},{"padding-block","0"},{"padding-inline","0"},{"inset-block","0"},{"inset-inline","0"},{"columns","auto"},
            {"transition","none"},{"animation","none"},{"grid-template","none"},{"font-variant","normal"},{"text-wrap","wrap"},{"background-position","0 0"},
            {"border-block","none"},{"border-inline","none"},{"column-rule","none"},{"overscroll-behavior","auto"},{"font-synthesis","auto"}};
        if (name == "all") {   // every longhand but direction and unicode-bidi
            for (int i = 0; i < kPropCount; ++i) { const std::string n = kProps[i].name; if (n == "direction" || n == "unicode-bidi" || is_logical(i)) continue; LonghandDecl l; l.id = i; l.value = v; l.important = imp; out.push_back(l); }
            return true;
        }
        auto r = rep.find(name); if (r == rep.end()) return false;
        probe.value = text(r->second);
        if (!expand_declaration(probe, tmp)) return false;
        for (auto &t : tmp) { t.value = v; t.important = imp; out.push_back(t); }
        return true;
    }
    if (id >= 0) {
        // a longhand: validate now (an invalid declaration must not override an earlier valid one)
        ComputeContext c; CValue o;
        if (!compute_value(id, v, c, nullptr, o)) {
            // quirks-only values (unitless lengths, hashless colors) are checked again with the document's mode
            LonghandDecl l; l.id = id; l.value = v; l.important = imp; l.shorthand = -2; out.push_back(l);
            return true;
        }
        LonghandDecl l; l.id = id; l.value = v; l.important = imp; out.push_back(l);
        return true;
    }
    static const char *const kMargin[4] = {"margin-top","margin-right","margin-bottom","margin-left"};
    static const char *const kPadding[4] = {"padding-top","padding-right","padding-bottom","padding-left"};
    static const char *const kInset[4] = {"top","right","bottom","left"};
    static const char *const kBW[4] = {"border-top-width","border-right-width","border-bottom-width","border-left-width"};
    static const char *const kBS[4] = {"border-top-style","border-right-style","border-bottom-style","border-left-style"};
    static const char *const kBC[4] = {"border-top-color","border-right-color","border-bottom-color","border-left-color"};
    // shorthands whose parts are valid only with the quirks rules: their longhands are marked quirks-only
    auto quirks_retry = [&](auto &&fn) {
        if (fn()) return true;
        g_quirks_probe = true; const size_t before = out.size(); const bool ok = fn(); g_quirks_probe = false;
        if (ok) for (size_t k = before; k < out.size(); ++k) out[k].shorthand = -2;
        return ok;
    };
    if (name == "margin") return quirks_retry([&] { return box(v, kMargin, imp, out); });
    if (name == "padding") return quirks_retry([&] { return box(v, kPadding, imp, out); });
    if (name == "inset") return quirks_retry([&] { return box(v, kInset, imp, out); });
    if (name == "border-width") return quirks_retry([&] { return box(v, kBW, imp, out); });
    if (name == "border-color") return quirks_retry([&] { return box(v, kBC, imp, out); });
    if (name == "padding") return box(v, kPadding, imp, out);
    if (name == "inset") return box(v, kInset, imp, out);
    if (name == "border-width") return box(v, kBW, imp, out);
    if (name == "border-style") return box(v, kBS, imp, out);
    if (name == "border-color") return box(v, kBC, imp, out);
    if (name == "margin-block") return pair(v, "margin-block-start", "margin-block-end", imp, out);
    if (name == "margin-inline") return pair(v, "margin-inline-start", "margin-inline-end", imp, out);
    if (name == "padding-block") return pair(v, "padding-block-start", "padding-block-end", imp, out);
    if (name == "padding-inline") return pair(v, "padding-inline-start", "padding-inline-end", imp, out);
    if (name == "inset-block") return pair(v, "inset-block-start", "inset-block-end", imp, out);
    if (name == "inset-inline") return pair(v, "inset-inline-start", "inset-inline-end", imp, out);
    if (name == "border-block-width") return pair(v, "border-block-start-width", "border-block-end-width", imp, out);
    if (name == "border-inline-width") return pair(v, "border-inline-start-width", "border-inline-end-width", imp, out);
    if (name == "border-block-style") return pair(v, "border-block-start-style", "border-block-end-style", imp, out);
    if (name == "border-inline-style") return pair(v, "border-inline-start-style", "border-inline-end-style", imp, out);
    if (name == "border-block-color") return pair(v, "border-block-start-color", "border-block-end-color", imp, out);
    if (name == "border-inline-color") return pair(v, "border-inline-start-color", "border-inline-end-color", imp, out);
    if (name == "overflow") return pair(v, "overflow-x", "overflow-y", imp, out);
    if (name == "overscroll-behavior") return pair(v, "overscroll-behavior-x", "overscroll-behavior-y", imp, out);
    if (name == "gap" || name == "grid-gap") return pair(v, "row-gap", "column-gap", imp, out);
    if (name == "place-content") return pair(v, "align-content", "justify-content", imp, out);
    if (name == "place-items") return pair(v, "align-items", "justify-items", imp, out);
    if (name == "place-self") return pair(v, "align-self", "justify-self", imp, out);
    for (const char *side : {"top", "right", "bottom", "left"}) {
        if (name == std::string("border-") + side) {
            std::string w = name + "-width", s = name + "-style", c = name + "-color";
            return border_side(v, w.c_str(), s.c_str(), c.c_str(), imp, out);
        }
    }
    for (const char *side : {"block-start", "block-end", "inline-start", "inline-end"}) {
        if (name == std::string("border-") + side) {
            std::string w = name + "-width", s = name + "-style", c = name + "-color";
            return border_side(v, w.c_str(), s.c_str(), c.c_str(), imp, out);
        }
    }
    if (name == "border" || name == "border-block" || name == "border-inline") {
        std::vector<LonghandDecl> one_side;
        if (!border_side(v, "border-top-width", "border-top-style", "border-top-color", imp, one_side)) return false;
        const char *const sides[4] = {"top", "right", "bottom", "left"};
        const char *const bsides[2] = {"block-start", "block-end"}, *const isides[2] = {"inline-start", "inline-end"};
        auto emit = [&](const char *sd) {
            for (int k = 0; k < 3; ++k) { std::string n = std::string("border-") + sd + (k == 0 ? "-width" : k == 1 ? "-style" : "-color"); push(out, n.c_str(), one_side[static_cast<size_t>(k)].value, imp, 0); }
        };
        if (name == "border") { for (auto *sd : sides) emit(sd); for (const char *bi : {"border-image-source","border-image-slice","border-image-width","border-image-outset","border-image-repeat"}) push(out, bi, text(kProps[prop_id(bi)].initial), imp, 0); }
        else for (auto *sd : (name == "border-block" ? bsides : isides)) emit(sd);
        return true;
    }
    if (name == "outline") return border_side(v, "outline-width", "outline-style", "outline-color", imp, out);
    if (name == "column-rule") return border_side(v, "column-rule-width", "column-rule-style", "column-rule-color", imp, out);
    if (name == "border-radius") {
        // [1-4 lengths] [/ [1-4 lengths]]?
        std::vector<const ComponentValue *> h, vv; bool slash = false;
        for (auto *x : it) { if (x->kind == ComponentValue::Preserved && x->token.type == Token::Delim && x->token.delim == '/') { if (slash) return false; slash = true; continue; } (slash ? vv : h).push_back(x); }
        if (h.empty() || h.size() > 4 || (slash && (vv.empty() || vv.size() > 4))) return false;
        auto corner = [](const std::vector<const ComponentValue *> &l, int k) { const size_t n = l.size(); const int map4[4][4] = {{0,0,0,0},{0,1,0,1},{0,1,2,1},{0,1,2,3}}; return l[static_cast<size_t>(map4[n - 1][k])]; };
        const char *const corners[4] = {"border-top-left-radius","border-top-right-radius","border-bottom-right-radius","border-bottom-left-radius"};
        for (int k = 0; k < 4; ++k) {
            CVList val; val.push_back(*corner(h, k));
            if (slash) { const std::u32string sp = U" "; Parser q(tokenize(sp)); auto ws = q.parse_component_value_list(); val.insert(val.end(), ws.begin(), ws.end()); val.push_back(*corner(vv, k)); }
            push(out, corners[k], val, imp, 0);
        }
        return true;
    }
    if (name == "flex") {
        std::string k;
        if (it.size() == 1 && ident(it[0], &k)) {
            if (k == "none") { push(out, "flex-grow", text("0"), imp, 0); push(out, "flex-shrink", text("0"), imp, 0); push(out, "flex-basis", text("auto"), imp, 0); return true; }
            if (k == "auto") { push(out, "flex-grow", text("1"), imp, 0); push(out, "flex-shrink", text("1"), imp, 0); push(out, "flex-basis", text("auto"), imp, 0); return true; }
        }
        const ComponentValue *g = nullptr, *s = nullptr, *b = nullptr;
        for (size_t i = 0; i < it.size(); ++i) {
            const ComponentValue *x = it[i];
            const bool num = (x->kind == ComponentValue::Preserved && x->token.type == Token::Number) || (x->kind == ComponentValue::Func && valid_for("flex-grow", one(x)) && !valid_for("flex-basis", one(x)));
            if (num && !g && !(b && i > 0 && s)) { if (!valid_for("flex-grow", one(x))) return false; g = x; if (i + 1 < it.size() && it[i + 1]->kind == ComponentValue::Preserved && it[i + 1]->token.type == Token::Number) { s = it[++i]; if (!valid_for("flex-shrink", one(s))) return false; } continue; }
            if (!b && valid_for("flex-basis", one(x))) { b = x; continue; }
            return false;
        }
        push(out, "flex-grow", g ? one(g) : text("1"), imp, 0);
        push(out, "flex-shrink", s ? one(s) : text("1"), imp, 0);
        push(out, "flex-basis", b ? one(b) : text("0%"), imp, 0);
        return true;
    }
    if (name == "flex-flow") {
        const ComponentValue *dir = nullptr, *wrap = nullptr;
        if (it.size() > 2) return false;
        for (auto *x : it) { if (!dir && valid_for("flex-direction", one(x))) dir = x; else if (!wrap && valid_for("flex-wrap", one(x))) wrap = x; else return false; }
        push(out, "flex-direction", dir ? one(dir) : text("row"), imp, 0); push(out, "flex-wrap", wrap ? one(wrap) : text("nowrap"), imp, 0);
        return true;
    }
    if (name == "list-style") {
        const ComponentValue *pos = nullptr, *img = nullptr, *type = nullptr; int nones = 0;
        for (auto *x : it) {
            std::string k; if (ident(x, &k) && k == "none") { ++nones; continue; }
            if (!pos && valid_for("list-style-position", one(x))) pos = x;
            else if (!img && (x->kind == ComponentValue::Func || (x->kind == ComponentValue::Preserved && x->token.type == Token::Url))) img = x;
            else if (!type) type = x;
            else return false;
        }
        if (nones > 2 || (nones == 2 && (img || type))) return false;
        push(out, "list-style-position", pos ? one(pos) : text("outside"), imp, 0);
        push(out, "list-style-image", img ? one(img) : text("none"), imp, 0);
        push(out, "list-style-type", type ? one(type) : nones ? text("none") : text("disc"), imp, 0);
        return true;
    }
    if (name == "text-decoration") {
        CVList lines; const ComponentValue *st = nullptr, *col = nullptr, *th = nullptr;
        for (auto *x : it) {
            std::string k;
            if (ident(x, &k) && (k == "none" || k == "underline" || k == "overline" || k == "line-through" || k == "blink")) { if (!lines.empty()) { const std::u32string sp = U" "; Parser q(tokenize(sp)); auto ws = q.parse_component_value_list(); lines.insert(lines.end(), ws.begin(), ws.end()); } lines.push_back(*x); continue; }
            if (!st && valid_for("text-decoration-style", one(x))) { st = x; continue; }
            if (!col && valid_for("text-decoration-color", one(x))) { col = x; continue; }
            if (!th) { th = x; continue; }
            return false;
        }
        if (!lines.empty() && !valid_for("text-decoration-line", lines)) return false;
        push(out, "text-decoration-line", lines.empty() ? text("none") : lines, imp, 0);
        push(out, "text-decoration-style", st ? one(st) : text("solid"), imp, 0);
        push(out, "text-decoration-color", col ? one(col) : text("currentcolor"), imp, 0);
        push(out, "text-decoration-thickness", th ? one(th) : text("auto"), imp, 0);
        return true;
    }
    if (name == "white-space") {
        std::string k; if (it.size() != 1 || !ident(it[0], &k)) {
            // white-space: <collapse> || <wrap-mode>
            const ComponentValue *c = nullptr, *w = nullptr;
            for (auto *x : it) { if (!c && valid_for("white-space-collapse", one(x))) c = x; else if (!w && valid_for("text-wrap-mode", one(x))) w = x; else return false; }
            push(out, "white-space-collapse", c ? one(c) : text("collapse"), imp, 0); push(out, "text-wrap-mode", w ? one(w) : text("wrap"), imp, 0); return true;
        }
        const char *c = nullptr, *w = nullptr;
        if (k == "normal") { c = "collapse"; w = "wrap"; } else if (k == "pre") { c = "preserve"; w = "nowrap"; } else if (k == "nowrap") { c = "collapse"; w = "nowrap"; }
        else if (k == "pre-wrap") { c = "preserve"; w = "wrap"; } else if (k == "pre-line") { c = "preserve-breaks"; w = "wrap"; } else if (k == "break-spaces") { c = "break-spaces"; w = "wrap"; }
        else if (valid_for("white-space-collapse", one(it[0]))) { push(out, "white-space-collapse", one(it[0]), imp, 0); push(out, "text-wrap-mode", text("wrap"), imp, 0); return true; }
        else if (valid_for("text-wrap-mode", one(it[0]))) { push(out, "white-space-collapse", text("collapse"), imp, 0); push(out, "text-wrap-mode", one(it[0]), imp, 0); return true; }
        else return false;
        push(out, "white-space-collapse", text(c), imp, 0); push(out, "text-wrap-mode", text(w), imp, 0);
        return true;
    }
    if (name == "text-wrap") {
        const ComponentValue *m = nullptr, *s = nullptr;
        for (auto *x : it) { if (!m && valid_for("text-wrap-mode", one(x))) m = x; else if (!s && valid_for("text-wrap-style", one(x))) s = x; else return false; }
        push(out, "text-wrap-mode", m ? one(m) : text("wrap"), imp, 0); push(out, "text-wrap-style", s ? one(s) : text("auto"), imp, 0); return true;
    }
    if (name == "grid-row" || name == "grid-column") {
        CVList a, b; bool slash = false;
        for (auto &c : v) { if (c.kind == ComponentValue::Preserved && c.token.type == Token::Delim && c.token.delim == '/') { if (slash) return false; slash = true; continue; } (slash ? b : a).push_back(c); }
        if (items(a).empty() || (slash && items(b).empty())) return false;
        const std::string s1 = name + "-start", s2 = name + "-end";
        push(out, s1.c_str(), a, imp, 0);
        // a single custom ident repeats; otherwise auto
        auto ai = items(a);
        if (!slash) b = (ai.size() == 1 && ai[0]->kind == ComponentValue::Preserved && ai[0]->token.type == Token::Ident && lower(ai[0]->token.value) != "auto") ? a : text("auto");
        push(out, s2.c_str(), b, imp, 0);
        return true;
    }
    if (name == "grid-area") {
        std::vector<CVList> parts(1);
        for (auto &c : v) { if (c.kind == ComponentValue::Preserved && c.token.type == Token::Delim && c.token.delim == '/') parts.emplace_back(); else parts.back().push_back(c); }
        if (parts.size() > 4) return false;
        for (auto &pp : parts) if (items(pp).empty()) return false;
        auto rep = [&](size_t i, size_t from) { if (i < parts.size()) return parts[i]; auto f = items(parts[from]); return (f.size() == 1 && f[0]->kind == ComponentValue::Preserved && f[0]->token.type == Token::Ident && lower(f[0]->token.value) != "auto") ? parts[from] : text("auto"); };
        push(out, "grid-row-start", parts[0], imp, 0); push(out, "grid-column-start", rep(1, 0), imp, 0);
        push(out, "grid-row-end", rep(2, 0), imp, 0); push(out, "grid-column-end", rep(3, parts.size() > 1 ? 1 : 0), imp, 0);
        return true;
    }
    if (name == "background") {
        // the last layer may set the color; every longhand is reset
        const ComponentValue *color = nullptr; CVList image;
        for (auto *x : it) {
            if (!color && valid_for("background-color", one(x))) { color = x; continue; }
            if (x->kind == ComponentValue::Func || (x->kind == ComponentValue::Preserved && x->token.type == Token::Url)) image.push_back(*x);
        }
        push(out, "background-color", color ? one(color) : text("transparent"), imp, 0);
        push(out, "background-image", image.empty() ? text("none") : image, imp, 0);
        for (const char *bp : {"background-repeat","background-position-x","background-position-y","background-size","background-attachment","background-clip","background-origin"})
            push(out, bp, text(kProps[prop_id(bp)].initial), imp, 0);
        return true;
    }
    if (name == "font") {
        std::string k;
        if (it.size() == 1 && ident(it[0], &k) && (k == "caption" || k == "icon" || k == "menu" || k == "message-box" || k == "small-caption" || k == "status-bar")) {
            push(out, "font-style", text("normal"), imp, 0); push(out, "font-weight", text("400"), imp, 0); push(out, "font-size", text("13px"), imp, 0);
            push(out, "line-height", text("normal"), imp, 0); push(out, "font-family", text("system-ui"), imp, 0); return true;
        }
        // [style || variant || weight || stretch]? size [/ line-height]? family
        size_t i = 0; const ComponentValue *style = nullptr, *var = nullptr, *weight = nullptr, *stretch = nullptr; int normals = 0;
        for (; i < it.size(); ++i) {
            const ComponentValue *x = it[i]; std::string s; const bool id1 = ident(x, &s);
            if (id1 && s == "normal") { ++normals; continue; }
            if (!style && id1 && (s == "italic" || s == "oblique")) { style = x; continue; }
            if (!var && id1 && s == "small-caps") { var = x; continue; }
            if (!weight && ((id1 && (s == "bold" || s == "bolder" || s == "lighter")) || (x->kind == ComponentValue::Preserved && x->token.type == Token::Number && valid_for("font-weight", one(x))))) { weight = x; continue; }
            if (!stretch && id1 && (s == "condensed" || s == "expanded" || s == "semi-condensed" || s == "semi-expanded" || s == "extra-condensed" || s == "extra-expanded" || s == "ultra-condensed" || s == "ultra-expanded")) { stretch = x; continue; }
            break;
        }
        if (i >= it.size() || !valid_for("font-size", one(it[i]))) return false;
        const ComponentValue *size = it[i++]; const ComponentValue *lh = nullptr;
        if (i < it.size() && it[i]->kind == ComponentValue::Preserved && it[i]->token.type == Token::Delim && it[i]->token.delim == '/') {
            ++i; if (i >= it.size() || !valid_for("line-height", one(it[i]))) return false; lh = it[i++];
        }
        if (i >= it.size()) return false;
        // the family: the rest of the original value after the size / line-height
        CVList fam; size_t seen = 0;
        for (auto &c : v) { if (!is_ws(c)) ++seen; if (seen > i) fam.push_back(c); }
        if (items(fam).empty()) return false;
        push(out, "font-style", style ? one(style) : text("normal"), imp, 0);
        push(out, "font-variant-caps", var ? one(var) : text("normal"), imp, 0);
        push(out, "font-weight", weight ? one(weight) : text("normal"), imp, 0);
        push(out, "font-stretch", stretch ? one(stretch) : text("normal"), imp, 0);
        push(out, "font-size", one(size), imp, 0);
        push(out, "line-height", lh ? one(lh) : text("normal"), imp, 0);
        push(out, "font-family", fam, imp, 0);
        for (const char *fv : {"font-variant-ligatures","font-variant-numeric","font-variant-east-asian","font-variant-position","font-variant-alternates","font-kerning","font-feature-settings","font-variation-settings","font-optical-sizing","font-size-adjust"})
            push(out, fv, text(kProps[prop_id(fv)].initial), imp, 0);
        (void)normals;
        return true;
    }
    if (name == "font-variant") {
        std::string k;
        if (it.size() == 1 && ident(it[0], &k) && (k == "normal" || k == "none")) {
            for (const char *fv : {"font-variant-caps","font-variant-numeric","font-variant-east-asian","font-variant-position","font-variant-alternates"}) push(out, fv, text("normal"), imp, 0);
            push(out, "font-variant-ligatures", text(k.c_str()), imp, 0); return true;
        }
        const ComponentValue *caps = nullptr;
        for (auto *x : it) { if (!caps && valid_for("font-variant-caps", one(x))) caps = x; }
        push(out, "font-variant-caps", caps ? one(caps) : text("normal"), imp, 0);
        return true;
    }
    if (name == "columns") {
        const ComponentValue *w = nullptr, *c = nullptr;
        for (auto *x : it) { if (x->kind == ComponentValue::Preserved && x->token.type == Token::Number && !c) c = x; else if (!w) w = x; else return false; }
        push(out, "column-width", w ? one(w) : text("auto"), imp, 0); push(out, "column-count", c ? one(c) : text("auto"), imp, 0); return true;
    }
    if (name == "background-position") {
        // x [y] (keywords swap to the right axis)
        std::vector<const ComponentValue *> l = it;
        if (l.empty() || l.size() > 4) return false;
        CVList x = one(l[0]), y = l.size() > 1 ? one(l[1]) : text("center");
        std::string a, b;
        if (ident(l[0], &a) && (a == "top" || a == "bottom")) { std::swap(x, y); if (l.size() == 1) x = text("center"); }
        else if (l.size() > 1 && ident(l[1], &b) && (b == "left" || b == "right")) std::swap(x, y);
        push(out, "background-position-x", x, imp, 0); push(out, "background-position-y", y, imp, 0); return true;
    }
    if (name == "transition" || name == "animation" || name == "grid-template" || name == "grid" || name == "mask" || name == "border-image" || name == "contain-intrinsic-size" || name == "font-synthesis") {
        // kept as text on a representative longhand until those modules interpret them
        const char *target = name == "transition" ? "transition-property" : name == "animation" ? "animation-name" : name == "mask" ? "mask-image" :
                             name == "border-image" ? "border-image-source" : name == "contain-intrinsic-size" ? "contain-intrinsic-width" :
                             name == "font-synthesis" ? "font-synthesis-weight" : "grid-template-rows";
        if (name == "font-synthesis") { push(out, "font-synthesis-weight", text("auto"), imp, 0); push(out, "font-synthesis-style", text("auto"), imp, 0); return true; }
        if (name == "grid-template" || name == "grid") {
            CVList rows, cols; bool slash = false;
            for (auto &c : v) { if (c.kind == ComponentValue::Preserved && c.token.type == Token::Delim && c.token.delim == '/') { slash = true; continue; } (slash ? cols : rows).push_back(c); }
            push(out, "grid-template-rows", rows, imp, 0); push(out, "grid-template-columns", slash ? cols : text("none"), imp, 0); push(out, "grid-template-areas", text("none"), imp, 0);
            return true;
        }
        push(out, target, v, imp, 0);
        return true;
    }
    return false;   // an unknown property
}

}} // namespace ppe::css
