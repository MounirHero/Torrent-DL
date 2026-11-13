# v8.31 (a): every crash, together
# crash.log already kept every crash (the whole report goes to crash_last.log and crash.log), but:
#  - the function names were added only to crash_last.log -> now also appended to crash.log;
#  - nothing summarised them -> at every start logs/crash_summary.txt is rebuilt from crash.log
#    (and crash.old.log): one line per crash (date, version, signal, thread, page, last action,
#    function it happened in) and the crashes grouped by cause, most frequent first;
#  - crash.log had no size limit -> over 8 MB it moves to crash.old.log (still summarised).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/psplay/plog.cpp')
# 1) function names also in the history
p = rep(p, '''    if (FILE *f = std::fopen(g_crash_last, "ab"))''', '''    if (g_crash_hist[0]) // v8.31: the history gets the same names, after this crash's report
        if (FILE *hf = std::fopen(g_crash_hist, "ab"))
        {
            std::fputs("\\n-- functions (added at the next start) --\\n", hf);
            for (std::size_t k = 0; k < addrs.size(); ++k)
                if (!best_name[k].empty())
                    std::fprintf(hf, "  0x%llx  %s\\n", static_cast<unsigned long long>(addrs[k]), best_name[k].c_str());
            std::fclose(hf);
        }
    if (FILE *f = std::fopen(g_crash_last, "ab"))''')
