// Simulates PS Play's page history (nav_branch_step / nav_tick / generic Back / catalog Back), old vs new.
#include <algorithm>
#include <cstdio>
#include <vector>
enum Page { home, services, catalog };
static const char *nm(Page p) { return p == home ? "Home" : p == services ? "MediaHub" : "YouTube"; }
struct Nav {
    bool fixed; std::vector<Page> st; Page page = home, seen = home, ret = services; bool popping = false; double clock = 0, back_t = -100;
    void step() {
        if (page == home) { st.clear(); return; }
        for (size_t i = 0; i < st.size(); ++i) if (st[i] == page) { st.resize(i); return; }
        if (popping) return;
        if (fixed && clock - back_t < 0.35) { st.erase(std::remove(st.begin(), st.end(), seen), st.end()); return; }
        if (seen != home && seen != page && std::find(st.begin(), st.end(), seen) == st.end()) st.push_back(seen);
    }
    void frame() { clock += 1.0 / 60; if (page != seen) { step(); seen = page; popping = false; } }
    void open_youtube_from_tiles() { if (fixed) ret = page == services ? services : home; page = catalog; frame(); }
    void circle() {
        back_t = clock;                                   // nav_tick runs first
        if (page == catalog) page = ret;                  // the catalog's own Back
        else if (!st.empty()) { Page p = st.back(); st.pop_back(); if (p != page) { page = p; seen = p; popping = true; st.erase(std::remove(st.begin(), st.end(), p), st.end()); } else page = home; }
        else page = home;
        frame(); frame();
    }
};
int main() {
    for (int f = 0; f < 2; ++f) {
        Nav n; n.fixed = f; n.ret = services;             // ms_return_page_ left at its default (or a MediaHub visit)
        n.open_youtube_from_tiles();
        printf("%s: Home -> YouTube (tile row)", f ? "NEW" : "OLD");
        for (int k = 0; k < 6 && n.page != home; ++k) { n.circle(); printf("  O-> %s", nm(n.page)); }
        printf("\n");
    }
    Nav m; m.fixed = true; m.page = services; m.frame(); m.open_youtube_from_tiles();   // from the MediaHub grid
    printf("NEW: MediaHub -> YouTube"); for (int k = 0; k < 4 && m.page != home; ++k) { m.circle(); printf("  O-> %s", nm(m.page)); } printf("\n");
}
