#include "psplay/catalog_parse.hpp"
#include <fstream>
#include <sstream>
int main(int argc, char **argv) {
  for (int a = 1; a < argc; ++a) {
    std::ifstream f(argv[a]); std::stringstream s; s << f.rdbuf();
    int seen = 0; auto v = psplay::catalog::parse(s.str(), &seen);
    size_t li = 0, po = 0, bg = 0, sz = 0;
    for (auto &i : v) { li += !i.links.empty(); po += !i.poster.empty(); bg += !i.background.empty(); sz += i.desc.find(" MB") != std::string::npos || i.desc.find(" GB") != std::string::npos || i.desc.find(" KB") != std::string::npos; }
    std::string n = argv[a]; n = n.substr(n.rfind('/') + 1); if (n.rfind("evoX-CoreOS-main__", 0) == 0) n = n.substr(18);
    std::printf("%-36.36s viste %5d  lette %5zu  link %5zu  immagine %5zu  sfondo %5zu  dimensione %5zu\n", n.c_str(), seen, v.size(), li, po, bg, sz);
  }
}
