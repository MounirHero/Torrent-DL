// ppengine - CSS Syntax Module Level 3 (editor's draft): tokenizer (4.3) and parser (5.4 - 5.5).
#include "css_syntax.hpp"
#include <cmath>
#include <cstdlib>

namespace ppe { namespace css {

std::u32string decode_utf8(const std::string &s) {
    std::u32string o; o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 31) << 6) | (s[i+1] & 63); n = 2; }
        else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 15) << 12) | ((s[i+1] & 63) << 6) | (s[i+2] & 63); n = 3; }
        else if ((c >> 3) == 30 && i + 3 < s.size()) { cp = ((c & 7) << 18) | ((s[i+1] & 63) << 12) | ((s[i+2] & 63) << 6) | (s[i+3] & 63); n = 4; }
        else { cp = 0xFFFD; n = 1; }
        i += n;
        // preprocessing (3.3): CR LF / CR / FF -> LF, NULL and surrogates -> U+FFFD
        if (cp == '\r') { if (i < s.size() && s[i] == '\n') ++i; cp = '\n'; }
        else if (cp == '\f') cp = '\n';
        else if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
        o += static_cast<char32_t>(cp);
    }
    return o;
}
std::string encode_utf8(const std::u32string &s) {
    std::string o;
    for (char32_t c32 : s) {
        uint32_t c = static_cast<uint32_t>(c32);
        if (c < 0x80) o += static_cast<char>(c);
        else if (c < 0x800) { o += static_cast<char>(0xC0 | (c >> 6)); o += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += static_cast<char>(0xE0 | (c >> 12)); o += static_cast<char>(0x80 | ((c >> 6) & 63)); o += static_cast<char>(0x80 | (c & 63)); }
        else { o += static_cast<char>(0xF0 | (c >> 18)); o += static_cast<char>(0x80 | ((c >> 12) & 63)); o += static_cast<char>(0x80 | ((c >> 6) & 63)); o += static_cast<char>(0x80 | (c & 63)); }
    }
    return o;
}

