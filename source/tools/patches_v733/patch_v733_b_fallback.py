# v7.33: font - lettera base al posto di "?" per gli accenti mancanti
# Bebas Neue (titoli, se scelto) e i font decorativi non hanno le lettere accentate: invece di
# "?" si disegna la lettera base (a per a-grave, n per n-tilde, ...), cosi' il testo resta
# leggibile con qualsiasi font. Vale per misura e disegno.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

# U+00C0..U+017F -> lettera base ASCII (0 = nessuna)
base = {}
latin1 = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
for i, ch in enumerate(latin1):
    if ch not in 'xT/ts':
        base[0xC0 + i] = ch
base[0xDF] = 's'
extA = ("AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs")
for i, ch in enumerate(extA):
    base[0x100 + i] = ch
tbl = ''.join("'%s'," % base.get(c, '\\0') for c in range(0xC0, 0x180))

f = load('src/gfx/font.cpp')
helper = '''// v7.33 (PS Play): lettera base per le lettere accentate assenti dal font (invece di "?")
static std::uint32_t pp_base_letter(std::uint32_t c)
{
    static const char kBase[0x180 - 0xC0] = {''' + tbl + '''};
    if (c >= 0xC0 && c < 0x180 && kBase[c - 0xC0] != 0)
        return static_cast<unsigned char>(kBase[c - 0xC0]);
    return '?';
}

'''
anchor = 'float Font::measure(std::string_view text, float size, float tracking) const'
assert f.count(anchor) == 1
f = f.replace(anchor, helper + anchor, 1)
old = '''            codepoint = '?';
            glyph = find(codepoint);'''
assert f.count(old) == 2, f.count(old)
f = f.replace(old, '''            codepoint = pp_base_letter(codepoint); // v7.33: lettera base, poi "?"
            glyph = find(codepoint);
            if (glyph == nullptr)
            {
                codepoint = '?';
                glyph = find(codepoint);
            }''')
save('src/gfx/font.cpp', f)
print('patch_v733_b_fallback: ok')
