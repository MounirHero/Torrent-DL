// ppengine - CSS Syntax Module Level 3: the tokenizer (section 4) and the parser (section 5), current editor's draft
// (nesting-aware "consume a block's contents"). Text is decoded to code points first, as the spec works on them.
#pragma once
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

namespace ppe { namespace css {

struct Token {
    enum Type { Ident, Function, AtKeyword, Hash, String, BadString, Url, BadUrl, Delim, Number, Percentage, Dimension,
                UnicodeRange, Whitespace, CDO, CDC, Colon, Semicolon, Comma, LBracket, RBracket, LParen, RParen, LBrace,
                RBrace, EndOfFile } type = EndOfFile;
    std::string value;        // ident / function / at-keyword / hash / string / url name or value (UTF-8)
    std::string repr;         // number / percentage / dimension: the source text of the number
    double num = 0;
    bool integer = false;     // number type "integer"
    bool hash_id = false;     // hash type "id"
    std::string unit;         // dimension
    uint32_t delim = 0;       // delim code point
    uint32_t ur_start = 0, ur_end = 0;
    uint8_t eof_error = 0;    // a parse error at EOF: 1 eof-in-string, 2 eof-in-url
    size_t start = 0, end = 0;   // source offsets (code points)
};

std::vector<Token> tokenize(const std::u32string &in, bool unicode_ranges_allowed = false);
std::u32string decode_utf8(const std::string &s);   // with the CSS preprocessing (CR / FF -> LF, NULL -> U+FFFD)
std::string encode_utf8(const std::u32string &s);

// component values
struct ComponentValue;
using CVList = std::vector<ComponentValue>;
struct ComponentValue {
    enum Kind { Preserved, Block, Func } kind = Preserved;
    Token token;              // Preserved: the token; Block: the opening token; Func: the function token (name in value)
    CVList values;            // Block / Func contents
};

struct Declaration { std::string name; CVList value; bool important = false; std::string original_text; };
struct Rule;
// a block's contents: rules and runs of declarations, in order
struct BlockItem { std::vector<Declaration> decls; std::shared_ptr<Rule> rule; };
struct Rule {
    bool at = false;          // at-rule or qualified rule
    std::string name;         // at-rule name
    CVList prelude;
    bool has_block = false;
    std::vector<Declaration> declarations;       // qualified rule: its leading declarations
    std::vector<BlockItem> children;             // child rules (and nested declarations), or an at-rule's block contents
    CVList raw_block;                            // the block as component values (for at-rules whose grammar is not rules/decls)
};

// the parser entry points (section 5.4). "errors" counts the invalid / dropped constructs (for tests and diagnostics).
struct Parser {
    explicit Parser(std::vector<Token> toks, const std::u32string *src = nullptr) : t_(std::move(toks)), src_(src) {}
    std::vector<std::shared_ptr<Rule>> parse_stylesheet();          // also "parse a stylesheet's contents"
    std::shared_ptr<Rule> parse_rule(bool &syntax_error, bool *extra_input = nullptr);
    std::vector<std::shared_ptr<Rule>> parse_rule_list();          // a list of rules: CDO / CDC are not special
    bool parse_declaration(Declaration &out);                      // false: nothing / invalid
    std::vector<BlockItem> parse_block_contents();
    bool parse_component_value(ComponentValue &out, int &error);   // error 1 empty, 2 extra-input
    CVList parse_component_value_list();
    std::vector<CVList> parse_comma_separated_component_values();
    std::vector<Declaration> parse_declaration_list(std::vector<std::shared_ptr<Rule>> *at_rules_seen = nullptr);
    bool keep_raw = false;
    void discard_for_test() { discard_ws(); }
    bool at_eof_for_test() const { return next().type == Token::EndOfFile; }    // keep every block as component values too (tests / at-rules with their own grammar)
    int dropped = 0;          // rules / declarations dropped as invalid
    std::vector<int> drop_marks;   // the order in which items and drops happened (for tests): 0 item, 1 drop
private:
    std::vector<Token> t_;
    const std::u32string *src_;
    size_t i_ = 0;
    std::vector<size_t> marks_;
    int depth_ = 0;           // nesting of blocks: drops are recorded for the top level only
    void note(int m) { if (depth_ == 0) drop_marks.push_back(m); }
    const Token &next() const { return i_ < t_.size() ? t_[i_] : t_.back(); }
    Token consume() { Token k = next(); if (i_ < t_.size() && next().type != Token::EndOfFile) ++i_; return k; }
    void discard() { if (i_ < t_.size() && next().type != Token::EndOfFile) ++i_; }
    void discard_ws() { while (next().type == Token::Whitespace) discard(); }
    void mark() { marks_.push_back(i_); }
    void restore_mark() { i_ = marks_.back(); marks_.pop_back(); }
    void discard_mark() { marks_.pop_back(); }
    std::vector<std::shared_ptr<Rule>> consume_stylesheet_contents(bool top_level = true);
    std::shared_ptr<Rule> consume_at_rule(bool nested);
    // returns nullptr for "nothing"; sets invalid when an "invalid rule error" is returned
    std::shared_ptr<Rule> consume_qualified_rule(int stop_type, bool nested, bool &invalid_error);
    std::vector<BlockItem> consume_block();
    std::vector<BlockItem> consume_block_contents();
    bool consume_declaration(bool nested, Declaration &out);
    void consume_bad_declaration_remnants(bool nested);
    CVList consume_component_values(int stop_type, bool nested);
    ComponentValue consume_component_value();
    ComponentValue consume_simple_block();
    ComponentValue consume_function();
};

}} // namespace ppe::css
