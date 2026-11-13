# Catalog reader tests (v9.20)

- `analyze_structure.py` - for every `ref/*.json`: where the list of entries is, the keys, which keys hold images
  and which hold links. Run from a folder that has `ref/` with the catalogs to study.
- `measure_parser.cpp` - the real PS Play reader (`src/psplay/catalog_parse.hpp`) on each file: entries seen/read,
  with a link, with a picture, with a background, with a size.
  `g++ -std=c++17 -O1 -Isrc tools/catalog_test/measure_parser.cpp src/ppcore/cJSON.c -o /tmp/ct && /tmp/ct ref/*.json`

v9.20 results (12 catalogs: evoX apps/pkg/homebrew/payloads, the user's "Catalogo Giochi Unificato", and the excluded
pegasus-dl/blackbox catalogs used ONLY as layout references - they are not in this repository): entries and links
100% in all of them; pictures 100% wherever the data has any (pegasus "posterUrl" went 0 -> 3046); the evoX catalogs,
with no pictures at all, get the GitHub owner's picture (apps 17 owners, homebrew 45; pkg.json shows nexgen999 for the
13 PKGs hosted in his repository).
