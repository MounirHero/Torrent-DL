# v8.40 (a): larger text (idea 51) + 3D carousel (idea 90)
#  - Settings > Customization > Text size (setting 76): Normal / Large / Larger. Applied in one place
#    (ui::text / ui::paragraph): body text, labels and hints grow fully (x1.15 / x1.30), medium text
#    less, big titles (34 px and up) stay as they are so layouts do not break. Off by default.
#  - Movie & series library: Square switches between rows and a carousel - the selected poster big
#    in the middle, the others smaller and darker on the sides in perspective, with a reflection.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
f = load('src/ui/fonts.hpp')
f = rep(f, '''// Draws one line with its baseline at y; x is the left edge, centre or right
// edge depending on align. Returns the width.
inline float text(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                  float baseline, float size, gfx::Color color, gfx::Align align = gfx::Align::left,
                  float tracking = 0.0f)
{
    return list.text(*font.font, font.texture, value, x, baseline, size, color, align, tracking);
}''', '''// v8.40 (PS Play): optional larger text. 1.0 = unchanged.
inline float &text_scale()
{
    static float s = 1.0f;
    return s;
}
// small text grows fully, medium text less, titles (34 px and more) not at all
inline float scaled_size(float size)
{
    const float s = text_scale();
    if (s <= 1.0f) return size;
    const float k = size <= 20.0f ? 1.0f : size >= 34.0f ? 0.0f : (34.0f - size) / 14.0f;
    return size * (1.0f + (s - 1.0f) * k);
}

// Draws one line with its baseline at y; x is the left edge, centre or right
// edge depending on align. Returns the width.
inline float text(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                  float baseline, float size, gfx::Color color, gfx::Align align = gfx::Align::left,
                  float tracking = 0.0f)
{
    return list.text(*font.font, font.texture, value, x, baseline, scaled_size(size), color, align, tracking);
}''')
f = rep(f, '''    const std::vector<std::string> lines = font.font->wrap(value, size, width);''', '''    if (text_scale() > 1.0f) // v8.40: wrap and space lines for the larger size
    {
        const float ns = scaled_size(size);
        line_height *= ns / size;
        size = ns;
    }
    const std::vector<std::string> lines = font.font->wrap(value, size, width);''')
save('src/ui/fonts.hpp', f)
# paragraph calls text() with the already scaled size: avoid scaling twice
f = load('src/ui/fonts.hpp')
f = rep(f, '''            text(list, font, font.font->fit(line + " \\xE2\\x80\\xA6", size, width), x, y, size, color,
                 align);
        else
            text(list, font, line, x, y, size, color, align);''', '''            list.text(*font.font, font.texture, font.font->fit(line + " \\xE2\\x80\\xA6", size, width), x, y, size,
                      color, align, 0.0f); // v8.40: size already scaled
        else
            list.text(*font.font, font.texture, line, x, y, size, color, align, 0.0f);''')
save('src/ui/fonts.hpp', f)

s = load('src/concepts/psplay.cpp')
# setting 76
s = rep(s, '''            {T("Back up saves", "Backup dei salvataggi"), &save_bk_mode_, 0, 2, nullptr},               // v8.39''',
        '''            {T("Back up saves", "Backup dei salvataggi"), &save_bk_mode_, 0, 2, nullptr},               // v8.39
            {T("Text size", "Dimensione del testo"), &text_size_, 0, 2, nullptr},                     // v8.40''')
s = rep(s, '''            {73, 74, 31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.35: + themes)''',
        '''            {73, 74, 76, 31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.40: + text size)''')
