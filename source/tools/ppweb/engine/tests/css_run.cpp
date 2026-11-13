// css-parsing-tests driver: reads "<function>\n<byte count>\n<bytes>\n", prints the tinycss2-style JSON per case
#include "../src/css_syntax.hpp"
#include <iostream>
#include <cstdio>
#include <cmath>
using namespace ppe::css;
static void js(std::string &o, const std::string &s) {
    o += '"';
    for (unsigned char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += (char)c; } else if (c < 0x20) { char b[8]; snprintf(b, 8, "\\u%04x", c); o += b; } else o += (char)c; }
    o += '"';
}
static std::string num(double v) { char b[64]; if (std::fabs(v - std::round(v)) < 1e-12 && std::fabs(v) < 1e15) snprintf(b, 64, "%.0f", v); else snprintf(b, 64, "%.17g", v); return b; }
static void cvl(std::string &o, const CVList &l);
static void cv_err(std::string &o, const ComponentValue &c);
static void cv(std::string &o, const ComponentValue &c) {
    if (c.kind == ComponentValue::Block) {
        o += c.token.type == Token::LBrace ? "[\"{}\"" : c.token.type == Token::LBracket ? "[\"[]\"" : "[\"()\"";
        for (auto &k : c.values) { o += ','; cv_err(o, k); }
        o += ']'; return;
    }
    if (c.kind == ComponentValue::Func) { o += "[\"function\","; js(o, c.token.value); for (auto &k : c.values) { o += ','; cv_err(o, k); } o += ']'; return; }
    const Token &t = c.token;
    switch (t.type) {
    case Token::Ident: o += "[\"ident\","; js(o, t.value); o += ']'; break;
    case Token::AtKeyword: o += "[\"at-keyword\","; js(o, t.value); o += ']'; break;
    case Token::Hash: o += "[\"hash\","; js(o, t.value); o += t.hash_id ? ",\"id\"]" : ",\"unrestricted\"]"; break;
    case Token::String: o += "[\"string\","; js(o, t.value); o += ']'; break;
    case Token::BadString: o += "[\"error\",\"bad-string\"]"; break;
    case Token::Url: o += "[\"url\","; js(o, t.value); o += ']'; break;
    case Token::BadUrl: o += "[\"error\",\"bad-url\"]"; break;
    case Token::Delim: { std::u32string d(1, (char32_t)t.delim); js(o, encode_utf8(d)); break; }
    case Token::Number: o += "[\"number\","; js(o, t.repr); o += "," + num(t.num) + (t.integer ? ",\"integer\"]" : ",\"number\"]"); break;
    case Token::Percentage: o += "[\"percentage\","; js(o, t.repr); o += "," + num(t.num) + (t.integer ? ",\"integer\"]" : ",\"number\"]"); break;
    case Token::Dimension: o += "[\"dimension\","; js(o, t.repr); o += "," + num(t.num) + (t.integer ? ",\"integer\"," : ",\"number\","); js(o, t.unit); o += ']'; break;
    case Token::UnicodeRange: o += "[\"unicode-range\"," + std::to_string(t.ur_start) + "," + std::to_string(t.ur_end) + "]"; break;
    case Token::Whitespace: o += "\" \""; break;
    case Token::CDO: o += "\"<!--\""; break;
    case Token::CDC: o += "\"-->\""; break;
    case Token::Colon: o += "\":\""; break;
    case Token::Semicolon: o += "\";\""; break;
    case Token::Comma: o += "\",\""; break;
    case Token::RBrace: o += "[\"error\",\"}\"]"; break;
    case Token::RBracket: o += "[\"error\",\"]\"]"; break;
    case Token::RParen: o += "[\"error\",\")\"]"; break;
    default: o += "null";
    }
}
static void cv_err(std::string &o, const ComponentValue &c) { cv(o, c); if (c.kind == ComponentValue::Preserved && c.token.eof_error) o += c.token.eof_error == 1 ? ",[\"error\",\"eof-in-string\"]" : ",[\"error\",\"eof-in-url\"]"; }
static void cvl(std::string &o, const CVList &l) { o += '['; bool f = true; for (auto &c : l) { if (!f) o += ','; f = false; cv_err(o, c); } o += ']'; }
static void decl(std::string &o, const Declaration &d) { o += "[\"declaration\","; js(o, d.name); o += ','; cvl(o, d.value); o += d.important ? ",true]" : ",false]"; }
static void rule(std::string &o, const Rule &r) {
    if (r.at) { o += "[\"at-rule\","; js(o, r.name); o += ','; cvl(o, r.prelude); o += ','; if (r.has_block) cvl(o, r.raw_block); else o += "null"; o += ']'; }
    else { o += "[\"qualified rule\","; cvl(o, r.prelude); o += ','; cvl(o, r.raw_block); o += ']'; }
}
int main() {
    std::string fn, nstr;
    while (std::getline(std::cin, fn) && std::getline(std::cin, nstr)) {
        const size_t n = std::stoul(nstr);
        std::string in(n, '\0'); std::cin.read(&in[0], (std::streamsize)n); std::cin.get();
        const std::u32string src = decode_utf8(in);
        Parser p(tokenize(src, true), &src);
        p.keep_raw = true;
        std::string o;
        if (fn == "component_value_list") cvl(o, p.parse_component_value_list());
        else if (fn == "one_component_value") { ComponentValue c; int e = 0; if (p.parse_component_value(c, e)) cv_err(o, c); else o = e == 1 ? "[\"error\",\"empty\"]" : "[\"error\",\"extra-input\"]"; }
        else if (fn == "one_declaration") { Declaration d; Parser q = p; q.keep_raw = true; q.discard_for_test(); if (q.at_eof_for_test()) o = "[\"error\",\"empty\"]"; else if (p.parse_declaration(d)) decl(o, d); else o = "[\"error\",\"invalid\"]"; }
        else if (fn == "one_rule") { bool err = false, extra = false; auto r = p.parse_rule(err, &extra); if (r) rule(o, *r); else { Parser q(tokenize(src, true), &src); q.discard_for_test(); o = q.at_eof_for_test() ? "[\"error\",\"empty\"]" : extra ? "[\"error\",\"extra-input\"]" : "[\"error\",\"invalid\"]"; } }
        else if (fn == "stylesheet" || fn == "rule_list") {
            auto rules = fn == "stylesheet" ? p.parse_stylesheet() : p.parse_rule_list(); size_t ri = 0;
            o = "["; bool f = true;
            for (int m : p.drop_marks) { if (!f) o += ','; f = false; if (m == 1) o += "[\"error\",\"invalid\"]"; else rule(o, *rules[ri++]); }
            o += "]";
        }
        else if (fn == "declaration_list") {
            std::vector<std::shared_ptr<Rule>> ats; auto ds = p.parse_declaration_list(&ats); size_t di = 0, ai = 0;
            o = "["; bool f = true;
            for (int m : p.drop_marks) { if (!f) o += ','; f = false; if (m == 1) o += "[\"error\",\"invalid\"]"; else if (m == 2) rule(o, *ats[ai++]); else decl(o, ds[di++]); }
            o += "]";
        }
        else if (fn == "blocks_contents") {
            auto items = p.parse_block_contents();
            std::vector<std::string> flat;   // the items in order (each declaration on its own)
            for (auto &it : items) { if (it.rule) { std::string r; rule(r, *it.rule); flat.push_back(r); } else for (auto &d : it.decls) { std::string r; decl(r, d); flat.push_back(r); } }
            o = "["; bool f = true; size_t k = 0;
            for (int m : p.drop_marks) { if (!f) o += ','; f = false; if (m == 1) o += "[\"error\",\"invalid\"]"; else if (k < flat.size()) o += flat[k++]; }
            o += "]";
        }
        else o = "\"unsupported\"";
        std::cout << o << "\n";
    }
}
