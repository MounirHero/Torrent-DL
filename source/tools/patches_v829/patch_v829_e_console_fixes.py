# v8.29 (e): fixes found in the console logs of v8.27
#  1. Crash entering Shop > Settings (stack smashed, a saved register held the text "set:").
#     statvfs() comes from Sony's libSceLibcInternal, whose struct is not guaranteed to match the
#     FreeBSD struct statvfs of the SDK headers: if it writes more fields, the stack variable
#     overflows. One helper now calls statvfs with a large zeroed buffer and checks the values;
#     used by Shop Settings, the space check before downloads and the Storage panel.
#  2. "App files: missing version file", no function names in crash logs, no version in Shop
#     Settings: on the PS5, fopen() cannot read /app0/assets; PS Play copies the files listed in
#     manifest.txt to a readable place, but app_version.txt, symbols.txt and manifest.txt itself
#     are generated after the manifest and were never copied. They are now read with open()/read(),
#     which works on /app0.
#  3. The background service was never upgraded to v3: the rule replaced any service except
#     version 2, so the v2 service from v8.02 stayed. Background torrents, partial-torrent playback
#     and rest-after-downloads never ran. Now anything that is not v3 is replaced.
#  4. Return after a game / cheats at launch: pprelaunch looked for an eboot.bin that was not
#     there "before the launch", but it reads the request every 3 s and the game was already
#     running. PS Play now writes its own pid; pprelaunch excludes it and takes the Title ID match
#     or the newest eboot.bin, and logs the process list if it still finds nothing.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
import re as _re
def rep_ws(s, old, new):
    """match ignoring indentation; the replacement takes the indentation of the first matched line"""
    lines = [l.strip() for l in old.strip('\n').split('\n')]
    pat = r'([ \t]*)' + r'\n[ \t]*'.join(_re.escape(l) for l in lines)
    m = list(_re.finditer(pat, s))
    assert len(m) == 1, (lines[0][:60], len(m))
    ind = m[0].group(1)
    body = '\n'.join(ind + l.strip() if l.strip() else '' for l in new.strip('\n').split('\n'))
    return s[:m[0].start()] + body + s[m[0].end():]
s = load('src/concepts/psplay.cpp')
# ---- 1. safe disk space ----
s = rep(s, '''    // ================= v8.24: RSS feeds =================''', '''    // v8.29: free/total bytes of a mount. statvfs() is Sony's: give it a large buffer (its struct
    // may be bigger than the SDK one) and only trust plausible values.
    static bool disk_space(const char *path, unsigned long long &freeb, unsigned long long &totb)
    {
        alignas(16) unsigned char raw[1024];
        std::memset(raw, 0, sizeof(raw));
        if (::statvfs(path, reinterpret_cast<struct statvfs *>(raw)) != 0) return false;
        const struct statvfs *sv = reinterpret_cast<const struct statvfs *>(raw);
        const unsigned long long fr = sv->f_frsize ? sv->f_frsize : sv->f_bsize;
        if (fr < 512 || fr > (1ULL << 24) || sv->f_blocks == 0 || sv->f_bavail > sv->f_blocks) return false;
        freeb = static_cast<unsigned long long>(sv->f_bavail) * fr;
        totb = static_cast<unsigned long long>(sv->f_blocks) * fr;
        return true;
    }
    // ================= v8.24: RSS feeds =================''')
