#include "font.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_TABLES_H
#include <hb.h>
#include <hb-ft.h>
#include <dirent.h>
#include <cmath>
#include <map>
#include <mutex>
#include <algorithm>

namespace ppe {

struct FaceFile { std::string path; std::string family; double weight = 400; bool italic = false; bool mono = false; int width = 5; };
struct Font {
    FT_Face face = nullptr;
    hb_font_t *hb = nullptr;
    double size = 16;
    FontMetrics m;
    ~Font() { if (hb) hb_font_destroy(hb); if (face) FT_Done_Face(face); }
};
struct FontManager::Impl {
    FT_Library lib = nullptr;
    std::vector<FaceFile> files;
    std::map<std::string, std::shared_ptr<Font>> cache;   // strong: faces live for the session
    std::mutex mx;
};
FontManager &FontManager::get() { static FontManager m; return m; }
FontManager::FontManager() : impl_(new Impl) { FT_Init_FreeType(&impl_->lib); }

static std::string lower(std::string s) { for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
void FontManager::add_dir(const std::string &dir) {
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    while (dirent *e = readdir(d)) {
        const std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        const std::string p = dir + "/" + n;
        if (e->d_type == DT_DIR) { add_dir(p); continue; }
        const std::string ln = lower(n);
        if (ln.size() < 4 || (ln.compare(ln.size() - 4, 4, ".ttf") && ln.compare(ln.size() - 4, 4, ".otf"))) continue;
        FT_Face f;
        if (FT_New_Face(impl_->lib, p.c_str(), 0, &f)) continue;
        FaceFile ff; ff.path = p; ff.family = f->family_name ? f->family_name : "";
        ff.italic = (f->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
        ff.weight = (f->style_flags & FT_STYLE_FLAG_BOLD) ? 700 : 400;
        if (TT_OS2 *os2 = static_cast<TT_OS2 *>(FT_Get_Sfnt_Table(f, FT_SFNT_OS2))) { if (os2->usWeightClass >= 100 && os2->usWeightClass <= 1000) ff.weight = os2->usWeightClass; if (os2->usWidthClass >= 1 && os2->usWidthClass <= 9) ff.width = os2->usWidthClass; }
        ff.mono = FT_IS_FIXED_WIDTH(f);
        if (!ff.family.empty() && (f->face_flags & FT_FACE_FLAG_SCALABLE)) impl_->files.push_back(ff);
        FT_Done_Face(f);
    }
    closedir(d);
}
// generic families -> concrete families (the ones PS Play ships first)
static std::vector<std::string> generic(const std::string &g) {
    if (g == "serif" || g == "ui-serif") return {"DejaVu Serif", "Noto Serif", "Liberation Serif"};
    if (g == "sans-serif" || g == "system-ui" || g == "ui-sans-serif" || g == "-apple-system" || g == "blinkmacsystemfont") return {"DejaVu Sans", "Noto Sans", "Liberation Sans"};
    if (g == "monospace" || g == "ui-monospace") return {"DejaVu Sans Mono", "Noto Sans Mono", "Liberation Mono"};
    if (g == "cursive" || g == "fantasy" || g == "math") return {"DejaVu Serif"};
    if (g == "emoji") return {"Noto Color Emoji"};
    // the metric-compatible substitutes every browser platform maps these to (fontconfig 30-metric-aliases)
    if (g == "arial" || g == "helvetica" || g == "arimo") return {"Liberation Sans"};
    if (g == "times new roman" || g == "times" || g == "tinos") return {"Liberation Serif"};
    if (g == "courier new" || g == "courier" || g == "cousine") return {"Liberation Mono"};
    return {};
}
FontPtr FontManager::font(const std::string &family_list, double weight, bool italic, double size_px) {
    std::lock_guard<std::mutex> lk(impl_->mx);
    // the family list: comma-separated, quoted or not
    std::vector<std::string> fams; std::string cur; bool q = false; char qc = 0;
    for (char c : family_list) {
        if (q) { if (c == qc) q = false; else cur += c; continue; }
        if (c == '"' || c == '\'') { q = true; qc = c; continue; }
        if (c == ',') { fams.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    fams.push_back(cur);
    std::vector<std::string> names;
    for (auto &f : fams) {
        size_t a = f.find_first_not_of(" \t"), b = f.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        std::string t = f.substr(a, b - a + 1);
        auto g = generic(lower(t));
        if (!g.empty()) names.insert(names.end(), g.begin(), g.end()); else names.push_back(t);
    }
    for (auto &x : generic("serif")) names.push_back(x);   // the default
    const FaceFile *best = nullptr;
    for (const auto &n : names) {
        double bs = 1e18;
        for (const auto &ff : impl_->files) {
            if (lower(ff.family) != lower(n)) continue;
            // CSS Fonts 4 font matching: style first, then the nearest weight (lighter first below 400, heavier above 500)
            // CSS Fonts 4 font matching order: stretch (normal width wanted), then style, then weight
            double s = std::abs(ff.width - 5) * 100000.0 + ((ff.italic != italic) ? 10000 : 0);
            const double dw = ff.weight - weight;
            if (weight >= 400 && weight <= 500) s += dw >= 0 && ff.weight <= 500 ? dw : (dw < 0 ? 1000 - dw : 2000 + dw);
            else if (weight < 400) s += dw <= 0 ? -dw : 1000 + dw;
            else s += dw >= 0 ? dw : 1000 - dw;
            if (s < bs) { bs = s; best = &ff; }
        }
        if (best) break;
    }
    if (!best) { if (impl_->files.empty()) return nullptr; best = &impl_->files[0]; }
    const std::string key = best->path + "@" + std::to_string(size_px);
    auto it = impl_->cache.find(key);
    if (it != impl_->cache.end()) return it->second;
    auto f = std::make_shared<Font>();
    if (FT_New_Face(impl_->lib, best->path.c_str(), 0, &f->face)) return nullptr;
    FT_Set_Char_Size(f->face, 0, static_cast<FT_F26Dot6>(std::lround(size_px * 64)), 72, 72);
    f->size = size_px;
    f->hb = hb_ft_font_create_referenced(f->face);
    hb_ft_font_set_load_flags(f->hb, FT_LOAD_DEFAULT);   // hinted advances (whole pixels), as the reference engine uses
    // metrics: ascent / descent each rounded (hhea, or OS/2 typo when USE_TYPO_METRICS)
    const double em = f->face->units_per_EM ? f->face->units_per_EM : 2048;
    double asc = f->face->ascender, desc = -f->face->descender, gap = f->face->height - f->face->ascender + f->face->descender;
    if (TT_OS2 *os2 = static_cast<TT_OS2 *>(FT_Get_Sfnt_Table(f->face, FT_SFNT_OS2))) {
        if (os2->fsSelection & (1 << 7)) { asc = os2->sTypoAscender; desc = -os2->sTypoDescender; gap = os2->sTypoLineGap; }
        if (os2->version >= 2 && os2->sxHeight > 0) f->m.x_height = os2->sxHeight * size_px / em;
        if (os2->version >= 2 && os2->sCapHeight > 0) f->m.cap = os2->sCapHeight * size_px / em;
        if (os2->xAvgCharWidth > 0) f->m.avg = os2->xAvgCharWidth * size_px / em;
    }
    f->m.ascent = std::round(asc * size_px / em);
    f->m.descent = std::round(desc * size_px / em);
    f->m.line_gap = std::round(std::max(0.0, gap) * size_px / em);
    if (f->m.x_height <= 0) { FT_UInt g = FT_Get_Char_Index(f->face, 'x'); if (g && !FT_Load_Glyph(f->face, g, FT_LOAD_NO_SCALE)) f->m.x_height = f->face->glyph->metrics.height * size_px / em; else f->m.x_height = size_px * 0.5; }
    if (f->m.cap <= 0) f->m.cap = f->m.ascent * 0.7;
    if (f->m.avg <= 0) f->m.avg = size_px * 0.5;
    { FT_UInt g = FT_Get_Char_Index(f->face, '0'); if (g && !FT_Load_Glyph(f->face, g, FT_LOAD_DEFAULT)) f->m.ch = f->face->glyph->advance.x / 64.0; else f->m.ch = size_px * 0.5; }
    impl_->cache[key] = f;
    return f;
}
FontMetrics FontManager::metrics(const FontPtr &f) const { return f ? f->m : FontMetrics(); }
void FontManager::shape(const FontPtr &f, const std::string &utf8, ShapedRun &out) const {
    out.advances.assign(utf8.size(), 0); out.width = 0;
    if (!f || utf8.empty()) return;
    hb_buffer_t *buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, utf8.c_str(), static_cast<int>(utf8.size()), 0, static_cast<int>(utf8.size()));
    hb_buffer_guess_segment_properties(buf);
    hb_shape(f->hb, buf, nullptr, 0);
    unsigned n = 0;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &n);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &n);
    for (unsigned i = 0; i < n; ++i) {
        const double adv = pos[i].x_advance / 64.0;
        if (info[i].cluster < out.advances.size()) out.advances[info[i].cluster] += adv;
        out.width += adv;
    }
    hb_buffer_destroy(buf);
}
double FontManager::measure(const FontPtr &f, const std::string &utf8) const { ShapedRun r; shape(f, utf8, r); return r.width; }
void FontManager::glyphs(const FontPtr &f, const std::string &utf8, std::vector<Glyph> &out) const {
    out.clear();
    if (!f || utf8.empty()) return;
    hb_buffer_t *buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, utf8.c_str(), static_cast<int>(utf8.size()), 0, static_cast<int>(utf8.size()));
    hb_buffer_guess_segment_properties(buf);
    hb_shape(f->hb, buf, nullptr, 0);
    unsigned n = 0;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &n);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &n);
    double x = 0;
    for (unsigned i = 0; i < n; ++i) { out.push_back({info[i].codepoint, x + pos[i].x_offset / 64.0, -pos[i].y_offset / 64.0}); x += pos[i].x_advance / 64.0; }
    hb_buffer_destroy(buf);
}
void *FontManager::ft_face(const FontPtr &f) const { return f ? f->face : nullptr; }
double FontManager::size(const FontPtr &f) const { return f ? f->size : 0; }

} // namespace ppe
