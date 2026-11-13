# v8.90 (a): Spanish, French and German for real.
#  The ES/FR/DE settings existed, but tr_lookup() held 38 phrases (written without accents) for 1213 distinct T() strings:
#  everything else stayed English. 1188 strings (every one up to 80 characters) are now translated, with accents - the UI
#  fonts (Inter, Montserrat) have every glyph, read from the .huifont tables. Sources: tools/patches_v890/i18n/keys.txt (the
#  English literals exactly as in the source) and tr_00N.tsv (line number, es, fr, de; "=" keeps the English).
#  Checks while generating: the key's leading/trailing spaces are applied to every translation (the code glues phrases), and
#  a translation whose printf placeholders differ from the English one is dropped (English shown instead) - never a crash.
#  The 38 old entries stay where not re-translated. Lookup: a hash map built once (was a linear strcmp scan, too slow for
#  ~1200 entries and hundreds of T() calls per frame).
#  Bebas (optional display font) has no accented letters: with ES/FR/DE the display font falls back to Montserrat.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
keys = io.open(os.path.join(HERE, 'i18n', 'keys.txt'), encoding='utf-8').read().split('\n')
if keys and keys[-1] == '': keys.pop()
tr = {}
for name in sorted(os.listdir(os.path.join(HERE, 'i18n'))):
    if not name.startswith('tr_'): continue
    for ln in io.open(os.path.join(HERE, 'i18n', name), encoding='utf-8').read().split('\n'):
        if not ln.strip(): continue
        parts = ln.split('\t')
        assert len(parts) == 4, (name, ln[:60])
        tr[int(parts[0])] = parts[1:]
SPEC = re.compile(r'%[-+ #0]*[0-9]*(?:\.[0-9]+)?(?:ll|l|z|h)?[diuxXfgsc]')
def unesc(k):  # the C literal as the program sees it (for placeholders and whitespace)
    return k.encode('latin-1', 'backslashreplace').decode('unicode_escape').encode('latin-1', 'replace').decode('utf-8', 'replace')
def cesc(t):
    return t.replace('\\', '\\\\').replace('"', '\\"')
rows, dropped, missing = [], [], []
for i, key in enumerate(keys, 1):
    if i not in tr: missing.append(i); continue
    plain = unesc(key)
    lead = re.match(r'^ *', plain).group(0); trail = re.search(r' *$', plain).group(0)
    out = []
    for lang_i, t in enumerate(tr[i]):
        if t.strip() == '=':
            out.append(key); continue
        t = lead + t.strip() + trail
        if SPEC.findall(t) != SPEC.findall(plain):
            dropped.append((i, ('es', 'fr', 'de')[lang_i])); out.append(key); continue
        out.append(cesc(t))
    rows.append((key, out))
s = load('src/concepts/psplay.cpp')
a = s.index('    static const char *tr_lookup(int lang, const char *en)')
b = s.index('        return nullptr;\n    }\n', a) + len('        return nullptr;\n    }\n')
old = s[a:b]
old_rows = re.findall(r'\{("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*")\}', old)
new_keys = set(k for k, _ in rows)
lines = []
for o in old_rows:
    if o[0][1:-1] not in new_keys: lines.append('            {%s, %s, %s, %s},' % o)
for k, (es, fr, de) in rows:
    lines.append('            {"%s", "%s", "%s", "%s"},' % (k, es, fr, de))
impl = '''    // v5.4: lingue 0=EN 1=IT 2=ES 3=FR 4=DE; per ES/FR/DE si traduce la stringa inglese via tabella (fallback: inglese)
    // v8.90: %d entries with accents, looked up through a hash map built once
    static const char *tr_lookup(int lang, const char *en)
    {
        struct Entry
        {
            const char *en, *es, *fr, *de;
        };
        static const Entry kTr[] = {
%s
        };
        static const std::unordered_map<std::string_view, const Entry *> kMap = [] {
            std::unordered_map<std::string_view, const Entry *> m;
            m.reserve(sizeof(kTr) / sizeof(kTr[0]));
            for (const Entry &e : kTr) m.emplace(e.en, &e);
            return m;
        }();
        if (!en) return nullptr;
        const auto it = kMap.find(std::string_view(en));
        if (it == kMap.end()) return nullptr;
        return lang == 2 ? it->second->es : lang == 3 ? it->second->fr : it->second->de;
    }
''' % (len(lines), '\n'.join(lines))
# the comment above the old function stays where it is; replace only the function
s = s[:a] + impl + s[b:]
if '#include <unordered_map>' not in s:
    s = s.replace('#include <sys/statvfs.h>', '#include <sys/statvfs.h>\n#include <unordered_map>\n#include <string_view>', 1)
save('src/concepts/psplay.cpp', s)
m = load('src/main.cpp')
m = rep(m, '''            if (r == 1 && v == 1)
                return "bebas.huifont";''', '''            if (r == 1 && v == 1)
            {
                // v8.90: Bebas has no accented letters - with Spanish, French or German use Montserrat
                if (FILE *lf = std::fopen("/data/ps_play/lang.txt", "rb"))
                {
                    int lang = 0;
                    const int lr = std::fscanf(lf, "%d", &lang);
                    std::fclose(lf);
                    if (lr == 1 && lang >= 2) return "montserrat-medium.huifont";
                }
                return "bebas.huifont";
            }''')
save('src/main.cpp', m)
print('patch_v890_a_i18n: ok - %d translated, %d kept from before, %d missing, %d dropped (placeholders): %s' % (len(rows), len(lines) - len(rows), len(missing), len(dropped), dropped[:6]))
