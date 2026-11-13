#include "css_anb.hpp"
#include <cstdlib>
namespace ppe { namespace css {
static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static bool all_digits(const std::string &s, size_t from) { if (from >= s.size()) return false; for (size_t i = from; i < s.size(); ++i) if (s[i] < '0' || s[i] > '9') return false; return true; }
bool parse_anb(const CVList &in, long &a, long &b) {
    std::vector<const Token *> t;   // preserved tokens; whitespace kept as a marker (it matters next to '+')
    for (const auto &cv : in) { if (cv.kind != ComponentValue::Preserved) return false; t.push_back(&cv.token); }
    size_t i = 0;
    auto skip_ws = [&]() { while (i < t.size() && t[i]->type == Token::Whitespace) ++i; };
    auto is_int = [](const Token *k) { return k->type == Token::Number && k->integer; };
    auto signed_int = [&](const Token *k) { return is_int(k) && !k->repr.empty() && (k->repr[0] == '+' || k->repr[0] == '-'); };
    auto signless_int = [&](const Token *k) { return is_int(k) && !k->repr.empty() && k->repr[0] != '+' && k->repr[0] != '-'; };
    auto at_end = [&]() { skip_ws(); return i == t.size(); };
    skip_ws();
    if (i == t.size()) return false;
    const Token *k = t[i];
    // optional trailing "<signed-integer>" or "['+'|'-'] <signless-integer>" after an "n"
    auto tail = [&](long A) -> bool {
        a = A; b = 0;
        skip_ws();
        if (i == t.size()) return true;
        const Token *x = t[i];
        if (signed_int(x)) { b = static_cast<long>(x->num); ++i; return at_end(); }
        if (x->type == Token::Delim && (x->delim == '+' || x->delim == '-')) {
            const long sign = x->delim == '-' ? -1 : 1; ++i; skip_ws();
            if (i < t.size() && signless_int(t[i])) { b = sign * static_cast<long>(t[i]->num); ++i; return at_end(); }
            return false;
        }
        return false;
    };
    // "n-" followed by a signless integer
    auto dash_tail = [&](long A) -> bool {
        a = A; skip_ws();
        if (i < t.size() && signless_int(t[i])) { b = -static_cast<long>(t[i]->num); ++i; return at_end(); }
        return false;
    };
    if (k->type == Token::Ident) {
        const std::string v = lower(k->value);
        if (v == "odd") { ++i; a = 2; b = 1; return at_end(); }
        if (v == "even") { ++i; a = 2; b = 0; return at_end(); }
        ++i;
        if (v == "n") return tail(1);
        if (v == "-n") return tail(-1);
        if (v == "n-") return dash_tail(1);
        if (v == "-n-") return dash_tail(-1);
        if (v.size() > 2 && v.compare(0, 2, "n-") == 0 && all_digits(v, 2)) { a = 1; b = -std::atol(v.c_str() + 2); return at_end(); }
        if (v.size() > 3 && v.compare(0, 3, "-n-") == 0 && all_digits(v, 3)) { a = -1; b = -std::atol(v.c_str() + 3); return at_end(); }
        return false;
    }
    if (k->type == Token::Delim && k->delim == '+') {
        // '+' immediately followed (no whitespace) by an n-ident
        ++i;
        if (i >= t.size() || t[i]->type != Token::Ident) return false;
        const std::string v = lower(t[i]->value); ++i;
        if (v == "n") return tail(1);
        if (v == "n-") return dash_tail(1);
        if (v.size() > 2 && v.compare(0, 2, "n-") == 0 && all_digits(v, 2)) { a = 1; b = -std::atol(v.c_str() + 2); return at_end(); }
        return false;
    }
    if (is_int(k)) { ++i; a = 0; b = static_cast<long>(k->num); return at_end(); }
    if (k->type == Token::Dimension && k->integer) {
        const std::string u = lower(k->unit); const long A = static_cast<long>(k->num); ++i;
        if (u == "n") return tail(A);
        if (u == "n-") return dash_tail(A);
        if (u.size() > 2 && u.compare(0, 2, "n-") == 0 && all_digits(u, 2)) { a = A; b = -std::atol(u.c_str() + 2); return at_end(); }
        return false;
    }
    return false;
}
}}
