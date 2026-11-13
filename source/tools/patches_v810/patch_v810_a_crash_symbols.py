# v8.10 (a): readable crash logs
# 1) in_text() required a non-zero image base, but PS Play is linked at a fixed address
#    (crash logs show "image base: 0x0"): every return address was rejected, so the backtrace
#    section was ALWAYS empty. Now the range check works with base 0.
# 2) The frame-pointer walk stops at the first foreign frame (e.g. a crash inside a system
#    library). A stack scan now also records every value on the stack that points into
#    PS Play's code ("STACK" lines): the likely callers.
# 3) The build writes assets/symbols.txt (address + function name, from nm).
# 4) On the next start, a background thread appends a "-- functions --" section to
#    crash_last.log, translating rip / OFFSET / STACK addresses into function names.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

p = load('src/psplay/plog.cpp')
p = rep(p, '''    return g_image_base && a > g_image_base + 16 && a < g_text_end;''',
        '''    // v8.10: the app is linked at a fixed address (base 0): the old "g_image_base &&" check
    // rejected every address and the backtrace was always empty
    return a > g_image_base + 0x1000 && a < g_text_end;''')
p = rep(p, '''    w.s("\\n-- ultimi breadcrumb (vecchio -> recente) --\\n");''',
        '''    // v8.10: stack scan: values pointing into our code (likely callers), even when the
    // crash happened inside a system library and the frame-pointer walk stops at once
    w.s("\\n-- stack scan --\\n");
    {
        const std::uintptr_t lo = static_cast<std::uintptr_t>(rsp);
        std::uintptr_t hi = lo + 2048;
        if (t_stack_hi > lo && t_stack_hi < hi)
            hi = t_stack_hi;
        int shown = 0;
        if (lo && !(lo & 7))
            for (std::uintptr_t a = lo; a + 8 <= hi && shown < 24; a += 8)
            {
                const std::uintptr_t v = *reinterpret_cast<const std::uintptr_t *>(a);
                if (!in_text(v))
                    continue;
                w.s("  STACK ");
                w.hex(v - g_image_base);
                w.nl();
                ++shown;
            }
    }

    w.s("\\n-- ultimi breadcrumb (vecchio -> recente) --\\n");''')
p += r'''

// ---- v8.10: crash symbolization on the next start --------------------------------------
namespace psplay
{
namespace log
{
namespace
{
// collects hex addresses after "rip: 0x", "OFFSET 0x" and "STACK 0x"
void crash_addrs(const std::string &txt, std::vector<std::uint64_t> &out)
{
    for (const char *key : {"rip: 0x", "OFFSET 0x", "STACK 0x"})
    {
        std::size_t at = 0;
        while ((at = txt.find(key, at)) != std::string::npos)
        {
            at += std::strlen(key);
            const std::uint64_t v = std::strtoull(txt.c_str() + at, nullptr, 16);
            if (v && std::find(out.begin(), out.end(), v) == out.end())
                out.push_back(v);
        }
    }
}
} // namespace

void symbolize_last_crash(const char *symfile)
{
    if (!g_crash_last[0])
        return;
    std::string txt;
    if (FILE *f = std::fopen(g_crash_last, "rb"))
    {
        char b[8192];
        std::size_t r;
        while ((r = std::fread(b, 1, sizeof(b), f)) > 0)
            txt.append(b, r);
        std::fclose(f);
    }
    if (txt.empty() || txt.find("-- functions --") != std::string::npos)
        return; // nothing to do, or already done
    std::vector<std::uint64_t> addrs;
    crash_addrs(txt, addrs);
    if (addrs.empty())
        return;
    // one pass over the sorted symbol file: for each address keep the closest symbol below it
    std::vector<std::uint64_t> best_at(addrs.size(), 0);
    std::vector<std::string> best_name(addrs.size());
    FILE *sf = std::fopen(symfile, "rb");
    if (!sf)
        return;
    char line[512];
    while (std::fgets(line, sizeof(line), sf))
    {
        char *sp = std::strchr(line, ' ');
        if (!sp)
            continue;
        const std::uint64_t a = std::strtoull(line, nullptr, 16);
        for (std::size_t i = 0; i < addrs.size(); ++i)
            if (a <= addrs[i] && a >= best_at[i])
            {
                best_at[i] = a;
                best_name[i].assign(sp + 1);
                while (!best_name[i].empty() && (best_name[i].back() == '\n' || best_name[i].back() == '\r'))
                    best_name[i].pop_back();
            }
    }
    std::fclose(sf);
    std::string sec = "\n-- functions --\n";
    for (std::size_t i = 0; i < addrs.size(); ++i)
    {
        char row[700];
        if (addrs[i] >= 0x800000000ULL)
            std::snprintf(row, sizeof(row), "  0x%llx  (system library)\n", (unsigned long long)addrs[i]);
        else if (best_name[i].empty())
            std::snprintf(row, sizeof(row), "  0x%llx  ?\n", (unsigned long long)addrs[i]);
        else
            std::snprintf(row, sizeof(row), "  0x%llx  %s +0x%llx\n", (unsigned long long)addrs[i],
                          best_name[i].c_str(), (unsigned long long)(addrs[i] - best_at[i]));
        sec += row;
    }
    if (FILE *f = std::fopen(g_crash_last, "ab"))
    {
        std::fwrite(sec.data(), 1, sec.size(), f);
        std::fclose(f);
    }
}
} // namespace log
} // namespace psplay
'''
for inc in ('#include <algorithm>', '#include <vector>', '#include <string>', '#include <cstring>', '#include <cstdlib>'):
    if inc not in p:
        p = inc + '\n' + p
save('src/psplay/plog.cpp', p)

h = load('src/psplay/plog.hpp')
h = rep(h, 'void install_crash_handler();                // SIGSEGV/BUS/ILL/FPE/ABRT -> crash_last.log',
        'void install_crash_handler();                // SIGSEGV/BUS/ILL/FPE/ABRT -> crash_last.log\n'
        'void symbolize_last_crash(const char *symfile); // v8.10: function names into crash_last.log')
save('src/psplay/plog.hpp', h)

b = load('tools/build.sh')
b = rep(b, '''# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)''',
        '''# v8.10: function names for crash logs (read by psplay::log::symbolize_last_crash).
# Written after manifest.txt on purpose: it is read in place, not copied at startup.
nm_bin=$(command -v llvm-nm || command -v nm || true)
if [[ -n $nm_bin ]]; then
    "$nm_bin" -C "$build/llvm-pie.elf" 2>/dev/null |
        awk '$2 ~ /^[tTwW]$/ { a = $1; $1 = ""; $2 = ""; sub(/^  /, ""); print a " " substr($0, 1, 160) }' |
        LC_ALL=C sort > "$app/assets/symbols.txt"
fi
# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)''')
save('tools/build.sh', b)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        psplay::plog("boot", "PS Play Native GL v8.09 avviato, root=" + psplay::data_root());''',
        '''        psplay::plog("boot", "PS Play Native GL v8.09 avviato, root=" + psplay::data_root());
        // v8.10: translate the addresses of the last crash into function names (background)
        std::thread([] { psplay::log::symbolize_last_crash("/app0/assets/symbols.txt"); }).detach();''')
save('src/concepts/psplay.cpp', s)
print('patch_v810_a_crash_symbols: ok')