s = rep(s, '''        Row rows[76]; // v8.10..v8.35 + v8.39: save backups''', '''        Row rows[77]; // v8.10..v8.39 + v8.40: text size''')
s = rep(s, '''        rows[75] = {T("Back up saves", "Backup dei salvataggi"), ""}; // v8.39''', '''        rows[76] = {T("Text size", "Dimensione del testo"), ""}; // v8.40
        {
            static const char *const kS[] = {"Normal", "Large", "Larger"};
            static const char *const kSi[] = {"Normale", "Grande", "Piu' grande"};
            std::snprintf(rows[76].value, 32, "%s", T(kS[std::clamp(text_size_, 0, 2)], kSi[std::clamp(text_size_, 0, 2)]));
        }
        rows[75] = {T("Back up saves", "Backup dei salvataggi"), ""}; // v8.39''')
s = rep(s, '''            if (settings_sel_ == 75) // v8.39: save backups''', '''            if (settings_sel_ == 76) // v8.40: text size
            {
                static const float kScale[] = {1.0f, 1.15f, 1.30f};
                ui::text_scale() = kScale[std::clamp(text_size_, 0, 2)];
                if (FILE *tf = std::fopen(psplay::dp("/data/ps_play/config/text_size.txt"), "wb"))
                { std::fprintf(tf, "%d\\n", text_size_); std::fclose(tf); }
            }
            if (settings_sel_ == 75) // v8.39: save backups''')
s = rep(s, '''            if (FILE *tf = std::fopen(psplay::dp("/data/ps_play/config/theme_name.txt"), "rb")) // v8.35''',
        '''            if (FILE *zf = std::fopen(psplay::dp("/data/ps_play/config/text_size.txt"), "rb")) // v8.40
            {
                int zv = 0;
                if (std::fscanf(zf, "%d", &zv) == 1) text_size_ = std::clamp(zv, 0, 2);
                std::fclose(zf);
                static const float kScale[] = {1.0f, 1.15f, 1.30f};
                ui::text_scale() = kScale[text_size_];
            }
            if (FILE *tf = std::fopen(psplay::dp("/data/ps_play/config/theme_name.txt"), "rb")) // v8.35''')
s = rep(s, '''    int save_bk_mode_ = 0;           // 0 off, 1 weekly, 2 daily''', '''    int save_bk_mode_ = 0;           // 0 off, 1 weekly, 2 daily
    int text_size_ = 0;              // v8.40: 0 normal, 1 large, 2 larger
    bool mlib_carousel_ = false;     // v8.40: library as a 3D carousel''')
# carousel: Square toggles; drawing
s = rep(s, '''        if (mlib_state_.load() == 2 && mlib_rows_.empty()) mlib_build_rows();
        if (mlib_rows_.empty()) return;''', '''        if (mlib_state_.load() == 2 && mlib_rows_.empty()) mlib_build_rows();
        if (mlib_rows_.empty()) return;
        if (input.is_pressed(Action::west)) // v8.40: rows <-> carousel
        {
            mlib_carousel_ = !mlib_carousel_;
            feedback.play(audio::Cue::toggle, 0.85f);
        }''')
