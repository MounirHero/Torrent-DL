// ppengine - the CSS property database: every longhand with its inheritance, initial value and value grammar; the
// shorthands and their expansion; logical -> physical mapping; computed values and their serialization.
#pragma once
#include "css_syntax.hpp"
#include "css_values.hpp"
#include "css_color.hpp"

namespace ppe { namespace css {

enum class Kind : uint8_t { Keyword, KeywordList, LengthPct, Length, Number, Integer, Color, FontSize, LineHeight, FontWeight,
                            BorderWidth, Display, Raw };
struct PropInfo {
    const char *name;
    bool inherited;
    const char *initial;
    Kind kind;
    const char *keywords;     // space-separated idents allowed (besides the kind's own values)
    uint8_t flags;            // bit 0 non-negative, bit 1 clamp 0..1, bit 2 % allowed as number
};
enum : uint8_t { NonNeg = 1, Clamp01 = 2, PctNumber = 4 };
int prop_count();
const PropInfo &prop(int id);
int prop_id(const std::string &name);          // -1: unknown (custom properties are handled apart)

// a computed value
struct CValue {
    enum Type : uint8_t { Unset, Keyword, Length, Number, ColorV, Raw } type = Unset;
    std::string kw;           // Keyword (also Display's normalized value)
    LengthPct len;
    double num = 0;
    Color color;
    std::string raw;          // Raw: the value's text with var() substituted
};

// a declaration after shorthand expansion: a longhand id (or a custom property) and its value
struct LonghandDecl { int id = -1; std::string custom; CVList value; bool important = false; bool pending_var = false; int shorthand = -1; };
// expand one declaration (shorthands into longhands; logical stays logical: see logical_to_physical). false: invalid.
bool expand_declaration(const Declaration &d, std::vector<LonghandDecl> &out);
// a logical longhand's physical counterpart for a writing mode / direction (returns id itself when not logical)
int logical_to_physical(int id, bool vertical, bool rtl);
bool is_logical(int id);

// the context computing a value needs
struct ComputeContext {
    UnitContext units;
    const CValue *parent = nullptr;     // the parent's computed values (nullptr for the root)
    double parent_font_size = 16;
    bool quirks = false;
};
// parse + compute one longhand value (var() already substituted). false: invalid for that property.
bool compute_value(int id, const CVList &value, const ComputeContext &ctx, const CValue *self_so_far, CValue &out);
// the initial value, computed
void initial_value(int id, const ComputeContext &ctx, CValue &out);
// getComputedStyle-style serialization (resolved value for an element without layout boxes)
std::string serialize_value(int id, const CValue &v, const CValue *all = nullptr);
std::string serialize_component_values(const CVList &l);   // source-like text of component values

}} // namespace ppe::css