# 2) summary + rotation
summary = r'''
// ---- v8.31: crash history summary ----
namespace
{
struct CrashRec
{
    std::string when, version, sig, thread, page, action, where;
};
std::string field_after(const std::string &blk, const char *key)
{
    const std::size_t a = blk.find(key);
    if (a == std::string::npos) return "";
    const std::size_t b = blk.find('\n', a);
    std::string v = blk.substr(a + std::strlen(key), b == std::string::npos ? std::string::npos : b - a - std::strlen(key));
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
    while (!v.empty() && v.front() == ' ') v.erase(0, 1);
    return v;
}
void parse_crashes(const std::string &txt, std::vector<CrashRec> &out)
{
    static const char kHead[] = "==================== CRASH ====================";
    std::size_t at = txt.find(kHead);
    while (at != std::string::npos)
    {
        const std::size_t next = txt.find(kHead, at + 10);
        const std::string blk = txt.substr(at, next == std::string::npos ? std::string::npos : next - at);
        at = next;
        CrashRec r;
        r.version = field_after(blk, "app: ");
        r.sig = field_after(blk, "segnale: ");
        const std::size_t paren = r.sig.find(" (");
        if (paren != std::string::npos) r.sig.erase(paren);
        r.thread = field_after(blk, "thread: ");
        const std::size_t sp = r.thread.find(' ');
        if (sp != std::string::npos) r.thread.erase(sp);
        r.page = field_after(blk, "pagina: ");
        r.action = field_after(blk, "azione: ");
        const std::string ep = field_after(blk, "epoch: ");
        if (!ep.empty())
        {
            const std::time_t t = static_cast<std::time_t>(std::atoll(ep.c_str()));
            std::tm lt {};
            localtime_r(&t, &lt);
            char b[32];
            std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &lt);
            r.when = b;
        }
        // where: innermost open scope of the crashing thread (flight recorder, v8.30+)
        const std::size_t fr = blk.find("functions entered and not left");
        if (fr != std::string::npos)
        {
            const std::string want = "  thread " + r.thread + ":";
            std::size_t th = blk.find(want, fr);
            if (th == std::string::npos) th = blk.find("  thread ", fr);
            if (th != std::string::npos)
            {
                std::size_t ln = blk.find('\n', th);
                while (ln != std::string::npos && blk.compare(ln + 1, 4, "    ") == 0)
                {
                    const std::size_t e = blk.find('\n', ln + 1);
                    const std::string row = blk.substr(ln + 1, e == std::string::npos ? std::string::npos : e - ln - 1);
                    const std::size_t gt = row.find("> ");
                    if (gt != std::string::npos) r.where = row.substr(gt + 2);
                    ln = e;
                }
            }
        }
        if (r.where.empty()) // otherwise the first named function (added at the next start)
        {
            const std::size_t fn = blk.find("-- functions");
            if (fn != std::string::npos)
            {
                const std::size_t l1 = blk.find('\n', fn);
                if (l1 != std::string::npos)
                {
                    const std::size_t l2 = blk.find('\n', l1 + 1);
                    std::string row = blk.substr(l1 + 1, l2 == std::string::npos ? std::string::npos : l2 - l1 - 1);
                    const std::size_t two = row.find("  ", 4);
                    if (two != std::string::npos) row = row.substr(two + 2);
                    if (row.size() > 90) row.resize(90);
                    r.where = row;
                }
            }
        }
        if (r.where.empty()) r.where = "(unknown: before v8.30)";
        out.push_back(r);
    }
}
std::string slurp(const char *path)
{
    std::string s;
    if (FILE *f = std::fopen(path, "rb"))
    {
        char b[65536];
        std::size_t n;
        while ((n = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
        std::fclose(f);
    }
    return s;
}
} // namespace

void write_crash_summary()
{
    if (!g_logdir[0]) return;
    char hist[360], old[360], sum[360];
    std::snprintf(hist, sizeof(hist), "%s/crash.log", g_logdir);
    std::snprintf(old, sizeof(old), "%s/crash.old.log", g_logdir);
    std::snprintf(sum, sizeof(sum), "%s/crash_summary.txt", g_logdir);
    struct stat st {};
    if (::stat(hist, &st) == 0 && st.st_size > (8 << 20)) // keep the history readable
    {
        ::remove(old);
        ::rename(hist, old);
    }
    std::vector<CrashRec> all;
    parse_crashes(slurp(old), all);
    parse_crashes(slurp(hist), all);
    // group by cause: signal + thread + where
    std::vector<std::pair<std::string, std::vector<std::size_t>>> groups;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const std::string key = all[i].sig + " | thread " + all[i].thread + " | in " + all[i].where;
        std::size_t g = 0;
        while (g < groups.size() && groups[g].first != key) ++g;
        if (g == groups.size()) groups.push_back({key, {}});
        groups[g].second.push_back(i);
    }
    std::sort(groups.begin(), groups.end(), [](const auto &a, const auto &b) { return a.second.size() > b.second.size(); });
    FILE *f = std::fopen(sum, "wb");
    if (!f) return;
    std::fprintf(f, "PS Play crash summary - %zu crashes, %zu different causes\n\n", all.size(), groups.size());
    std::fprintf(f, "== Grouped by cause (most frequent first) ==\n");
    for (const auto &g : groups)
    {
        std::string versions, pages;
        for (std::size_t i : g.second)
        {
            const std::string v = all[i].version.substr(all[i].version.rfind(' ') + 1);
            if (versions.find(v) == std::string::npos) versions += (versions.empty() ? "" : ", ") + v;
            if (!all[i].page.empty() && pages.find(all[i].page) == std::string::npos) pages += (pages.empty() ? "" : ", ") + all[i].page;
        }
        const CrashRec &last = all[g.second.back()];
        std::fprintf(f, "[%zux] %s\n      versions: %s | pages: %s | last: %s | last action: %s\n",
                     g.second.size(), g.first.c_str(), versions.c_str(), pages.c_str(), last.when.c_str(), last.action.c_str());
    }
    std::fprintf(f, "\n== Every crash, oldest first ==\n");
    for (std::size_t i = 0; i < all.size(); ++i)
        std::fprintf(f, "#%-3zu %s  %-28s %-8s thread %-12s page %-10s action %-22s in %s\n", i + 1, all[i].when.c_str(),
                     all[i].version.c_str(), all[i].sig.c_str(), all[i].thread.c_str(), all[i].page.c_str(),
                     all[i].action.c_str(), all[i].where.c_str());
    std::fclose(f);
    writef(Level::info, "crash", "", "", 0, "crash history: %zu crashes, %zu causes -> crash_summary.txt", all.size(), groups.size());
}
'''
p = rep(p, '''void symbolize_last_crash(const char *symfile)
{''', summary + '''
void symbolize_last_crash(const char *symfile)
{''')
save('src/psplay/plog.cpp', p)
h = load('src/psplay/plog.hpp')
h = rep(h, '''void crumb(const char *s);                 // breadcrumb (ring 256)''',
        '''void crumb(const char *s);                 // breadcrumb (ring 256)
void write_crash_summary();                // v8.31: logs/crash_summary.txt from every crash''')
save('src/psplay/plog.hpp', h)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        std::thread([] { psplay::log::symbolize_last_crash("/app0/assets/symbols.txt"); }).detach();''',
        '''        std::thread([] {
            psplay::log::symbolize_last_crash("/app0/assets/symbols.txt");
            psplay::log::write_crash_summary(); // v8.31: every crash, grouped by cause
        }).detach();''')
save('src/concepts/psplay.cpp', s)
print('patch_v831_a_crash_history: ok')