s = rep_ws(s, '''
struct statvfs sv {};
free_gb_ = ::statvfs(psplay::Downloader::kDir(), &sv) == 0
? (double)sv.f_bavail * sv.f_frsize / 1073741824.0 : -1;
''', '''
unsigned long long fb = 0, tb = 0; // v8.29: safe statvfs
free_gb_ = disk_space(psplay::Downloader::kDir(), fb, tb) ? fb / 1073741824.0 : -1;
''')
s = rep_ws(s, '''
struct statvfs sv {};
if (::statvfs(mp, &sv) != 0 || sv.f_blocks == 0)
continue;
const unsigned long long freeb = (unsigned long long)sv.f_bavail * sv.f_frsize;
const unsigned long long totb = (unsigned long long)sv.f_blocks * sv.f_frsize;
''', '''
unsigned long long freeb = 0, totb = 0; // v8.29: safe statvfs (crash in Shop > Settings)
if (!disk_space(mp, freeb, totb))
    continue;
''')
s = rep_ws(s, '''
struct statvfs sv {};
if (::statvfs("/data", &sv) == 0)
v.push_back({std::string(T("Free on /data: ", "Libero su /data: ")) +
hum((unsigned long long)sv.f_bavail * sv.f_frsize) + " / " +
hum((unsigned long long)sv.f_blocks * sv.f_frsize), "", false});
''', '''
unsigned long long dfree = 0, dtot = 0; // v8.29: safe statvfs
if (disk_space("/data", dfree, dtot))
    v.push_back({std::string(T("Free on /data: ", "Libero su /data: ")) + hum(dfree) + " / " + hum(dtot), "", false});
''')
# ---- 2. /app0 files via open() ----
s = rep(s, '''    // ================= v8.24: RSS feeds =================''', '''    // v8.29: fopen() cannot read /app0/assets on the PS5; open()/read() can
    static bool read_app0(const char *path, std::string &out)
    {
        out.clear();
        const int fd = ::open(path, O_RDONLY);
        if (fd < 0) return false;
        char b[8192];
        ssize_t r;
        while ((r = ::read(fd, b, sizeof(b))) > 0) out.append(b, static_cast<std::size_t>(r));
        ::close(fd);
        return true;
    }
    // ================= v8.24: RSS feeds =================''')
s = rep(s, '''            std::string ver = "PS Play Native GL";
            if (FILE *vf = std::fopen("/app0/assets/app_version.txt", "rb"))
            {
                char vb[96] = {0};
                if (std::fgets(vb, sizeof(vb), vf))
                {
                    vb[std::strcspn(vb, "\\r\\n")] = 0;
                    if (vb[0]) ver = vb;
                }
                std::fclose(vf);
            }''', '''            std::string ver = "PS Play Native GL", vtxt; // v8.29: open(), not fopen()
            if (read_app0("/app0/assets/app_version.txt", vtxt))
            {
                vtxt = vtxt.substr(0, vtxt.find_first_of("\\r\\n"));
                if (!vtxt.empty()) ver = vtxt;
            }''')
save('src/concepts/psplay.cpp', s)
# ---- 2b. crash symbols ----
p = load('src/psplay/plog.cpp')
p = rep(p, '''    FILE *sf = std::fopen(symfile, "rb");
    if (!sf)
        return;
    char line[512];
    while (std::fgets(line, sizeof(line), sf))''', '''    // v8.29: open()/read() - fopen() cannot read /app0 on the PS5
    std::string symtxt;
    {
        const int sfd = ::open(symfile, O_RDONLY);
        if (sfd < 0)
            return;
        char rb[65536];
        ssize_t rr;
        while ((rr = ::read(sfd, rb, sizeof(rb))) > 0) symtxt.append(rb, static_cast<std::size_t>(rr));
        ::close(sfd);
    }
    char line[512];
    std::size_t sym_at = 0;
    auto next_line = [&]() -> bool {
        if (sym_at >= symtxt.size()) return false;
        std::size_t e = symtxt.find('\\n', sym_at);
        if (e == std::string::npos) e = symtxt.size();
        const std::size_t n = std::min<std::size_t>(e - sym_at, sizeof(line) - 1);
        std::memcpy(line, symtxt.data() + sym_at, n);
        line[n] = 0;
        sym_at = e + 1;
        return true;
    };
    while (next_line())''')
p = rep(p, '''    std::fclose(sf);''', '''    // (symbols read from memory)''')
save('src/psplay/plog.cpp', p)
# ---- 3. service upgrade to v3 ----
d = load('src/psplay/download.hpp')
d = rep(d, '''                if (alive_ && out.rfind("PONG ppdl 2", 0) != 0 && !v3_)''',
        '''                if (alive_ && !v3_) // v8.29: v2 too must be replaced (it has no torrent engine)''')
