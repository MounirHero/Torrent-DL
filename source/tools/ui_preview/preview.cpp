// tools/ui_preview: see README.md. Built and run by run.sh (it regenerates stub/social.hpp, bp_funcs.inc, notif.inc, metrics_hui.txt).
// Host preview of PS Play's Social C page: the REAL drawing code (src/concepts/psplay_social_c.inc) compiled against a
// recording DrawList; every primitive (with clip and scale already applied) is written as JSON, render.py draws them.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>

// ---------------------------------------------------------------- gfx (recording)
namespace gfx {
struct Color
{
    float r = 0, g = 0, b = 0, a = 1;
    static Color rgb(std::uint32_t hex, float a = 1.0f) { return {((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a}; }
    Color with_alpha(float na) const { Color c = *this; c.a = na; return c; }
};
inline Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
struct Rect
{
    float x = 0, y = 0, w = 0, h = 0;
    float cx() const { return x + w / 2; }
    float cy() const { return y + h / 2; }
    Rect inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
};
enum class Align { left, center, right };
struct DrawList
{
    std::string out;
    struct Tf { float s = 1, cx = 0, cy = 0; };
    std::vector<Tf> tf;
    std::vector<Rect> clip;
    float X(float x) const { for (auto it = tf.rbegin(); it != tf.rend(); ++it) x = it->cx + (x - it->cx) * it->s; return x; }
    float Y(float y) const { for (auto it = tf.rbegin(); it != tf.rend(); ++it) y = it->cy + (y - it->cy) * it->s; return y; }
    float S() const { float s = 1; for (const auto &t : tf) s *= t.s; return s; }
    Rect R(const Rect &r) const { const float x0 = X(r.x), y0 = Y(r.y); return {x0, y0, X(r.x + r.w) - x0, Y(r.y + r.h) - y0}; }
    static std::string col(Color c) { char b[96]; std::snprintf(b, sizeof b, "[%.3f,%.3f,%.3f,%.3f]", c.r, c.g, c.b, c.a); return b; }
    std::string head(const char *t) const
    {
        std::string h = std::string("{\"t\":\"") + t + "\"";
        if (!clip.empty()) { char b[128]; const Rect &c = clip.back(); std::snprintf(b, sizeof b, ",\"clip\":[%.1f,%.1f,%.1f,%.1f]", c.x, c.y, c.w, c.h); h += b; }
        return h;
    }
    void rect_rec(const char *t, const Rect &r0, float rad, const std::string &extra)
    {
        const Rect r = R(r0);
        char b[160];
        std::snprintf(b, sizeof b, ",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"r\":%.1f", r.x, r.y, r.w, r.h, rad * S());
        out += head(t) + b + extra + "}\n";
    }
    void rounded_rect(const Rect &r, float rad, Color c) { rect_rec("rr", r, rad, ",\"c\":" + col(c)); }
    void bordered_rect(const Rect &r, float rad, Color fill, float w, Color border) { char b[32]; std::snprintf(b, sizeof b, ",\"bw\":%.2f", w * S()); rect_rec("br", r, rad, ",\"c\":" + col(fill) + ",\"bc\":" + col(border) + b); }
    void gradient_rect(const Rect &r, float rad, Color a, Color b) { rect_rec("gv", r, rad, ",\"c\":" + col(a) + ",\"c2\":" + col(b)); }
    void gradient_rect_h(const Rect &r, float rad, Color a, Color b) { rect_rec("gh", r, rad, ",\"c\":" + col(a) + ",\"c2\":" + col(b)); }
    void glow(const Rect &r, float rad, float spread, Color c) { char b[32]; std::snprintf(b, sizeof b, ",\"sp\":%.1f", spread * S()); rect_rec("glow", r, rad, ",\"c\":" + col(c) + b); }
    void shadow(const Rect &r, float rad, float blur, Color c) { char b[32]; std::snprintf(b, sizeof b, ",\"sp\":%.1f", blur * S()); rect_rec("shadow", r, rad, ",\"c\":" + col(c) + b); }
    void circle(float cx, float cy, float r, Color c) { char b[128]; std::snprintf(b, sizeof b, ",\"cx\":%.1f,\"cy\":%.1f,\"rad\":%.1f", X(cx), Y(cy), r * S()); out += head("circle") + b + ",\"c\":" + col(c) + "}\n"; }
    void polygon(const float *p, int n, Color c)
    {
        std::string pts = ",\"p\":[";
        for (int i = 0; i < n; ++i) { char b[48]; std::snprintf(b, sizeof b, "%s%.1f,%.1f", i ? "," : "", X(p[i * 2]), Y(p[i * 2 + 1])); pts += b; }
        out += head("poly") + pts + "],\"c\":" + col(c) + "}\n";
    }
    void line(float x1, float y1, float x2, float y2, float w, Color c) { char b[160]; std::snprintf(b, sizeof b, ",\"p\":[%.1f,%.1f,%.1f,%.1f],\"lw\":%.2f", X(x1), Y(y1), X(x2), Y(y2), w * S()); out += head("line") + b + ",\"c\":" + col(c) + "}\n"; }
    void push_clip(const Rect &r0)
    {
        Rect r = R(r0);
        if (!clip.empty())
        {
            const Rect &c = clip.back();
            const float x0 = std::max(r.x, c.x), y0 = std::max(r.y, c.y), x1 = std::min(r.x + r.w, c.x + c.w), y1 = std::min(r.y + r.h, c.y + c.h);
            r = {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
        }
        clip.push_back(r);
    }
    void pop_clip() { if (!clip.empty()) clip.pop_back(); }
    template <typename U> void image(std::uint32_t, const Rect &, const U &, Color, float) {}
    void bg(const char *name) { out += std::string("{\"t\":\"bg\",\"img\":\"") + name + "\"}\n"; }
    void push_transform(float s, float cx, float cy, float, float) { tf.push_back({s, cx, cy}); }
    void pop_transform() { if (!tf.empty()) tf.pop_back(); }
    static std::string jstr(std::string_view s)
    {
        std::string o = "\"";
        for (unsigned char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); } else if (c < 0x20) o += ' '; else o += static_cast<char>(c); }
        return o + "\"";
    }
    void rec_text(const std::string &font, std::string_view v, float x, float base, float size, Color c, Align a, float tracking, const std::vector<float> &xs = {})
    {
        char b[200];
        std::snprintf(b, sizeof b, ",\"f\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"s\":%.2f,\"al\":%d,\"tr\":%.2f", font.c_str(), X(x), Y(base), size * S(), static_cast<int>(a), tracking * S());
        std::string pos;
        if (!xs.empty()) { pos = ",\"xs\":["; for (std::size_t i = 0; i < xs.size(); ++i) { char t[24]; std::snprintf(t, sizeof t, "%s%.1f", i ? "," : "", X(xs[i])); pos += t; } pos += "]"; }
        out += head("text") + b + pos + ",\"str\":" + jstr(v) + ",\"c\":" + col(c) + "}\n";
    }
    void rec_miss(float x, float base, float size) { char b[128]; std::snprintf(b, sizeof b, ",\"x\":%.1f,\"y\":%.1f,\"s\":%.1f", X(x), Y(base), size * S()); out += head("miss") + b + "}\n"; }
    void rec_button(int b0, float x, float cy, float size) { char b[128]; std::snprintf(b, sizeof b, ",\"b\":%d,\"x\":%.1f,\"cy\":%.1f,\"s\":%.1f", b0, X(x), Y(cy), size * S()); out += head("btn") + b + "}\n"; }
};
struct Uv { float a = 0, b = 0, c = 1, d = 1; };
static const Uv kFullUv{};
} // namespace gfx
using Color = gfx::Color;
using Rect = gfx::Rect;
static const Color kWhite = Color::rgb(0xffffff);

// ---------------------------------------------------------------- ui (real metrics, recording text)
namespace ui {
struct FontMetrics
{
    std::string name;
    std::map<std::uint32_t, float> adv;   // at size 100
    static std::vector<std::uint32_t> cps(std::string_view s)
    {
        std::vector<std::uint32_t> v;
        for (std::size_t i = 0; i < s.size();)
        {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            std::uint32_t cp = c; int n = 1;
            if (c >= 0xF0) { cp = c & 7; n = 4; } else if (c >= 0xE0) { cp = c & 15; n = 3; } else if (c >= 0xC0) { cp = c & 31; n = 2; }
            for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 63);
            v.push_back(cp);
            i += n;
        }
        return v;
    }
    bool has_glyph(std::uint32_t cp) const { return adv.count(cp) > 0; }
    static std::uint32_t base_letter(std::uint32_t cp)
    {   // like pp_base_letter on the console: Latin-1 letters with an accent -> the letter
        static const char *up = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTs", *lo = "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
        if (cp >= 0xC0 && cp <= 0xDF) return static_cast<unsigned char>(up[cp - 0xC0]);
        if (cp >= 0xE0 && cp <= 0xFF) return static_cast<unsigned char>(lo[cp - 0xE0]);
        return cp;
    }
    std::uint32_t shown(std::uint32_t cp) const   // what the console draws for cp
    {
        if (has_glyph(cp)) return cp;
        const std::uint32_t b = base_letter(cp);
        if (b != cp && has_glyph(b)) return b;
        return '?';
    }
    float measure(std::string_view s, float size, float tracking = 0) const
    {
        float w = 0; int n = 0;
        for (auto cp : cps(s)) { const auto f = adv.find(shown(cp)); w += (f == adv.end() ? 0.0f : f->second) * size / 100.0f; ++n; }
        return w + (n > 1 ? tracking * (n - 1) : 0.0f);
    }
    std::vector<std::string> wrap(std::string_view s, float size, float width) const
    {
        std::vector<std::string> lines;
        std::string cur, word;
        auto flush_word = [&]() {
            if (word.empty()) return;
            const std::string cand = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && measure(cand, size) > width) { lines.push_back(cur); cur = word; }
            else cur = cand;
            word.clear();
        };
        for (char c : s) { if (c == ' ' || c == '\n') { flush_word(); if (c == '\n') { lines.push_back(cur); cur.clear(); } } else word += c; }
        flush_word();
        if (!cur.empty()) lines.push_back(cur);
        return lines;
    }
    std::string fit(std::string_view s0, float size, float width) const
    {
        std::string s(s0);
        while (!s.empty() && measure(s, size) > width) { s.pop_back(); while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back(); }
        return s;
    }
};
struct FontRef
{
    const FontMetrics *font = nullptr;
    std::uint32_t texture = 0;
    float measure(std::string_view t, float size, float tracking = 0.0f) const { return font->measure(t, size, tracking); }
};
struct Fonts { FontRef regular, semibold, display, mono, pixel, hand, title; };
inline float scaled_size(float s) { return s; }
inline std::string upper(std::string_view v) { std::string r(v); for (char &c : r) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A'); return r; }
inline std::string enc8(std::uint32_t cp)
{
    std::string o;
    if (cp < 0x80) o += static_cast<char>(cp);
    else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 63)); }
    else { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 63)); o += static_cast<char>(0x80 | (cp & 63)); }
    return o;
}
// what the console really draws: missing glyphs become the base letter or '?', the '?' ones are marked red
inline void rec_console_text(gfx::DrawList &list, const FontRef &f, std::string_view v, float x, float base, float size, gfx::Color c, gfx::Align a, float tracking)
{
    std::string out;
    std::vector<int> bad;
    int idx = 0;
    for (auto cp : FontMetrics::cps(v)) { const auto sh = f.font->shown(cp); if (sh == '?' && cp != '?') bad.push_back(idx); out += enc8(sh); ++idx; }
    {   // where the console puts each glyph: the .huifont advances (the preview draws every glyph there)
        const auto all = FontMetrics::cps(out);
        const float w = f.font->measure(out, size, tracking);
        float px = a == gfx::Align::left ? x : a == gfx::Align::center ? x - w / 2 : x - w;
        std::vector<float> xs;
        for (auto cp : all) { xs.push_back(px); const auto fa = f.font->adv.find(cp); px += (fa == f.font->adv.end() ? 0.0f : fa->second) * size / 100.0f + tracking; }
        list.rec_text(f.font->name, out, x, base, size, c, a, tracking, xs);
    }
    if (!bad.empty())
    {
        const float w = f.font->measure(out, size, tracking);
        const float x0 = a == gfx::Align::left ? x : a == gfx::Align::center ? x - w / 2 : x - w;
        const auto all = FontMetrics::cps(out);
        for (int b : bad)
        {
            std::string pre;
            for (int k = 0; k < b; ++k) pre += enc8(all[static_cast<std::size_t>(k)]);
            list.rec_miss(x0 + f.font->measure(pre, size, tracking), base, size);
        }
    }
}
inline float text(gfx::DrawList &list, const FontRef &f, std::string_view v, float x, float base, float size, gfx::Color c, gfx::Align a = gfx::Align::left, float tracking = 0.0f)
{
    rec_console_text(list, f, v, x, base, size, c, a, tracking);
    return f.font->measure(v, size, tracking);
}
inline float paragraph(gfx::DrawList &list, const FontRef &font, std::string_view value, float x, float y, float size, float width, float lh, gfx::Color color, int max_lines = 99, gfx::Align align = gfx::Align::left)
{
    const std::vector<std::string> lines = font.font->wrap(value, size, width);
    int drawn = 0;
    for (const std::string &line : lines)
    {
        const bool last = drawn + 1 == max_lines && lines.size() > static_cast<std::size_t>(max_lines);
        rec_console_text(list, font, last ? font.font->fit(line + " \xE2\x80\xA6", size, width) : line, x, y, size, color, align, 0);
        y += lh;
        if (++drawn >= max_lines) break;
    }
    return y;
}
enum class Button : std::uint8_t { none, cross, circle, square, triangle, l1, r1, l2, r2, options, left_stick, right_stick, dpad, touchpad };
struct Hint { Button button; const char *label; Button second = Button::none; };
struct GlyphStyle { static GlyphStyle dark() { return {}; } };
inline void draw_button(gfx::DrawList &list, const Fonts &, const GlyphStyle &, Button b, float x, float cy, float size) { list.rec_button(static_cast<int>(b), x, cy, size); }
inline float button_width(Button b, float size) { return b == Button::l1 || b == Button::r1 ? size * 1.45f : b == Button::l2 || b == Button::r2 ? size * 1.3f : b == Button::options ? size * 1.05f : b == Button::touchpad ? size * 1.6f : size; }
} // namespace ui

