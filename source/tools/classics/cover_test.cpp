#include <cstdio>
#include <fstream>
#include <sstream>
#include "psplay/cover_compose.hpp"
using namespace psplay::cover;
static std::string slurp(const char *p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void save(const char *p, const Img &m) { std::string b = png(m); FILE *f = fopen(p, "wb"); fwrite(b.data(), 1, b.size(), f); fclose(f); }
int main() {
    hui::gfx::Font title, badge;
    if (!title.load(slurp("/home/claude/ps5-homebrew-ui/assets/fonts/montserrat-medium.huifont")) || !badge.load(slurp("/home/claude/ps5-homebrew-ui/assets/fonts/bebas.huifont"))) { puts("font load failed"); return 1; }
    Img c; c.w = 512; c.h = 736; std::string r = slurp("cover.rgba"); c.px.assign(r.begin(), r.end());
    save("icon0.png", icon_from_cover(c));
    save("pic0.png", background_from(c));
    save("gen_ps2.png", generated_icon(2, "Metal Gear Solid 3: Snake Eater", "SLUS-21359", &title, &badge));
    save("gen_ps1.png", generated_icon(1, "Ape Escape", "SCUS-94423", &title, &badge));
    save("gen_psp.png", generated_icon(3, "A Very Long Portable Game Title That Needs Several Lines To Fit In The Icon", "ULUS-10041", &title, &badge));
    puts("written"); return 0; }
