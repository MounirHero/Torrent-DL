# v8.92 (c): your own catalogs for the Homebrew Store.
#  - /data/ps_play/config/homebrew_catalogs.txt: one catalog per line, an http(s) URL or a file on the console / USB
#    (# starts a comment). A catalog is JSON in the Homebrew Hub format - {"entries": [...]} or a plain array - so any
#    compatible list works and every entry goes through the same checks (parse_entry). docs/psplay/HOMEBREW_CATALOGS.md.
#  - In your catalogs, files and screenshots may be full URLs (they are not on Homebrew Hub's server).
#  - The store now also offers Mega Drive, Master System and Game Gear (L1/R1): Homebrew Hub has none of them, so these
#    show only your catalogs' entries (with the right ROM extensions and ROM folder); opened from an emulator, the store
#    starts on that console. If Homebrew Hub is not reachable, your catalogs still load.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/hhub.hpp')
h = rep(h, '''inline std::string file_url(const Entry &e, const std::string &file)
{
    return''', '''inline std::string file_url(const Entry &e, const std::string &file)
{
    if (file.rfind("http://", 0) == 0 || file.rfind("https://", 0) == 0) return file; // v8.92: your catalogs: full URLs
    return''')
h = rep(h, '''    const bool nes = lower(platform) == "nes";
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(x, "files");''', '''    const std::string pl = lower(platform); // v8.92: + MD, SMS, GG (your catalogs)
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(x, "files");''')
h = rep(h, '''        const bool rom = nes ? has_ext(fn, {".nes"}) : has_ext(fn, {".gb", ".gbc", ".cgb"});''', '''        const bool rom = pl == "nes" ? has_ext(fn, {".nes"}) : pl == "md" ? has_ext(fn, {".md", ".gen", ".bin", ".smd"})
                       : pl == "sms" ? has_ext(fn, {".sms"}) : pl == "gg" ? has_ext(fn, {".gg"}) : has_ext(fn, {".gb", ".gbc", ".cgb"});''')
h = rep(h, '''    const bool nes = lower(e.platform) == "nes";
    const std::string sys = nes ? "nes" : "gb";''', '''    const std::string pl = lower(e.platform); // v8.92
    const std::string sys = pl == "nes" ? "nes" : pl == "md" ? "md" : pl == "sms" ? "sms" : pl == "gg" ? "gg" : "gb";''')
h = rep(h, '''            int page = 1, total = 1, seen = 0, kept = 0;
            std::string err;
            while (page <= total && page <= 80)''', '''            int page = 1, total = 1, seen = 0, kept = 0;
            std::string err;
            const bool hub = lower(plat) == "gb" || lower(plat) == "gbc" || lower(plat) == "nes"; // v8.92: Homebrew Hub has these
            if (!hub) total = 0;
            while (page <= total && page <= 80)''')
h = rep(h, '''            PPL_I("hhub", "catalogo %s: %d voci lette, %d giochi validi%s%s", plat.c_str(), seen, kept,
                  err.empty() ? "" : ", error: ", err.c_str());''', '''            const int mine = user_catalogs(plat, gen); // v8.92: your catalogs, also when Homebrew Hub is not reachable
            if (mine > 0 && !err.empty()) err.clear();
            if (!hub && mine == 0) err = "no game for this console yet: add your catalogs in /data/ps_play/config/homebrew_catalogs.txt";
            PPL_I("hhub", "catalogo %s: %d voci lette, %d giochi validi, %d dai tuoi cataloghi%s%s", plat.c_str(), seen, kept, mine,
                  err.empty() ? "" : ", error: ", err.c_str());''')