namespace {
const uint32_t kEOF = 0xFFFFFFFFu;
inline bool is_digit(uint32_t c) { return c >= '0' && c <= '9'; }
inline bool is_hex(uint32_t c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
inline bool is_letter(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool is_ident_start(uint32_t c) { return c != kEOF && (is_letter(c) || c >= 0x80 || c == '_'); }
inline bool is_ident_cp(uint32_t c) { return is_ident_start(c) || is_digit(c) || c == '-'; }
inline bool is_ws(uint32_t c) { return c == '\n' || c == '\t' || c == ' '; }
inline bool is_nonprintable(uint32_t c) { return c <= 8 || c == 0xB || (c >= 0xE && c <= 0x1F) || c == 0x7F; }
inline int hexval(uint32_t c) { return is_digit(c) ? int(c - '0') : (c >= 'a' ? int(c - 'a' + 10) : int(c - 'A' + 10)); }

struct Tok {
    const std::u32string &s; size_t p = 0; bool ur;
    Tok(const std::u32string &in, bool u) : s(in), ur(u) {}
    uint32_t at(size_t k) const { return p + k < s.size() ? static_cast<uint32_t>(s[p + k]) : kEOF; }
    uint32_t next() const { return at(0); }
    uint32_t consume() { const uint32_t c = at(0); ++p; return c; }   // EOF also advances (reconsume is exact)
    void reconsume() { --p; }
    static bool valid_escape(uint32_t a, uint32_t b) { return a == '\\' && b != '\n'; }
    static bool starts_ident(uint32_t a, uint32_t b, uint32_t c) {
        if (a == '-') return is_ident_start(b) || b == '-' || valid_escape(b, c);
        if (is_ident_start(a)) return true;
        if (a == '\\') return valid_escape(a, b);
        return false;
    }
    static bool starts_number(uint32_t a, uint32_t b, uint32_t c) {
        if (a == '+' || a == '-') return is_digit(b) || (b == '.' && is_digit(c));
        if (a == '.') return is_digit(b);
        return is_digit(a);
    }
    void consume_comments() {
        while (at(0) == '/' && at(1) == '*') {
            p += 2;
            while (p < s.size() && !(at(0) == '*' && at(1) == '/')) ++p;
            if (p < s.size()) p += 2;
        }
    }
    uint32_t consume_escaped() {   // after the backslash
        uint32_t c = consume();
        if (c == kEOF) return 0xFFFD;
        if (is_hex(c)) {
            uint32_t v = static_cast<uint32_t>(hexval(c));
            for (int k = 0; k < 5 && is_hex(next()); ++k) v = v * 16 + static_cast<uint32_t>(hexval(consume()));
            if (is_ws(next())) consume();
            if (v == 0 || (v >= 0xD800 && v <= 0xDFFF) || v > 0x10FFFF) return 0xFFFD;
            return v;
        }
        return c;
    }
    std::u32string consume_ident_seq() {
        std::u32string r;
        for (;;) {
            const uint32_t c = consume();
            if (is_ident_cp(c)) r += static_cast<char32_t>(c);
            else if (valid_escape(c, next())) r += static_cast<char32_t>(consume_escaped());
            else { reconsume(); return r; }
        }
    }
    void consume_number(Token &t) {
        const size_t st = p;
        t.integer = true;
        if (next() == '+' || next() == '-') consume();
        while (is_digit(next())) consume();
        if (next() == '.' && is_digit(at(1))) { consume(); consume(); t.integer = false; while (is_digit(next())) consume(); }
        if ((next() == 'e' || next() == 'E') && (is_digit(at(1)) || ((at(1) == '+' || at(1) == '-') && is_digit(at(2))))) {
            consume(); if (next() == '+' || next() == '-') consume();
            t.integer = false;
            while (is_digit(next())) consume();
        }
        t.repr = encode_utf8(s.substr(st, p - st));
        t.num = std::strtod(t.repr.c_str(), nullptr);
    }
    void consume_numeric(Token &t) {
        consume_number(t);
        if (starts_ident(at(0), at(1), at(2))) { t.type = Token::Dimension; t.unit = encode_utf8(consume_ident_seq()); }
        else if (next() == '%') { consume(); t.type = Token::Percentage; }
        else t.type = Token::Number;
    }
    void consume_bad_url_remnants() {
        for (;;) {
            const uint32_t c = consume();
            if (c == ')' || c == kEOF) return;
            if (valid_escape(c, next())) consume_escaped();
        }
    }
    void consume_url(Token &t) {
        std::u32string v;
        while (is_ws(next())) consume();
        for (;;) {
            const uint32_t c = consume();
            if (c == ')') { t.type = Token::Url; t.value = encode_utf8(v); return; }
            if (c == kEOF) { t.type = Token::Url; t.value = encode_utf8(v); t.eof_error = 2; return; }
            if (is_ws(c)) {
                while (is_ws(next())) consume();
                if (next() == ')' || next() == kEOF) { if (next() == kEOF) t.eof_error = 2; consume(); t.type = Token::Url; t.value = encode_utf8(v); return; }
                consume_bad_url_remnants(); t.type = Token::BadUrl; return;
            }
            if (c == '"' || c == '\'' || c == '(' || is_nonprintable(c)) { consume_bad_url_remnants(); t.type = Token::BadUrl; return; }
            if (c == '\\') {
                if (valid_escape(c, next())) { v += static_cast<char32_t>(consume_escaped()); continue; }
                consume_bad_url_remnants(); t.type = Token::BadUrl; return;
            }
            v += static_cast<char32_t>(c);
        }
    }
    void consume_ident_like(Token &t) {
        const std::u32string str = consume_ident_seq();
        auto lower = [](std::u32string x) { for (auto &c : x) if (c >= 'A' && c <= 'Z') c += 32; return x; };
        if (lower(str) == U"url" && next() == '(') {
            consume();
            while (is_ws(next()) && is_ws(at(1))) consume();
            const uint32_t a = next(), b = at(1);
            if (a == '"' || a == '\'' || (is_ws(a) && (b == '"' || b == '\''))) { t.type = Token::Function; t.value = encode_utf8(str); return; }
            consume_url(t);
            return;
        }
        if (next() == '(') { consume(); t.type = Token::Function; t.value = encode_utf8(str); return; }
        t.type = Token::Ident; t.value = encode_utf8(str);
    }
    void consume_string(Token &t, uint32_t ending) {
        std::u32string v;
        for (;;) {
            const uint32_t c = consume();
            if (c == ending || c == kEOF) { t.type = Token::String; t.value = encode_utf8(v); if (c == kEOF) t.eof_error = 1; return; }
            if (c == '\n') { reconsume(); t.type = Token::BadString; return; }
            if (c == '\\') {
                if (next() == kEOF) continue;
                if (next() == '\n') { consume(); continue; }
                v += static_cast<char32_t>(consume_escaped());
                continue;
            }
            v += static_cast<char32_t>(c);
        }
    }
    void consume_unicode_range(Token &t) {
        consume(); consume();   // u +
        std::u32string first;
        while (first.size() < 6 && is_hex(next())) first += static_cast<char32_t>(consume());
        while (first.size() < 6 && next() == '?') first += static_cast<char32_t>(consume());
        auto hv = [](const std::u32string &x, char q) { uint32_t v = 0; for (char32_t c : x) v = v * 16 + static_cast<uint32_t>(c == '?' ? hexval(static_cast<uint32_t>(q)) : hexval(static_cast<uint32_t>(c))); return v; };
        t.type = Token::UnicodeRange;
        if (first.find(U'?') != std::u32string::npos) { t.ur_start = hv(first, '0'); t.ur_end = hv(first, 'F'); return; }
        t.ur_start = hv(first, '0');
        if (next() == '-' && is_hex(at(1))) {
            consume();
            std::u32string second;
            while (second.size() < 6 && is_hex(next())) second += static_cast<char32_t>(consume());
            t.ur_end = hv(second, '0');
        } else t.ur_end = t.ur_start;
    }
    Token token() {
        consume_comments();
        Token t; t.start = p;
        const uint32_t c = consume();
        auto delim = [&](uint32_t d) { t.type = Token::Delim; t.delim = d; };
        if (c == kEOF) { t.type = Token::EndOfFile; }
        else if (is_ws(c)) { while (is_ws(next())) consume(); t.type = Token::Whitespace; }
        else if (c == '"' || c == '\'') consume_string(t, c);
        else if (c == '#') {
            if (is_ident_cp(next()) || valid_escape(at(0), at(1))) {
                t.type = Token::Hash;
                t.hash_id = starts_ident(at(0), at(1), at(2));
                t.value = encode_utf8(consume_ident_seq());
            } else delim(c);
        }
        else if (c == '(') t.type = Token::LParen;
        else if (c == ')') t.type = Token::RParen;
        else if (c == '+') { if (starts_number(c, at(0), at(1))) { reconsume(); consume_numeric(t); } else delim(c); }
        else if (c == ',') t.type = Token::Comma;
        else if (c == '-') {
            if (starts_number(c, at(0), at(1))) { reconsume(); consume_numeric(t); }
            else if (at(0) == '-' && at(1) == '>') { consume(); consume(); t.type = Token::CDC; }
            else if (starts_ident(c, at(0), at(1))) { reconsume(); consume_ident_like(t); }
            else delim(c);
        }
        else if (c == '.') { if (starts_number(c, at(0), at(1))) { reconsume(); consume_numeric(t); } else delim(c); }
        else if (c == ':') t.type = Token::Colon;
        else if (c == ';') t.type = Token::Semicolon;
        else if (c == '<') { if (at(0) == '!' && at(1) == '-' && at(2) == '-') { p += 3; t.type = Token::CDO; } else delim(c); }
        else if (c == '@') { if (starts_ident(at(0), at(1), at(2))) { t.type = Token::AtKeyword; t.value = encode_utf8(consume_ident_seq()); } else delim(c); }
        else if (c == '[') t.type = Token::LBracket;
        else if (c == '\\') { if (valid_escape(c, next())) { reconsume(); consume_ident_like(t); } else delim(c); }
        else if (c == ']') t.type = Token::RBracket;
        else if (c == '{') t.type = Token::LBrace;
        else if (c == '}') t.type = Token::RBrace;
        else if (is_digit(c)) { reconsume(); consume_numeric(t); }
        else if (ur && (c == 'u' || c == 'U') && at(0) == '+' && (at(1) == '?' || is_hex(at(1)))) { reconsume(); consume_unicode_range(t); }
        else if (is_ident_start(c)) { reconsume(); consume_ident_like(t); }
        else delim(c);
        t.end = p > s.size() ? s.size() : p;
        return t;
    }
};
} // namespace

std::vector<Token> tokenize(const std::u32string &in, bool unicode_ranges_allowed) {
    Tok tk(in, unicode_ranges_allowed);
    std::vector<Token> out;
    for (;;) { Token t = tk.token(); const bool eof = t.type == Token::EndOfFile; out.push_back(std::move(t)); if (eof) break; }
    return out;
}

// ---------------------------------------------------------------- the parser (5.5)
static bool ieq_ascii(const std::string &a, const char *b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i) { char x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return false; }
    return i == a.size() && !b[i];
}

std::vector<std::shared_ptr<Rule>> Parser::consume_stylesheet_contents(bool top_level) {
    std::vector<std::shared_ptr<Rule>> rules;
    for (;;) {
        const Token &k = next();
        if (k.type == Token::Whitespace) { discard(); continue; }
        if (k.type == Token::EndOfFile) return rules;
        if (top_level && (k.type == Token::CDO || k.type == Token::CDC)) { discard(); continue; }
        if (k.type == Token::AtKeyword) { auto r = consume_at_rule(false); if (r) { rules.push_back(r); note(0); } continue; }
        bool invalid = false;
        auto r = consume_qualified_rule(-1, false, invalid);
        if (r) { rules.push_back(r); note(0); } else { ++dropped; note(1); }
    }
}
std::shared_ptr<Rule> Parser::consume_at_rule(bool nested) {
    auto rule = std::make_shared<Rule>();
    rule->at = true;
    rule->name = consume().value;
    for (;;) {
        const Token &k = next();
        if (k.type == Token::Semicolon || k.type == Token::EndOfFile) { discard(); return rule; }
        if (k.type == Token::RBrace) {
            if (nested) return rule;
            rule->prelude.push_back(ComponentValue{ComponentValue::Preserved, consume(), {}});
            continue;
        }
        if (k.type == Token::LBrace) {
            // keep the raw block too: an at-rule's grammar decides whether it holds rules, declarations or neither
            const size_t save = i_;
            ComponentValue raw = consume_simple_block();
            rule->raw_block = std::move(raw.values);
            i_ = save;
            rule->children = consume_block();
            rule->has_block = true;
            return rule;
        }
        rule->prelude.push_back(consume_component_value());
    }
}
std::shared_ptr<Rule> Parser::consume_qualified_rule(int stop_type, bool nested, bool &invalid_error) {
    invalid_error = false;
    auto rule = std::make_shared<Rule>();
    for (;;) {
        const Token &k = next();
        if (k.type == Token::EndOfFile || static_cast<int>(k.type) == stop_type) return nullptr;
        if (k.type == Token::RBrace) {
            if (nested) return nullptr;
            rule->prelude.push_back(ComponentValue{ComponentValue::Preserved, consume(), {}});
            continue;
        }
        if (k.type == Token::LBrace) {
            // "--foo:" followed by a block is a custom property, never a rule
            int seen = 0; const ComponentValue *a = nullptr, *b = nullptr;
            for (const auto &cv : rule->prelude) {
                if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace) continue;
                if (seen == 0) a = &cv; else if (seen == 1) b = &cv;
                if (++seen == 2) break;
            }
            if (a && b && a->kind == ComponentValue::Preserved && a->token.type == Token::Ident && a->token.value.rfind("--", 0) == 0 &&
                b->kind == ComponentValue::Preserved && b->token.type == Token::Colon) {
                if (nested) { consume_bad_declaration_remnants(true); return nullptr; }
                consume_block();
                return nullptr;
            }
            if (keep_raw) { const size_t save = i_; ComponentValue raw = consume_simple_block(); rule->raw_block = std::move(raw.values); i_ = save; }
            std::vector<BlockItem> child = consume_block();
            rule->has_block = true;
            if (!child.empty() && child.front().rule == nullptr) { rule->declarations = std::move(child.front().decls); child.erase(child.begin()); }
            rule->children = std::move(child);
            return rule;
        }
        rule->prelude.push_back(consume_component_value());
    }
}
std::vector<BlockItem> Parser::consume_block() {
    discard();   // {
    ++depth_;
    std::vector<BlockItem> r = consume_block_contents();
    --depth_;
    discard();   // }
    return r;
}
std::vector<BlockItem> Parser::consume_block_contents() {
    std::vector<BlockItem> rules;
    std::vector<Declaration> decls;
    auto flush = [&]() { if (!decls.empty()) { BlockItem bi; bi.decls = std::move(decls); rules.push_back(std::move(bi)); decls.clear(); } };
    for (;;) {
        const Token &k = next();
        if (k.type == Token::Whitespace || k.type == Token::Semicolon) { discard(); continue; }
        if (k.type == Token::EndOfFile || k.type == Token::RBrace) {
            flush();   // (the draft's text returns without the pending declarations; every engine keeps them, as intended)
            return rules;
        }
        if (k.type == Token::AtKeyword) {
            flush();
            auto r = consume_at_rule(true);
            if (r) { BlockItem bi; bi.rule = r; rules.push_back(std::move(bi)); note(0); }
            continue;
        }
        mark();
        Declaration d;
        if (consume_declaration(true, d)) { decls.push_back(std::move(d)); discard_mark(); note(0); continue; }
        restore_mark();
        bool invalid = false;
        auto r = consume_qualified_rule(static_cast<int>(Token::Semicolon), true, invalid);
        if (!r) { ++dropped; note(1); continue; }
        flush();
        BlockItem bi; bi.rule = r; rules.push_back(std::move(bi)); note(0);
    }
}
void Parser::consume_bad_declaration_remnants(bool nested) {
    for (;;) {
        const Token &k = next();
        if (k.type == Token::EndOfFile || k.type == Token::Semicolon) { discard(); return; }
        if (k.type == Token::RBrace) { if (nested) return; discard(); continue; }
        consume_component_value();
    }
}
bool Parser::consume_declaration(bool nested, Declaration &d) {
    d = Declaration();
    if (next().type != Token::Ident) { consume_bad_declaration_remnants(nested); return false; }
    d.name = consume().value;
    discard_ws();
    if (next().type != Token::Colon) { consume_bad_declaration_remnants(nested); return false; }
    discard();
    discard_ws();
    const size_t v0 = i_;
    d.value = consume_component_values(static_cast<int>(Token::Semicolon), nested);
    const size_t v1 = i_;
    // !important
    {
        int last = -1, prev = -1;
        for (int k = static_cast<int>(d.value.size()) - 1; k >= 0; --k) {
            const auto &cv = d.value[static_cast<size_t>(k)];
            if (cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace) continue;
            if (last < 0) last = k; else { prev = k; break; }
        }
        if (last >= 0 && prev >= 0) {
            const auto &bang = d.value[static_cast<size_t>(prev)], &imp = d.value[static_cast<size_t>(last)];
            if (bang.kind == ComponentValue::Preserved && bang.token.type == Token::Delim && bang.token.delim == '!' &&
                imp.kind == ComponentValue::Preserved && imp.token.type == Token::Ident && ieq_ascii(imp.token.value, "important")) {
                d.value.erase(d.value.begin() + prev, d.value.end());
                d.important = true;
            }
        }
    }
    while (!d.value.empty() && d.value.back().kind == ComponentValue::Preserved && d.value.back().token.type == Token::Whitespace) d.value.pop_back();
    if (d.name.rfind("--", 0) == 0) {
        if (src_ && v1 > v0 && v0 < t_.size()) {
            const size_t a = t_[v0].start, b = t_[v1 - 1 < t_.size() ? v1 - 1 : t_.size() - 1].end;
            if (b > a) d.original_text = encode_utf8(src_->substr(a, b - a));
        }
    } else {
        bool has_brace_block = false, has_other = false;
        for (const auto &cv : d.value) {
            if (cv.kind == ComponentValue::Block && cv.token.type == Token::LBrace) has_brace_block = true;
            else if (!(cv.kind == ComponentValue::Preserved && cv.token.type == Token::Whitespace)) has_other = true;
        }
        if (has_brace_block && has_other) return false;
    }
    return true;
}
CVList Parser::consume_component_values(int stop_type, bool nested) {
    CVList values;
    for (;;) {
        const Token &k = next();
        if (k.type == Token::EndOfFile || static_cast<int>(k.type) == stop_type) return values;
        if (k.type == Token::RBrace) {
            if (nested) return values;
            values.push_back(ComponentValue{ComponentValue::Preserved, consume(), {}});
            continue;
        }
        values.push_back(consume_component_value());
    }
}
ComponentValue Parser::consume_component_value() {
    const Token &k = next();
    if (k.type == Token::LBrace || k.type == Token::LBracket || k.type == Token::LParen) return consume_simple_block();
    if (k.type == Token::Function) return consume_function();
    return ComponentValue{ComponentValue::Preserved, consume(), {}};
}
ComponentValue Parser::consume_simple_block() {
    ComponentValue b; b.kind = ComponentValue::Block; b.token = consume();
    const Token::Type ending = b.token.type == Token::LBrace ? Token::RBrace : b.token.type == Token::LBracket ? Token::RBracket : Token::RParen;
    for (;;) {
        const Token &k = next();
        if (k.type == Token::EndOfFile) return b;
        if (k.type == ending) { discard(); return b; }
        b.values.push_back(consume_component_value());
    }
}
ComponentValue Parser::consume_function() {
    ComponentValue f; f.kind = ComponentValue::Func; f.token = consume();
    for (;;) {
        const Token &k = next();
        if (k.type == Token::EndOfFile) return f;
        if (k.type == Token::RParen) { discard(); return f; }
        f.values.push_back(consume_component_value());
    }
}

