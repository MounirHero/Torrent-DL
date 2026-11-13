#include "../../src/css_selectors.hpp"
#include <cstdio>
using namespace ppe::css;
int main() {
    struct { const char *sel; int a, b, c; } k[] = {
        {"*",0,0,0},{"li",0,0,1},{"ul li",0,0,2},{"ul ol+li",0,0,3},{"h1 + *[rel=up]",0,1,1},{"ul ol li.red",0,1,3},
        {"li.red.level",0,2,1},{"#x34y",1,0,0},{"#s12:not(FOO)",1,0,1},{".foo :is(.bar, #baz)",1,1,0},{":where(#a) p",0,0,1},
        {":nth-child(2n of .a, #b)",1,1,0},{"p::before",0,0,2},{":is(p, div.x) > #y",1,1,1},{":has(> img, .c .d)",0,2,0},
        {"a:hover:focus",0,2,1},{"[href]:not(.x, #y)",1,1,0},{":root",0,1,0},{"html|*",0,0,0}};
    int ok = 0, n = 0;
    for (auto &t : k) {
        SelectorList l; SelectorContext ctx; ctx.namespaces["html"] = "http://www.w3.org/1999/xhtml";
        ++n;
        if (!parse_selector_list(t.sel, l, ctx) || l.size() != 1) { printf("  %-28s does not parse\n", t.sel); continue; }
        const uint32_t s = l[0].specificity; const int a = s >> 20, b = (s >> 10) & 1023, c = s & 1023;
        if (a == t.a && b == t.b && c == t.c) ++ok; else printf("  %-28s want (%d,%d,%d) got (%d,%d,%d)\n", t.sel, t.a, t.b, t.c, a, b, c);
    }
    printf("specificity: %d/%d\n", ok, n);
}