// ---------------------------------------------------------------- app stand-ins
namespace audio { enum class Cue { focus, open, error, back, select, modal_close, modal_open, toggle }; }
namespace app { struct Feedback { void play(audio::Cue, float) {} }; }
enum class Direction { none, left, right, up, down };
enum class Action { confirm, back, menu, north, west, page_prev, page_next, jump_prev, jump_next };
struct InputFrame { Direction nav = Direction::none; bool is_pressed(Action) const { return false; } };
enum class Page : std::uint8_t { home, files, games, gamedetail, shop, shopitem, streaming, settings, catalog, stremio, gallery, music, emulators, player, video, iptv, saves };
#include "stub/social.hpp"
namespace psplay {
namespace ms { namespace alink { inline std::string human_size(long long b) { char t[32]; if (b >= (1LL << 30)) std::snprintf(t, sizeof t, "%.1f GB", b / 1073741824.0); else std::snprintf(t, sizeof t, "%lld MB", b >> 20); std::string s = t; for (char &c : s) if (c == '.') c = ','; return s; } } }
namespace bp { struct AdbService { std::string ip, instance; int port = 0; bool pairing = false; }; }
struct CoverCache { static CoverCache &get() { static CoverCache c; return c; } std::uint32_t texture(const std::string &) { return 0; } };
}