// ---- entry points (5.4)
std::vector<std::shared_ptr<Rule>> Parser::parse_stylesheet() { return consume_stylesheet_contents(); }
std::vector<std::shared_ptr<Rule>> Parser::parse_rule_list() { return consume_stylesheet_contents(false); }
std::shared_ptr<Rule> Parser::parse_rule(bool &syntax_error, bool *extra_input) {
    syntax_error = false;
    if (extra_input) *extra_input = false;
    discard_ws();
    std::shared_ptr<Rule> r;
    if (next().type == Token::EndOfFile) { syntax_error = true; return nullptr; }
    if (next().type == Token::AtKeyword) r = consume_at_rule(false);
    else { bool inv = false; r = consume_qualified_rule(-1, false, inv); if (!r) { syntax_error = true; return nullptr; } }
    discard_ws();
    if (next().type == Token::EndOfFile) return r;
    syntax_error = true;
    if (extra_input) *extra_input = true;
    return nullptr;
}
bool Parser::parse_declaration(Declaration &out) {
    discard_ws();
    Declaration d;
    if (!consume_declaration(false, d)) return false;
    discard_ws();
    if (next().type != Token::EndOfFile) return false;   // 5.4: anything after the declaration is a syntax error
    out = std::move(d);
    return true;
}
std::vector<BlockItem> Parser::parse_block_contents() { return consume_block_contents(); }
bool Parser::parse_component_value(ComponentValue &out, int &error) {
    error = 0;
    discard_ws();
    if (next().type == Token::EndOfFile) { error = 1; return false; }
    out = consume_component_value();
    discard_ws();
    if (next().type == Token::EndOfFile) return true;
    error = 2;
    return false;
}
CVList Parser::parse_component_value_list() { return consume_component_values(-1, false); }
std::vector<Declaration> Parser::parse_declaration_list(std::vector<std::shared_ptr<Rule>> *at_rules_seen) {
    std::vector<Declaration> decls;
    for (;;) {
        discard_ws();
        const Token &k = next();
        if (k.type == Token::EndOfFile) return decls;
        if (k.type == Token::Semicolon) { discard(); continue; }
        if (k.type == Token::AtKeyword) { auto r = consume_at_rule(false); if (at_rules_seen && r) at_rules_seen->push_back(r); note(2); continue; }
        Declaration d;
        if (consume_declaration(false, d)) { decls.push_back(std::move(d)); note(0); }
        else { ++dropped; note(1); }
    }
}
std::vector<CVList> Parser::parse_comma_separated_component_values() {
    std::vector<CVList> groups;
    for (;;) {
        CVList g = consume_component_values(static_cast<int>(Token::Comma), false);
        groups.push_back(std::move(g));
        if (next().type == Token::EndOfFile) return groups;
        discard();   // the comma
    }
}

}} // namespace ppe::css
