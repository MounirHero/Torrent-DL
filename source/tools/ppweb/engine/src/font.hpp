// ppengine - fonts: face selection (family / weight / style), metrics and text shaping (FreeType + HarfBuzz).
// Metrics follow the reference engine's reading of the font: ascent and descent each rounded to whole pixels, the
// line gap added for line-height: normal; glyph advances hinted (whole pixels at a given size), kerning by HarfBuzz.
#pragma once
#include <string>
#include <vector>
#include <memory>

namespace ppe {

struct FontMetrics { double ascent = 0, descent = 0, line_gap = 0, x_height = 0, ch = 0, cap = 0, avg = 0; };
struct Font;   // a face at a size
using FontPtr = std::shared_ptr<Font>;
struct ShapedRun { std::vector<double> advances; double width = 0; };   // per UTF-8 byte cluster start: the cluster's advance

class FontManager {
public:
    static FontManager &get();
    void add_dir(const std::string &dir);                  // font files to consider (.ttf / .otf)
    // the best face for a CSS family list ("'DejaVu Serif', serif"), weight and style at a pixel size
    FontPtr font(const std::string &family_list, double weight, bool italic, double size_px);
    FontMetrics metrics(const FontPtr &f) const;
    double measure(const FontPtr &f, const std::string &utf8) const;               // advance width of a text
    void shape(const FontPtr &f, const std::string &utf8, ShapedRun &out) const;  // per-cluster advances
    struct Glyph { unsigned id; double x, y; };
    void glyphs(const FontPtr &f, const std::string &utf8, std::vector<Glyph> &out) const;   // positioned glyphs (x from 0)
    void *ft_face(const FontPtr &f) const;     // FT_Face (painting)
    double size(const FontPtr &f) const;
    struct Impl;
private:
    FontManager();
    std::unique_ptr<Impl> impl_;
};

} // namespace ppe