struct PsPlayFake
{
    struct Ctx { ui::Fonts fonts; } context_;
    float clock_ = 100.0f;
    Page page_ = Page::catalog;
    bool page_ate_back_ = false;
    std::string kbd_title_, ms_note_;
    struct BpItem { std::string label, sub, action; };
    mutable std::mutex bp_mx_;
    bool sb_status_ok_ = true;
    psplay::social::Status sb_status_;
    static const char *T(const char *, const char *it) { return it; }
    int bp_kind() const { return 1; }
    void kbd_open(int, app::Feedback &, const std::string & = std::string()) {}
    void bp_exec(const BpItem &, app::Feedback &) {}
    void bp_note(gfx::DrawList &) const {}
    void bp_menu_draw(gfx::DrawList &) const {}
    // Android Link state (the real members' names and types)
    std::string ab_model_, ab_batt_, ab_free_, ab_filter_, ab_size_req_;
    std::set<std::string> ab_mapped_, ab_touch_;
    std::map<std::string, std::pair<long long, long long>> ab_size_;
    std::vector<std::pair<std::string, long long>> ab_apks_;
    int ab_tab_ = 0, ab_sel_ = 0, ab_zone_ = 0, ab_btn_ = 0, ab_card_ = 0, ab_asel_ = 0;
    float ab_sel_t_ = 0;
    std::atomic<bool> ab_loaded_{true}, ab_sizing_{false}, ap_scanning_{false}, ap_busy_{false};
    std::atomic<int> ab_busy_{0};
    std::vector<std::string> ab_list_;
    std::map<std::string, std::string> ab_names_;
    std::string ap_status_, ap_ip_, ap_port_, ap_code_ = "000000";
    bool ap_good_ = false, kbd_secret_ = false;
    std::vector<psplay::bp::AdbService> ap_found_;
    int ap_step_ = 0, ap_cport_ = 0, ap_zone_ = 0, ap_box_ = 0, ap_btn_ = 0;
    std::atomic<long long> alink_pv_{-1};
    std::atomic<int> mc_state_{0};
    mutable std::mutex mc_mx_;
    std::string mc_peer_, mc_seen_, mc_err_;
    float mc_seen_t_ = -1000.0f;
    bool mc_sheet_ = false;
    int alink_mode_ = 0;
    int ab_vtab() const { return ab_tab_ == 3 ? 0 : ab_tab_; }
    std::vector<std::string> ab_apps() const { return ab_list_; }
    std::string ab_name(const std::string &p) const { auto f = ab_names_.find(p); return f == ab_names_.end() ? p : f->second; }
    std::string ab_icon(const std::string &) const { return std::string(); }
    std::string ab_when(long long t) const { return t > 0 ? (std::time(nullptr) - t < 86400 ? "Oggi" : std::time(nullptr) - t < 172800 ? "Ieri" : "08/11") : ""; }
    static std::string ab_dur(long long s) { char t[32]; if (s >= 3600) std::snprintf(t, sizeof t, "%lld h %lld min", s / 3600, (s % 3600) / 60); else std::snprintf(t, sizeof t, "%lld min", s / 60); return t; }
    void ab_load_size(const std::string &) {}
    void ab_options(const std::string &, app::Feedback &) {}
    void bp_tab_step(int, int, app::Feedback &) {}
    void alink_open(const std::string &, app::Feedback &) {}
    void bp_check(gfx::DrawList &list, float x, float y, Color c) const { list.line(x, y - 9, x + 6, y - 3, 3.0f, c); list.line(x + 6, y - 3, x + 17, y - 17, 3.0f, c); }
#include "bp_funcs.inc"
#include "notif.inc"
    void bp_avatar(gfx::DrawList &list, float cx, float cy, float r, const std::string &name, const std::string &, bool dot) const
    {   // as the app draws it without a photo
        const Color c = bp_hue(name);
        list.circle(cx, cy, r, c);
        list.circle(cx - r * 0.18f, cy - r * 0.22f, r * 0.62f, gfx::mix(c, kWhite, 0.25f).with_alpha(0.35f));
        ui::text(list, context_.fonts.semibold, bp_initials(name), cx, cy + r * 0.25f, r * 0.7f, kWhite, gfx::Align::center);
        if (dot)
        {
            list.circle(cx + r * 0.72f, cy + r * 0.72f, r * 0.30f, Color::rgb(0x06070c));
            list.circle(cx + r * 0.72f, cy + r * 0.72f, r * 0.21f, Color::rgb(0x3ddc84));
        }
    }
#include "psplay_social_c.inc"
#include "psplay_alink_b.inc"
};