s = rep(s, '''        const float pw = 200, ph = 300, gap = 28, row_h = 400;
        const int first_row = std::max(0, mlib_row_ - 1);
        auto &cc = psplay::CoverCache::get();''', '''        auto &cc = psplay::CoverCache::get();
        if (mlib_carousel_) // v8.40: 3D carousel of the selected row
        {
            const auto &row = mlib_rows_[static_cast<std::size_t>(mlib_row_)];
            const int col = mlib_col_[static_cast<std::size_t>(mlib_row_)];
            ui::text(list, fonts.semibold, row.first.c_str(), 960, 170, 30, kWhite, gfx::Align::center);
            const float cy = 520, cw = 320, ch = 480;
            // draw from the sides towards the centre, so the centre is on top
            for (int dist = 4; dist >= 0; --dist)
                for (int side : {-1, 1})
                {
                    if (dist == 0 && side == 1) continue;
                    const int i = col + side * dist;
                    if (i < 0 || i >= static_cast<int>(row.second.size())) continue;
                    const MItem &m = row.second[static_cast<std::size_t>(i)];
                    const float k = dist == 0 ? 1.0f : 0.78f - 0.1f * static_cast<float>(dist - 1);
                    const float w = cw * k, h = ch * k;
                    const float x = 960 + side * (dist == 0 ? 0.0f : 240.0f + 170.0f * static_cast<float>(dist - 1)) - w * 0.5f;
                    const float y = cy - h * 0.5f;
                    const float dim = dist == 0 ? 1.0f : 0.55f - 0.08f * static_cast<float>(dist - 1);
                    std::uint32_t t = 0;
                    if (!m.poster.empty()) { t = cc.texture_if_ready(m.poster); if (!t) cc.texture(m.poster); }
                    if (t)
                    {
                        list.image(t, {x, y, w, h}, gfx::kFullUv, kWhite.with_alpha(dim), 14.0f);
                        // reflection: the bottom of the poster upside down (uv is x,y,w,h: negative h flips)
                        list.image(t, {x, y + h + 8, w, h * 0.35f}, {0.0f, 1.0f, 1.0f, -0.35f}, kWhite.with_alpha(0.18f * dim), 6.0f);
                        list.gradient_rect({x, y + h + 8, w, h * 0.35f}, 6, Color::rgb(0x05070f, 0.2f), Color::rgb(0x05070f, 1.0f));
                    }
                    else
                    {
                        list.gradient_rect({x, y, w, h}, 14, gfx::mix(Color::rgb(0x18203a), page_accent_, 0.25f * dim), Color::rgb(0x0b0f1a));
                        ui::paragraph(list, fonts.semibold, m.title.c_str(), x + 16, y + 44, 22 * k, w - 32, 28 * k, kWhite.with_alpha(0.8f * dim), 5);
                    }
                    if (dist == 0)
                    {
                        list.bordered_rect({x - 5, y - 5, w + 10, h + 10}, 18, Color::rgb(0x000000, 0.0f), 4, kWhite);
                        const std::string lab = m.title + (m.series ? "  " + m.se : m.year.empty() ? "" : "  (" + m.year + ")");
                        ui::text(list, fonts.display, lab.c_str(), 960, y + h + 190, 34, kWhite, gfx::Align::center);
                    }
                }
            draw_hint_line(list, fonts.regular, T("Left/Right: title  \\xC2\\xB7  Up/Down: row  \\xC2\\xB7  X: play  \\xC2\\xB7  Square: rows  \\xC2\\xB7  O: close",
                                                  "Sx/Dx: titolo  \\xC2\\xB7  Su/Giu: riga  \\xC2\\xB7  X: guarda  \\xC2\\xB7  Quadrato: righe  \\xC2\\xB7  O: chiudi"),
                           960, 1050, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
            return;
        }
        const float pw = 200, ph = 300, gap = 28, row_h = 400;
        const int first_row = std::max(0, mlib_row_ - 1);''')
s = rep(s, '''        draw_hint_line(list, fonts.regular, T("Up/Down: row  \\xC2\\xB7  Left/Right: title  \\xC2\\xB7  X: play  \\xC2\\xB7  O: close",
                                              "Su/Giu: riga  \\xC2\\xB7  Sx/Dx: titolo  \\xC2\\xB7  X: guarda  \\xC2\\xB7  O: chiudi"),''',
        '''        draw_hint_line(list, fonts.regular, T("Up/Down: row  \\xC2\\xB7  Left/Right: title  \\xC2\\xB7  X: play  \\xC2\\xB7  Square: carousel  \\xC2\\xB7  O: close",
                                              "Su/Giu: riga  \\xC2\\xB7  Sx/Dx: titolo  \\xC2\\xB7  X: guarda  \\xC2\\xB7  Quadrato: carosello  \\xC2\\xB7  O: chiudi"),''')
save('src/concepts/psplay.cpp', s)
print('patch_v840_a_text_carousel: ok')