h = rep(h, '''    static void *thunk(void *self)
    {''', '''    // v8.92: /data/ps_play/config/homebrew_catalogs.txt - one URL or file per line, Homebrew Hub JSON format
    int user_catalogs(const std::string &plat, int gen)
    {
        FILE *lf = std::fopen("/data/ps_play/config/homebrew_catalogs.txt", "rb");
        if (!lf) return 0;
        std::vector<std::string> srcs;
        char ln[2048];
        while (std::fgets(ln, sizeof(ln), lf))
        {
            std::string s = ln;
            while (!s.empty() && (s.back() == '\\n' || s.back() == '\\r' || s.back() == ' ' || s.back() == '\\t')) s.pop_back();
            while (!s.empty() && (s.front() == ' ' || s.front() == '\\t')) s.erase(0, 1);
            if (!s.empty() && s[0] != '#') srcs.push_back(s);
        }
        std::fclose(lf);
        int added = 0;
        for (const std::string &src : srcs)
        {
            std::string body;
            if (src.rfind("http://", 0) == 0 || src.rfind("https://", 0) == 0)
            {
                const int st = http_get(src, body, 8 << 20);
                if (st != 200) { PPL_W("hhub", "your catalog %s: HTTP %d", src.c_str(), st); continue; }
            }
            else if (FILE *f = std::fopen(src.c_str(), "rb"))
            {
                char b[16384];
                std::size_t n;
                while ((n = std::fread(b, 1, sizeof(b), f)) > 0 && body.size() < (8u << 20)) body.append(b, n);
                std::fclose(f);
            }
            else { PPL_W("hhub", "your catalog %s: cannot open", src.c_str()); continue; }
            cJSON *root = cJSON_Parse(body.c_str());
            const cJSON *arr = cJSON_IsArray(root) ? root : cJSON_GetObjectItemCaseSensitive(root, "entries");
            int here = 0, total = 0;
            std::vector<Entry> got;
            for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
            {
                Entry e;
                ++total;
                if (parse_entry(cJSON_GetArrayItem(arr, i), plat, e)) got.push_back(std::move(e));
            }
            cJSON_Delete(root);
            {
                std::lock_guard<std::mutex> lk(mx_);
                if (gen != gen_) return added;
                for (Entry &e : got)
                    if (std::none_of(entries_.begin(), entries_.end(), [&](const Entry &o) { return o.slug == e.slug; }))
                    {
                        entries_.push_back(std::move(e));
                        ++here;
                    }
            }
            PPL_I("hhub", "your catalog %s: %d entries, %d for %s", src.c_str(), total, here, plat.c_str());
            added += here;
        }
        return added;
    }
    static void *thunk(void *self)
    {''')
save('src/psplay/hhub.hpp', h)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static const char *hh_plat_name(int p) { return p == 0 ? "GB" : p == 1 ? "GBC" : "NES"; }''',
           '''    static const char *hh_plat_name(int p) { return p == 0 ? "GB" : p == 1 ? "GBC" : p == 2 ? "NES" : p == 3 ? "MD" : p == 4 ? "SMS" : "GG"; } // v8.92: + MD, SMS, GG''')
s = rep(s, '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 2)) % 3);''',
           '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 5)) % 6); // v8.92: six consoles''')
s = rep(s, '''        return nm == "NES" ? 2 : 0;''', '''        if (nm == "NES") return 2; // v8.92: and the consoles your catalogs can add
        if (nm.find("Mega Drive") != std::string::npos || nm.find("Genesis") != std::string::npos) return 3;
        if (nm.find("Master System") != std::string::npos) return 4;
        if (nm.find("Game Gear") != std::string::npos) return 5;
        return 0;''')
save('src/concepts/psplay.cpp', s)
io.open(os.path.join(ROOT, 'docs/psplay/HOMEBREW_CATALOGS.md'), 'w', encoding='utf-8').write('''# Your catalogs for the Homebrew Store (v8.92)

Create `/data/ps_play/config/homebrew_catalogs.txt` with one catalog per line - a web address or a file on the
console or on USB. Lines starting with `#` are ignored.

    # my lists
    https://example.org/my-homebrew.json
    /mnt/usb0/catalogs/megadrive.json

A catalog is JSON in the Homebrew Hub format, either `{"entries": [ ... ]}` or just `[ ... ]`. Each entry:

    {
      "slug": "my-game",                 (unique name)
      "title": "My Game",
      "platform": "MD",                  (GB, GBC, NES, MD, SMS or GG)
      "typetag": "game",                 (game or homebrew)
      "developer": "Author",
      "license": "MIT",
      "description": "A short text.",
      "tags": ["Platformer", "Action"],
      "files": [{"filename": "https://example.org/my-game.md", "default": true}],
      "screenshots": ["https://example.org/my-game-1.png", "https://example.org/my-game-2.png"]
    }

Files and screenshots can be full web addresses. ROM extensions: GB/GBC .gb .gbc .cgb, NES .nes,
MD .md .gen .bin .smd, SMS .sms, GG .gg. Mega Drive, Master System and Game Gear show only your catalogs
(Homebrew Hub has none of them). Your entries get search, genres, favourites and sizes like the others.
''')
print('patch_v892_c_catalogs: ok')