// ---------------------------------------------------------------- scenes
static std::map<std::string, ui::FontMetrics> g_metrics;
static void load_metrics()
{
    FILE *f = std::fopen("metrics_hui.txt", "r");
    char name[32]; unsigned cp; float w;
    while (std::fscanf(f, "%31s %u %f", name, &cp, &w) == 3) { g_metrics[name].name = name; g_metrics[name].adv[cp] = w; }
    std::fclose(f);
}
namespace S = psplay::social;
static std::string iso(int days_from_now)
{
    const std::time_t t = std::time(nullptr) + static_cast<std::time_t>(days_from_now) * 86400;
    char b[40]; std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S+00:00", std::gmtime(&t)); return b;
}
static std::string ago_iso(int minutes)
{
    const std::time_t t = std::time(nullptr) - minutes * 60;
    char b[40]; std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S+00:00", std::gmtime(&t)); return b;
}
static void fill(PsPlayFake &p)
{
    p.context_.fonts.regular.font = &g_metrics["regular"];
    p.context_.fonts.semibold.font = &g_metrics["semibold"];
    p.context_.fonts.display.font = &g_metrics["display"];
    p.context_.fonts.title.font = &g_metrics["title"];
    p.context_.fonts.mono = p.context_.fonts.regular; p.context_.fonts.pixel = p.context_.fonts.regular; p.context_.fonts.hand = p.context_.fonts.regular;
    S::cur().username = "InsideMatrixDev";
    S::cur().user_id = "me";
    p.sc_loaded_c_ = true;
    p.sc_lobby_ = {{"u1", "NeoKaze", "gioca a Okami (PS2)", "", 0, true}, {"u2", "LunaPixel", "in Retro Club PS2", "", 0, true},
                   {"u3", "Rikko_88", "ascolta musica", "", 0, true}, {"u4", "VoltRunner", "guarda Stremio", "", 0, true},
                   {"u5", "MizuDev", "in Homebrew Lab", "", 0, true}, {"u6", "Saetta_IT", "", "In pausa caffe'", 0, true},
                   {"u7", "Kappa92", "", "", 0, false}, {"u8", "Orbis_Fan", "", "", 0, false}};
    auto chat = [](std::string gid, std::string name, bool global, bool dm, bool priv, int online, int members, int unread, std::string faces) {
        PsPlayFake::ScChat c; c.gid = gid; c.name = name; c.global = global; c.dm = dm; c.priv = priv; c.online = online; c.members = members; c.unread = unread; c.faces = faces;
        if (dm) c.dm_uid = "u2";
        return c;
    };
    p.sc_chats_ = {chat("", "Tutti su PS Play", true, false, false, 86, 1248, 12, ""), chat("g1", "Homebrew Lab", false, false, true, 7, 24, 3, "NeoKaze,MizuDev,LunaPixel"),
                   chat("g2", "Retro Club PS2", false, false, false, 19, 312, 0, "LunaPixel,VoltRunner,Rikko_88"), chat("g3", "Cinema stasera", false, false, true, 3, 8, 0, "Saetta_IT,Rikko_88"),
                   chat("d1", "LunaPixel", false, true, true, 1, 2, 1, "")};
    p.sc_chats_[1].role = "owner";
    p.sc_unread_ = {{"notifications", 4}, {"requests", 2}};
    p.sc_disc_ = {{"r1", "Aiuto PS Play", "Domande su installazione, HEN, build e log", "help", "", "", "", false, false, 420, 22},
                  {"r2", "PS2 Classics -> PKG", "Emulatori, configurazioni e giochi che funzionano", "retro", "", "", "", false, false, 88, 6},
                  {"r3", "Temi XMB", "Temi, sfondi e icone per PS Play", "other", "", "", "", false, false, 140, 4},
                  {"g2", "Retro Club PS2", "Serate retro e tornei", "retro", "", "", "", false, true, 312, 19},
                  {"r5", "Musica e playlist", "Playlist condivise e scoperte", "music", "", "", "", false, false, 95, 5},
                  {"r6", "Salvataggi al 100%", "Solo salvataggi completi, verificati", "other", "", "", "", false, false, 203, 9}};
    S::RMsg m;
    auto msg = [](long long id, std::string uid, std::string user, std::string body, int min_ago) { S::RMsg x; x.id = id; x.uid = uid; x.user = user; x.body = body; x.at = ago_iso(min_ago); return x; };
    p.sc_msgs_ = {msg(1, "u1", "NeoKaze", "Provata la build 95: il convertitore PS2 -> PKG funziona con Okami, si installa al primo colpo.", 9),
                  msg(2, "u2", "LunaPixel", "Anche con i CHD? Ho tutta la collezione compressa cosi'.", 7),
                  msg(3, "me", "InsideMatrixDev", "Si', i CHD vengono letti direttamente. @LunaPixel se qualcosa non va mandami il log.", 6),
                  msg(4, "u3", "Rikko_88", "Ho compresso God of War II con l'LZ4: da 4,1 a 2,6 GB e parte uguale.", 4),
                  msg(5, "u1", "NeoKaze", "Ecco il mio salvataggio di GT4, prendetelo prima della serata:", 2),
                  msg(6, "u4", "VoltRunner", "Stasera alle 22 serata Retro Club, chi c'e'?", 1)};
    p.sc_msgs_[0].reactions = "heart:4,star:2"; p.sc_msgs_[0].mine = "heart";
    p.sc_msgs_[1].reply_to = 1; p.sc_msgs_[1].reply_user = "NeoKaze"; p.sc_msgs_[1].reply_body = "Provata la build 95: il convertitore PS2 -> PKG funziona con Okami";
    p.sc_msgs_[4].share_id = "s1"; p.sc_msgs_[4].share_kind = "save"; p.sc_msgs_[4].share_title = "SLES50000 Gran Turismo 4"; p.sc_msgs_[4].share_size = 1200000;
    p.sc_msgs_gid_ = "g1";
    auto file = [](std::string id, std::string kind, std::string title, std::string tid, long long size, std::string who, int dl, int exp_days, bool pinned) {
        S::RFile f; f.id = id; f.kind = kind; f.title = title; f.title_id = tid; f.size = size; f.owner_name = who; f.downloads = dl; f.pinned = pinned;
        f.expires = pinned ? std::string() : iso(exp_days); return f;
    };
    p.sc_files_ = {file("f1", "save", "Gran Turismo 4", "SLES50000", 1200000, "NeoKaze", 14, 0, true), file("f2", "theme", "XMB Onde", "", 2800000, "MizuDev", 31, 0, true),
                   file("f3", "cheats", "Okami", "SLES54439", 18000, "LunaPixel", 9, 21, false), file("f4", "screenshot", "Okami in 4K", "", 640000, "Rikko_88", 3, 29, false),
                   file("f5", "settings", "Preset video PS2 nitido", "", 6000, "VoltRunner", 12, 17, false), file("f6", "save", "Burnout 3", "SLES52584", 210000, "Saetta_IT", 2, 3, false)};
    p.sc_allow_.room_bytes = 18400000; p.sc_allow_.room_bytes_max = 50 << 20; p.sc_allow_.pins = 2; p.sc_allow_.pins_max = 5;
    p.sc_allow_.day_files = 3; p.sc_allow_.day_files_max = 10; p.sc_allow_.day_bytes = 6100000; p.sc_allow_.day_bytes_max = 20 << 20;
    p.sc_allow_.max_file = 4 << 20; p.sc_allow_.ttl_days = 30; p.sc_allow_.can = true; p.sc_allow_.wait_s = 102; p.sc_allow_at_ = PsPlayFake::sc_now();
    auto mem = [](std::string id, std::string name, std::string role, bool on, std::string act, std::string muted) { S::Member x; x.id = id; x.name = name; x.role = role; x.online = on; x.activity = act; x.muted_until = muted; return x; };
    p.sc_members_ = {mem("u1", "NeoKaze", "owner", true, "gioca a Okami (PS2)", ""), mem("u5", "MizuDev", "admin", true, "in Homebrew Lab", ""), mem("u2", "LunaPixel", "mod", true, "in Retro Club PS2", ""),
                     mem("me", "InsideMatrixDev", "admin", true, "nel Social", ""), mem("u3", "Rikko_88", "member", true, "ascolta musica", ""), mem("u7", "Kappa92", "member", false, "", iso(0)),
                     mem("u6", "Saetta_IT", "member", true, "", ""), mem("u8", "Orbis_Fan", "member", false, "", "")};
    p.sc_info_.id = "g1"; p.sc_info_.name = "Homebrew Lab"; p.sc_info_.desc = "Sviluppo e prove delle build di PS Play"; p.sc_info_.priv = true; p.sc_info_.category = "homebrew";
    p.sc_info_.share_policy = "members3d"; p.sc_info_.slow = 10; p.sc_info_.code = "hbl7q4kz2m"; p.sc_info_.my_role = "admin"; p.sc_info_.members = 24; p.sc_info_.online = 7;
    p.sc_info_.files = 6; p.sc_info_.pins = 2; p.sc_info_.files_bytes = 18400000; p.sc_info_.owner_name = "NeoKaze"; p.sc_info_.created = "2026-10-14T10:00:00";
    p.sc_info_.pinned_id = 99; p.sc_info_.pinned_user = "NeoKaze"; p.sc_info_.pinned_body = "Prima di importare un salvataggio fate un backup: PS Play lo fa da solo, ma controllate.";
    p.sc_info_gid_ = "g1";
    auto notif = [](long long id, std::string kind, std::string actor, std::string group, std::string body, int min_ago, bool read) {
        S::Notif n; n.id = id; n.kind = kind; n.actor = "x" + actor; n.actor_name = actor; n.group_name = group; n.group_id = group.empty() ? "" : "g1"; n.body = body; n.when = ago_iso(min_ago); n.read = read; return n;
    };
    p.sc_notifs_ = {notif(9, "friend_request", "Saetta_IT", "", "", 3, false), notif(8, "mention", "NeoKaze", "Homebrew Lab", "@InsideMatrixDev il PKG di Okami parte al primo colpo", 8, false),
                    notif(7, "room_invite", "VoltRunner", "Cinema insieme", "Cinema insieme", 60, false), notif(6, "reply", "LunaPixel", "Homebrew Lab", "Grazie, provo stasera!", 95, true),
                    notif(5, "share_expiring", "", "Homebrew Lab", "Burnout 3", 1440, true), notif(4, "like", "Rikko_88", "", "", 2000, true)};
    auto post = [](long long id, std::string name, std::string body, int likes, int com, bool liked, int min_ago) { S::Post x; x.id = id; x.name = name; x.uid = "x" + name; x.body = body; x.likes = likes; x.comments = com; x.liked = liked; x.when = ago_iso(min_ago); return x; };
    p.sc_posts_ = {post(1, "LunaPixel", "Ho condiviso il mio salvataggio di Gran Turismo 4: tutte le patenti d'oro, garage completo. Lo trovate in Homebrew Lab.", 32, 8, true, 120),
                   post(2, "MizuDev", "Nuovo tema XMB nello Shop: onde blu come su PS3, con le icone del set chiaro.", 54, 12, false, 300),
                   post(3, "Retro Club PS2", "Torneo di Burnout 3 sabato alle 21. Iscrizioni nella chat del gruppo.", 21, 15, false, 1500)};
    auto per = [](std::string id, std::string name, std::string state, bool on) { S::Person x; x.id = id; x.name = name; x.state = state; x.online = on; return x; };
    p.sc_people_ = {per("u6", "Saetta_IT", "request", true), per("u8", "Orbis_Fan", "request", false), per("u1", "NeoKaze", "friend", true), per("u2", "LunaPixel", "friend", true),
                    per("u3", "Rikko_88", "friend", true), per("u4", "VoltRunner", "friend", true), per("u7", "Kappa92", "friend", false), per("u9", "Nebbia_77", "sent", false)};
    p.sc_sugg_ = {{"u5", "MizuDev", 0, true, 2}, {"u10", "Pixel_Rocco", 0, false, 1}};
    p.sc_blocks_ = {{"b1", "Spammer99", ""}, {"b2", "Troll_X", ""}, {"b3", "Bot_Promo", ""}};
    p.sc_prefs_.status = "Preparo la build 97"; p.sc_prefs_.bio = "Sviluppo PS Play. Scrivetemi per bug e idee."; p.sc_prefs_.friend_req = "rooms"; p.sc_prefs_.show_activity = true; p.sc_prefs_.created = "2026-10-03T10:00:00";
    p.sc_me_.name = "InsideMatrixDev"; p.sc_me_.friends = 28; p.sc_me_.rooms = 3; p.sc_me_.founded = 1; p.sc_me_.messages = 412; p.sc_me_.shares = 6; p.sc_me_.joined = "2026-10-03T10:00:00";
    p.sc_other_.id = "u2"; p.sc_other_.name = "LunaPixel"; p.sc_other_.online = true; p.sc_other_.activity = "in Retro Club PS2"; p.sc_other_.bio = "Collezionista di salvataggi al 100%. Retro Club il sabato sera.";
    p.sc_other_.friends = 41; p.sc_other_.rooms = 5; p.sc_other_.messages = 1290; p.sc_other_.shares = 17; p.sc_other_.is_friend = true;
    p.sc_cands_ = {{"SLES54439  \xC2\xB7  SAVEDATA00", "Salvataggio esportato (decrittato)", "", "SLES54439", "SAVEDATA00", true, 3200000},
                   {"SCES54164  \xC2\xB7  GOW2-SLOT2", "Salvataggio esportato (decrittato)", "", "SCES54164", "GOW2-SLOT2", true, 38000000},
                   {"SLES50000  \xC2\xB7  GT4-SLOT1", "Salvataggio esportato (decrittato)", "", "SLES50000", "GT4-SLOT1", true, 1200000},
                   {"SLES52584  \xC2\xB7  BURNOUT3", "Salvataggio esportato (decrittato)", "", "SLES52584", "BURNOUT3", true, 210000}};
}
static void scene_custom(const char *name, std::function<std::string(PsPlayFake &)> setup);
static void scene(const char *name, std::function<void(PsPlayFake &)> setup) { scene_custom(name, [&](PsPlayFake &p) { setup(p); return std::string(); }); }
static void scene_custom(const char *name, std::function<std::string(PsPlayFake &)> setup)
{
    PsPlayFake p;
    fill(p);
    const std::string custom = setup(p);
    gfx::DrawList list;
    if (!custom.empty()) list.out = custom;
    else p.sc_draw(list);
    std::vector<ui::Hint> h;
    if (custom.empty()) p.sc_hints(h);
    std::string hints = "{\"t\":\"hints\",\"items\":[";
    for (std::size_t i = 0; i < h.size(); ++i)
        hints += std::string(i ? "," : "") + "[" + std::to_string(static_cast<int>(h[i].button)) + "," + std::to_string(static_cast<int>(h[i].second)) + "," + gfx::DrawList::jstr(h[i].label) + "]";
    list.out += hints + "]}\n";
    FILE *f = std::fopen((std::string("scenes/") + name + ".jsonl").c_str(), "w");
    std::fwrite(list.out.data(), 1, list.out.size(), f);
    std::fclose(f);
    std::printf("%-22s %zu primitives\n", name, static_cast<std::size_t>(std::count(list.out.begin(), list.out.end(), '\n')));
}
int main()
{
    load_metrics();
    ::mkdir("scenes", 0777);
    using P = PsPlayFake;
    scene("01_lobby", [](P &p) { p.sc_sec_ = P::kScLobby; p.sc_zone_ = 0; p.sc_fsel_ = 1; });
    scene("02_lobby_rooms", [](P &p) { p.sc_sec_ = P::kScLobby; p.sc_zone_ = 1; p.sc_lrsel_ = 1; });
    scene("03_stanze", [](P &p) { p.sc_sec_ = P::kScRooms; p.sc_zone_ = 1; p.sc_dsel_ = 1; });
    scene("04_stanza_chat", [](P &p) { p.sc_sec_ = P::kScRooms; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[1]; p.sc_tab_ = P::kScChat; p.sc_msel_ = 1; });
    scene("05_stanza_file", [](P &p) { p.sc_sec_ = P::kScRooms; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[1]; p.sc_tab_ = P::kScFiles; p.sc_filesel_ = 0; p.sc_allow_.wait_s = 0; });
    scene("06_condividi", [](P &p) { p.sc_sec_ = P::kScRooms; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[1]; p.sc_tab_ = P::kScFiles; p.sc_share_ = true; p.sc_share_sel_ = 0; });
    scene("07_stanza_membri_menu", [](P &p) {
        p.sc_sec_ = P::kScRooms; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[1]; p.sc_tab_ = P::kScMembers; p.sc_memsel_ = 4;
        p.sc_menu_ = true; p.sc_menu_title_ = "Rikko_88"; p.sc_menu_items_ = p.sc_member_menu(p.sc_members_[4]); p.sc_menu_sel_ = 2;
    });
    scene("08_stanza_info", [](P &p) { p.sc_sec_ = P::kScRooms; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[1]; p.sc_tab_ = P::kScInfo; p.sc_infosel_ = 5; });
    scene("09_novita", [](P &p) { p.sc_sec_ = P::kScNews; p.sc_zone_ = 0; p.sc_nsel_ = 0; });
    scene("10_amici", [](P &p) { p.sc_sec_ = P::kScFriends; p.sc_zone_ = 0; p.sc_flsel_ = 1; });
    scene("11_profilo", [](P &p) { p.sc_sec_ = P::kScProfile; p.sc_prsel_ = 3; });
    scene("12_scheda_amico", [](P &p) { p.sc_sec_ = P::kScFriends; p.sc_zone_ = 0; p.sc_flsel_ = 4; p.sc_card_open_ = true; });
    scene("13_chat_globale", [](P &p) { p.sc_sec_ = P::kScLobby; p.sc_room_open_ = true; p.sc_room_ = p.sc_chats_[0]; p.sc_tab_ = P::kScChat; p.sc_msel_ = 0; p.sc_msgs_gid_ = "global"; });
    auto alink = [](P &p) {
        p.ab_model_ = "Galaxy S24"; p.ab_batt_ = "82%"; p.ab_free_ = "41 GB";
        const char *pk[][2] = {{"com.chucklefish.stardewvalley", "Stardew Valley"}, {"com.playdigious.deadcells.mobile", "Dead Cells"}, {"com.noodlecake.altosodyssey", "Alto's Odyssey"},
                               {"com.mojang.minecraftpe", "Minecraft"}, {"com.gameloft.android.ANMP.GloftA9HM", "Asphalt 9"}, {"com.ustwo.monumentvalley2", "Monument Valley 2"},
                               {"com.supercell.brawlstars", "Brawl Stars"}, {"com.innersloth.spacemafia", "Among Us"}, {"com.ea.game.pvzfree_row", "Plants vs. Zombies"},
                               {"com.mediocre.smashhit", "Smash Hit"}, {"com.rovio.baba", "Angry Birds 2"}, {"com.kiloo.subwaysurf", "Subway Surfers"}};
        for (auto &x : pk) { p.ab_list_.push_back(x[0]); p.ab_names_[x[0]] = x[1]; }
        p.ab_size_[pk[0][0]] = {640LL << 20, 0}; p.ab_mapped_.insert(pk[0][0]);
        p.ab_hist_ = {{pk[0][0], std::time(nullptr) - 86400, 4320, 2}, {pk[1][0], std::time(nullptr) - 3 * 86400, 2400, 1}, {pk[2][0], std::time(nullptr) - 7 * 86400, 1500, 0}};
    };
    scene_custom("20_alink_collega", [&](P &p) { alink(p); p.ap_found_ = {{"192.168.1.42", "adb-R5CX", 37115, true}, {"192.168.1.42", "adb-R5CX", 41893, false}}; p.ap_ip_ = "192.168.1.42"; p.ap_port_ = "37115"; p.ap_cport_ = 41893; p.ap_code_ = "482900"; p.ap_zone_ = 2; p.ap_box_ = 3; gfx::DrawList l; p.ap_draw_b(l, false); return l.out; });
    scene_custom("21_alink_collega2", [&](P &p) { alink(p); p.ap_step_ = 1; p.ap_found_ = {{"192.168.1.42", "adb-R5CX", 41893, false}}; p.ap_ip_ = "192.168.1.42"; p.ap_port_ = "41893"; p.ap_cport_ = 41893; p.ap_zone_ = 3; p.ap_btn_ = 0; gfx::DrawList l; p.ap_draw_b(l, false); return l.out; });
    scene_custom("22_alink_libreria", [&](P &p) { alink(p); p.ab_zone_ = 0; p.ab_sel_ = 0; gfx::DrawList l; p.ab_draw_b(l); return l.out; });
    scene_custom("23_alink_libreria_storia", [&](P &p) { alink(p); p.ab_zone_ = 2; p.ab_card_ = 1; p.ab_sel_ = 5; gfx::DrawList l; p.ab_draw_b(l); return l.out; });
    scene_custom("24_alink_sessione", [&](P &p) { alink(p); p.alink_mode_ = 2; gfx::DrawList l; l.bg("game_bg.png"); p.alink_pv_ = 3000; p.al_fps_pv_ = 2880; p.al_fps_t_ = 98.0f;
        p.al_session_hud(l, 1.0f, "I tasti posizionati toccano i loro punti  \xC2\xB7  touchpad: modifica la mappatura"); return l.out; });
    scene_custom("25_alink_miracast", [&](P &p) { alink(p); p.mc_state_ = 1; p.mc_seen_ = "192.168.12.115"; p.mc_seen_t_ = p.clock_ - 5; gfx::DrawList l; p.ab_draw_b(l); p.al_mc_draw(l); return l.out; });
    return 0;
}