save('src/psplay/download.hpp', d)
# ---- 4. pprelaunch: self pid + new binary ----
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            std::fprintf(f, "%s\\n%s\\n", tid.c_str(), relaunch_on_ ? "relaunch" : "norelaunch");''',
        '''            std::fprintf(f, "%s\\n%s\\n%d\\n", tid.c_str(), relaunch_on_ ? "relaunch" : "norelaunch",
                         static_cast<int>(::getpid())); // v8.29: PS Play's pid, so the watcher skips it''')
save('src/concepts/psplay.cpp', s)
os.makedirs(os.path.join(ROOT, 'tools/pprelaunch'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'pprelaunch_main.c'), os.path.join(ROOT, 'tools/pprelaunch/pprelaunch_main.c'))
shutil.copyfile(os.path.join(HERE, 'files', 'pprelaunch.elf'), os.path.join(ROOT, 'tools/pprelaunch/pprelaunch.elf'))
elf = open(os.path.join(HERE, 'files', 'pprelaunch.elf'), 'rb').read()
rows = [','.join(str(b) for b in elf[i:i + 64]) for i in range(0, len(elf), 64)]
io.open(os.path.join(ROOT, 'src/ppcore/pprelaunch_blob.c'), 'w', encoding='utf-8').write(
    '/* GENERATED by tools/patches_v829/patch_v829_e_console_fixes.py: pprelaunch.elf v8.29 */\n'
    'const unsigned char g_pprelaunch_elf[] = {\n' + ',\n'.join(rows) + '\n};\n'
    'const unsigned long g_pprelaunch_elf_len = %dUL;\n' % len(elf))
print('patch_v829_e_console_fixes: ok')
# ---- 2c. install check: version and manifest also via open() ----
s = load('src/concepts/psplay.cpp')
s = rep_ws(s, '''
if (FILE *f = std::fopen("/app0/assets/app_version.txt", "rb"))
{
char b[128] = {0};
if (std::fgets(b, sizeof(b), f)) pkg_ver = b;
std::fclose(f);
while (!pkg_ver.empty() && (pkg_ver.back() == '\\n' || pkg_ver.back() == '\\r')) pkg_ver.pop_back();
}
''', '''
if (read_app0("/app0/assets/app_version.txt", pkg_ver)) // v8.29: open(), not fopen()
    pkg_ver = pkg_ver.substr(0, pkg_ver.find_first_of("\\r\\n"));
''')
s = rep_ws(s, '''
if (FILE *f = std::fopen("/app0/assets/manifest.txt", "rb"))
{
char line[600];
while (std::fgets(line, sizeof(line), f))
{
''', '''
std::string mtxt; // v8.29: open(), not fopen()
if (read_app0("/app0/assets/manifest.txt", mtxt))
{
    std::size_t mat = 0;
    char line[600];
    while (mat < mtxt.size())
    {
        std::size_t me2 = mtxt.find('\\n', mat);
        if (me2 == std::string::npos) me2 = mtxt.size();
        const std::size_t ml = std::min<std::size_t>(me2 - mat, sizeof(line) - 1);
        std::memcpy(line, mtxt.data() + mat, ml);
        line[ml] = 0;
        mat = me2 + 1;
''')
s = rep_ws(s, '''
else if (static_cast<long long>(st.st_size) != want) { ++wrong; if (first.empty()) first = line; }
}
std::fclose(f);
}
''', '''
else if (static_cast<long long>(st.st_size) != want) { ++wrong; if (first.empty()) first = line; }
}
}
''')
save('src/concepts/psplay.cpp', s)
print('patch_v829_e_console_fixes: install check via open(): ok')
# ---- 2d. sizes measured with open()+fstat() (stat() on /app0 is not proven to work) ----
s = load('src/concepts/psplay.cpp')
s = rep_ws(s, '''
struct stat st {};
if (::stat(fp.c_str(), &st) != 0) { ++missing; if (first.empty()) first = line; }
''', '''
struct stat st {};
const int afd = ::open(fp.c_str(), O_RDONLY); // v8.29: open+fstat, as for every /app0 read
const bool have = afd >= 0 && ::fstat(afd, &st) == 0;
if (afd >= 0) ::close(afd);
if (!have) { ++missing; if (first.empty()) first = line; }
''')
save('src/concepts/psplay.cpp', s)
print('patch_v829_e_console_fixes: open+fstat sizes: ok')
