# v8.02 (f): hint con le icone dei tasti in tutti i dialoghi (non solo nelle notifiche)
# Nuovo draw_hint_line(): stessa firma di ui::text, ma interpreta la frase "Tasto: azione · ..."
# e disegna l'icona reale del tasto seguita dall'etichetta. I pezzi non riconosciuti restano
# testo (le frasi normali non si rompono). Tutte le ui::text il cui testo inglese e' un hint
# con i tasti (Cross/Circle/Square/Triangle/Options/L1/R1/R2/...) passano da qui:
# tastiera, player, opzioni video, custodie, Stremio, picker, conferme, ecc.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

helper = r'''    // v8.02: riga di hint con le icone dei tasti. Stessa firma di ui::text.
    static bool hint_key(const std::string &k, ui::Button &b1, ui::Button &b2)
    {
        b2 = ui::Button::none;
        static const struct { const char *n; ui::Button a, b; } kMap[] = {
            {"X", ui::Button::cross, ui::Button::none}, {"Cross", ui::Button::cross, ui::Button::none},
            {"Croce", ui::Button::cross, ui::Button::none}, {"O", ui::Button::circle, ui::Button::none},
            {"Circle", ui::Button::circle, ui::Button::none}, {"Cerchio", ui::Button::circle, ui::Button::none},
            {"Square", ui::Button::square, ui::Button::none}, {"Quadrato", ui::Button::square, ui::Button::none},
            {"Triangle", ui::Button::triangle, ui::Button::none}, {"Triangolo", ui::Button::triangle, ui::Button::none},
            {"Options", ui::Button::options, ui::Button::none}, {"L1", ui::Button::l1, ui::Button::none},
            {"R1", ui::Button::r1, ui::Button::none}, {"L2", ui::Button::l2, ui::Button::none},
            {"R2", ui::Button::r2, ui::Button::none}, {"R3", ui::Button::right_stick, ui::Button::none},
            {"L3", ui::Button::left_stick, ui::Button::none}, {"Touchpad", ui::Button::touchpad, ui::Button::none},
            {"L1/R1", ui::Button::l1, ui::Button::r1}, {"L2/R2", ui::Button::l2, ui::Button::r2},
            {"Up/Down", ui::Button::dpad, ui::Button::none}, {"Left/Right", ui::Button::dpad, ui::Button::none},
            {"Su/Gi\xc3\xb9", ui::Button::dpad, ui::Button::none}, {"Sx/Dx", ui::Button::dpad, ui::Button::none},
            {"D-pad", ui::Button::dpad, ui::Button::none}, {"</>", ui::Button::dpad, ui::Button::none}};
        for (const auto &m : kMap)
            if (k == m.n) { b1 = m.a; b2 = m.b; return true; }
        return false;
    }
    void draw_hint_line(gfx::DrawList &list, const ui::FontRef &font, const char *text, float x, float y,
                        float size, Color col, gfx::Align al = gfx::Align::left, float = 0.0f) const
    {
        struct Seg { ui::Button a = ui::Button::none, b = ui::Button::none; std::string label; };
        std::vector<Seg> segs;
        std::string t = text ? text : "";
        // separatore: punto centrale (\xc2\xb7)
        std::size_t p = 0;
        while (p <= t.size())
        {
            std::size_t q = t.find("\xc2\xb7", p);
            std::string part = t.substr(p, q == std::string::npos ? std::string::npos : q - p);
            while (!part.empty() && part.front() == ' ') part.erase(part.begin());
            while (!part.empty() && part.back() == ' ') part.pop_back();
            if (!part.empty())
            {
                Seg sg;
                const std::size_t c = part.find(':');
                ui::Button a, b;
                std::string key = c == std::string::npos ? std::string() : part.substr(0, c);
                // "Circle/Touchpad: chiudi" -> prima chiave riconosciuta
                std::string k1 = key, k2;
                if (key.find('/') != std::string::npos && !hint_key(key, a, b))
                { k1 = key.substr(0, key.find('/')); k2 = key.substr(key.find('/') + 1); }
                if (c != std::string::npos && hint_key(k1, a, b))
                {
                    sg.a = a; sg.b = b;
                    ui::Button a2, b2;
                    if (!k2.empty() && hint_key(k2, a2, b2) && sg.b == ui::Button::none) sg.b = a2;
                    sg.label = part.substr(c + 1);
                    while (!sg.label.empty() && sg.label.front() == ' ') sg.label.erase(sg.label.begin());
                }
                else
                    sg.label = part;
                segs.push_back(sg);
            }
            if (q == std::string::npos) break;
            p = q + 2;
        }
        const float ic = size * 1.15f, gap = size * 0.4f, sep = size * 1.3f;
        auto seg_w = [&](const Seg &sg) {
            float w = font.measure(sg.label.c_str(), size);
            if (sg.a != ui::Button::none) w += ic + gap;
            if (sg.b != ui::Button::none) w += ic + gap * 0.5f;
            return w;
        };
        float tw = 0.0f;
        for (std::size_t i = 0; i < segs.size(); ++i) tw += seg_w(segs[i]) + (i + 1 < segs.size() ? sep : 0.0f);
        float cx = al == gfx::Align::center ? x - tw * 0.5f : al == gfx::Align::right ? x - tw : x;
        const float cy = y - size * 0.35f;
        for (std::size_t i = 0; i < segs.size(); ++i)
        {
            const Seg &sg = segs[i];
            if (sg.a != ui::Button::none)
            {
                ui::draw_button(list, context_.fonts, ui::GlyphStyle::light(), sg.a, cx + ic * 0.5f, cy, ic);
                cx += ic + gap * (sg.b != ui::Button::none ? 0.5f : 1.0f);
                if (sg.b != ui::Button::none)
                {
                    ui::draw_button(list, context_.fonts, ui::GlyphStyle::light(), sg.b, cx + ic * 0.5f, cy, ic);
                    cx += ic + gap;
                }
            }
            ui::text(list, font, sg.label.c_str(), cx, y, size, col);
            cx += font.measure(sg.label.c_str(), size) + sep;
        }
    }

'''
s = rep(s, '    void page_header(gfx::DrawList &list, const char *section, const char *title) const',
        helper + '    void page_header(gfx::DrawList &list, const char *section, const char *title) const')

# conversione: ui::text( list, fonts.X, T("<hint inglese>" ... ) -> draw_hint_line(
keyre = re.compile(r'(^|\\x[cC]2\\x[bB]7|  )\s*(X|O|Cross|Circle|Square|Triangle|Options|L1/R1|L2/R2|R2|L2|R3|Touchpad|Up/Down|Left/Right|</>)(/[A-Za-z]+)?:')
call = re.compile(r'ui::text\((\s*list,\s*fonts\.(?:regular|semibold),\s*)T\("((?:[^"\\]|\\.)*)"')
n = 0
def conv(m):
    global n
    if keyre.search(m.group(2)):
        n += 1
        return 'draw_hint_line(' + m.group(1) + 'T("' + m.group(2) + '"'
    return m.group(0)
s = call.sub(conv, s)
save('src/concepts/psplay.cpp', s)
print('patch_v802_f_icon_hints: ok (%d hint convertiti)' % n)
