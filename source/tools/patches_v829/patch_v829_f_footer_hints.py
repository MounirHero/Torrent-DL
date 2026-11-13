# v8.29 (f): button hints in the footer
#  - Pages wrote their hint line under the title (y 258/250): Settings, Services, Torrent,
#    Bluetooth, PKG, Payloads, Recent, DLNA, Emulators, Stremio... They now hand it to the footer
#    bar (footer_hint), which draws it right after the button plate at the bottom of the screen.
#    Hint lines inside dialog cards stay in their card.
#  - Button icons drawn inside buttons are removed where the footer already says the same thing:
#    Shop item (Download pill, the Triangle + "Favourite" under the heart, the retry pill) and the
#    home "Press to open the section" pill.
#  - Game page footer: Square Play and Cross Open (it only said Back).
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) mid-page hint lines -> footer_hint(text)
def split_args(a):
    args, d, cur, q = [], 0, '', False
    i = 0
    while i < len(a):
        ch = a[i]
        if q:
            cur += ch
            if ch == '\\': cur += a[i + 1]; i += 1
            elif ch == '"': q = False
        else:
            if ch == '"': q = True
            if ch in '([{': d += 1
            if ch in ')]}': d -= 1
            if ch == ',' and d == 0: args.append(cur); cur = ''
            else: cur += ch
        i += 1
    args.append(cur)
    return args
out, pos, moved = [], 0, 0
for m in re.finditer(r'draw_hint_line\(', s):
    i = m.end(); d = 1; q = False
    while d:
        ch = s[i]
        if q:
            if ch == '\\': i += 1
            elif ch == '"': q = False
        else:
            if ch == '"': q = True
            elif ch == '(': d += 1
            elif ch == ')': d -= 1
        i += 1
    args = split_args(s[m.end():i - 1])
    if len(args) >= 5 and args[4].strip() in ('258', '250'):
        out.append(s[pos:m.start()]); out.append('footer_hint(' + args[2].strip() + ')'); pos = i; moved += 1
out.append(s[pos:]); s = ''.join(out)
assert moved == 11, moved  # 10 at y 258 + Payloads at y 250

# footer bar: draw the page hint after the button plate
s = rep(s, '''            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), h.data(), n, kMargin, false, lay);
            used = plate.x + plate.w;
        }''', '''            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), h.data(), n, kMargin, false, lay);
            used = plate.x + plate.w;
        }
        if (!footer_hint_.empty()) // v8.29: the page's hint line lives in the footer
        {
            const float hx = used + 30.0f;
            draw_hint_line(list, fonts.regular, footer_hint_.c_str(), hx, lay.cy + 7.0f, 19.0f,
                           kWhite.with_alpha(0.62f));
            used = hx + fonts.regular.measure(footer_hint_.c_str(), 19.0f) + 40.0f;
            footer_hint_.clear();
        }''')
s = rep(s, '''    void draw_hints(gfx::DrawList &list) const
    {''', '''    mutable std::string footer_hint_; // v8.29: set by the page while drawing, shown by draw_hints
    void footer_hint(const char *t) const { footer_hint_ = t ? t : ""; }
    void footer_hint(const std::string &t) const { footer_hint_ = t; }
    void draw_hints(gfx::DrawList &list) const
    {''')

# 2) redundant icons inside buttons
s = rep(s, '''            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::cross,
                            b.x + 34, b.cy(), 28);
            const char *act = item.url.rfind("set:", 0) == 0 ? T("Info", "Info")''', '''            const char *act = item.url.rfind("set:", 0) == 0 ? T("Info", "Info")''')
s = rep(s, '''            ui::draw_button(list, fonts, ui::GlyphStyle::light(), ui::Button::triangle, hx, hy + 52, 20);
            ui::text(list, fonts.regular, fav ? T("Favourite", "Preferito") : T("Add", "Aggiungi"),
                     hx, hy + 76, 16, kWhite.with_alpha(0.5f), gfx::Align::center);''', '''            // v8.29: Triangle / Favourite is in the footer''')
s = rep(s, '''            ui::draw_button(list, fonts, ui::GlyphStyle::light(), ui::Button::cross, x + 34, 812 + 32, 26);
            const std::string et = std::string(T("Failed: ", "Fallito: ")) + dl_err + T("  \\xC2\\xB7  retry", "  \\xC2\\xB7  riprova");
            const std::string ef = fonts.semibold.font ? fonts.semibold.font->fit(et, 22, 600) : et;
            ui::text(list, fonts.semibold, ef.c_str(), x + 72, 812 + 40, 22, Color::rgb(0xff8a80));''', '''            const std::string et = std::string(T("Failed: ", "Fallito: ")) + dl_err + T("  \\xC2\\xB7  X retries", "  \\xC2\\xB7  X riprova");
            const std::string ef = fonts.semibold.font ? fonts.semibold.font->fit(et, 22, 640) : et;
            ui::text(list, fonts.semibold, ef.c_str(), x + 32, 812 + 40, 22, Color::rgb(0xff8a80));''')
s = rep(s, '''        const Rect b{300, 730, 380, 46};
        list.rounded_rect(b, 23, acc.with_alpha(0.14f));
        list.bordered_rect(b, 23, Color::rgb(0x000000, 0.0f), 1.2f, acc.with_alpha(0.5f));
        ui::draw_button(list, fonts, ui::GlyphStyle::light(), ui::Button::cross, b.x + 20,
                        b.cy(), 24);
        ui::text(list, fonts.semibold, T("Press to open the section", "Premi per aprire la sezione"), b.x + 56, b.cy() + 8,
                 18, acc);''', '''        // v8.29: "Press to open the section" removed - the footer already says X Open''')

# 3) game page footer
s = rep(s, '''        default:
            break;
        }
        add(B::circle, T("Back", "Indietro"));''', '''        default:
            break;
        }
        if (page_ == Page::gamedetail && gd_view_ == 0) // v8.29: the game page said only Back
        {
            add(B::square, T("Play", "Gioca"));
            add(B::cross, T("Open", "Apri"));
        }
        add(B::circle, T("Back", "Indietro"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v829_f_footer_hints: ok (%d hint lines moved to the footer)' % moved)
