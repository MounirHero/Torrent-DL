# v8.80 (c): catalog covers.
#  - Download in parallel with a limit, with no extra decode work - two light "net" workers only fill the disk cache (prefetch_disk);
#    the 2 decoding workers stay 2 (v7.96 went from 4 to 2 for stability) and find the files on disk.
#  - Retries: up to 3 tries with growing waits for temporary errors (no answer, 429, 5xx), in both download paths.
#  - Disk cache capped by size too (512 MB, trimmed to 80%), not only by number of files.
#  - Shop grid: the next 4 rows (24 posters) are prefetched to disk when the visible rows change.
#  - ROM covers (libretro-thumbnails): names in GoodTools style and names without a region now match - (U)->(USA),
#    (E)->(Europe), (J)->(Japan), (UE)/(JUE)/(W) handled, [..] tags dropped, and a plain name tries (USA), (World),
#    (Europe), (Japan).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''        std::string body;
        const int code = http_get(url, body, 4 << 20);
        if (code != 200 || body.size() < 100)
        {''', '''        std::string body;
        int code = 0;
        for (int attempt = 0; attempt < 3; ++attempt) // v8.80: retry temporary errors (no answer, 429, 5xx)
        {
            body.clear();
            code = http_get(url, body, 4 << 20);
            if (code == 200 && body.size() >= 100) break;
            if (!(code <= 0 || code == 429 || code >= 500)) break;
            ::usleep(attempt == 0 ? 400000 : 1200000);
        }
        if (code != 200 || body.size() < 100)
        {''')
c = rep(c, '''        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");
    }''', '''        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");
        for (const char *nm : {"cover_net_a", "cover_net_b"}) // v8.80: download-only workers (no decoding)
        {
            pthread_attr_t a;
            ::pthread_attr_init(&a);
            ::pthread_attr_setstacksize(&a, 256 * 1024);
            pthread_t th;
            if (::pthread_create(&th, &a, &CoverCache::net_entry, this) == 0) ::pthread_detach(th);
            else ::psplay::log::note_worker_failed(nm);
            ::pthread_attr_destroy(&a);
        }
    }''')
c = rep(c, '''    void prefetch(const std::string &url)''', '''    // v8.80: download a cover to the disk cache ahead of time (next page); the decoding happens later, from disk
    void prefetch_disk(const std::string &url)
    {
        if (url.rfind("http", 0) != 0) return;
        ::pthread_mutex_lock(&mx_);
        if (net_seen_.insert(url).second)
        {
            net_q_.push_back(url);
            while (net_q_.size() > 400) { net_seen_.erase(net_q_.front()); net_q_.pop_front(); }
            ::pthread_cond_broadcast(&cv_);
        }
        ::pthread_mutex_unlock(&mx_);
    }
    void prefetch(const std::string &url)''')
c = rep(c, '''    static void trim_disk(const std::string &dir)
    {''', '''    static void *net_entry(void *arg) // v8.80
    {
        auto *self = static_cast<CoverCache *>(arg);
        ::psplay::log::thread_enter("cover_net");
        for (;;)
        {
            std::string url, root;
            ::pthread_mutex_lock(&self->mx_);
            while (self->net_q_.empty()) ::pthread_cond_wait(&self->cv_, &self->mx_);
            url = self->net_q_.front();
            self->net_q_.pop_front();
            root = self->root_net_;
            ::pthread_mutex_unlock(&self->mx_);
            if (root.empty()) continue;
            const std::string path = root + disk_name(url);
            struct stat st {};
            if (::stat(path.c_str(), &st) == 0 && st.st_size >= 100) continue;
            fetch(url, path);
        }
        return nullptr;
    }
    static void trim_disk(const std::string &dir)
    {''')
c = rep(c, '''        if (static_cast<int>(files.size()) <= kDiskMax)
            return;
        std::sort(files.begin(), files.end());''', '''        { // v8.80: size cap too (512 MB, trimmed to 80%)
            std::vector<std::pair<time_t, std::pair<std::string, long long>>> bysz;
            long long total = 0;
            for (const auto &f : files) { struct stat st {}; const long long sz = ::stat(f.second.c_str(), &st) == 0 ? st.st_size : 0; total += sz; bysz.push_back({f.first, {f.second, sz}}); }
            if (total > kDiskMaxBytes)
            {
                std::sort(bysz.begin(), bysz.end());
                std::size_t k = 0;
                for (; k < bysz.size() && total > kDiskMaxBytes * 8 / 10; ++k) { std::remove(bysz[k].second.first.c_str()); total -= bysz[k].second.second; }
                PPL_I("covers", "cache disco: %zu copertine rimosse per spazio (%lld MB restano)", k, total >> 20);
                return;
            }
        }
        if (static_cast<int>(files.size()) <= kDiskMax)
            return;
        std::sort(files.begin(), files.end());''')
c = rep(c, '''    static constexpr int kDiskMax = 5000, kDiskKeep = 4000;''', '''    static constexpr int kDiskMax = 5000, kDiskKeep = 4000;
    static constexpr long long kDiskMaxBytes = 512LL << 20; // v8.80''')
c = rep(c, '''        root_ = root;''', '''        root_ = root;
        root_net_ = root; // v8.80: read by the net workers under mx_''')
c = rep(c, '''    std::string trim_dir_;  // sotto mx_''', '''    std::string trim_dir_;  // sotto mx_
    std::string root_net_;  // v8.80: sotto mx_
    std::deque<std::string> net_q_;              // v8.80: download-only queue
    std::unordered_set<std::string> net_seen_;''')
if '#include <unistd.h>' not in c:
    c = c.replace('#pragma once', '#pragma once\n#include <unistd.h>', 1)
save('src/psplay/cover_cache.hpp', c)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                for (int i = row0 * cols; i < total && i < (row0 + rows_vis) * cols; ++i)''', '''                if (row0 != shop_pf_row_) // v8.80: the next 4 rows go to the disk cache ahead of time
                {
                    shop_pf_row_ = row0;
                    for (int k = (row0 + rows_vis) * cols; k < total && k < (row0 + rows_vis + 4) * cols; ++k)
                        psplay::CoverCache::get().prefetch_disk(shop_items_[static_cast<std::size_t>(k)].poster);
                }
                for (int i = row0 * cols; i < total && i < (row0 + rows_vis) * cols; ++i)''')
s = rep(s, '''                std::vector<std::string> names{name};
                const std::size_t p1 = name.find(')');
                if (p1 != std::string::npos && p1 + 1 < name.size())
                    names.push_back(name.substr(0, p1 + 1)); // "Gioco (USA) (Rev 1)" -> "Gioco (USA)"''', '''                std::vector<std::string> names{name};
                const std::size_t p1 = name.find(')');
                if (p1 != std::string::npos && p1 + 1 < name.size())
                    names.push_back(name.substr(0, p1 + 1)); // "Gioco (USA) (Rev 1)" -> "Gioco (USA)"
                for (const std::string &v : rom_name_variants(name)) // v8.80: GoodTools names and names without a region
                    if (std::find(names.begin(), names.end(), v) == names.end()) names.push_back(v);''')
impl = r'''    // ================= v8.80: ROM names for libretro-thumbnails =================
    static std::vector<std::string> rom_name_variants(const std::string &name)
    {
        std::string base, tags; // "Game (U) [!]" -> base "Game", region code "U"
        std::string region;
        {
            std::string n = name;
            for (std::size_t a; (a = n.find('[')) != std::string::npos;) { const std::size_t b = n.find(']', a); n.erase(a, b == std::string::npos ? std::string::npos : b - a + 1); }
            const std::size_t p = n.find('(');
            base = n.substr(0, p);
            if (p != std::string::npos) { const std::size_t q = n.find(')', p); region = n.substr(p + 1, q == std::string::npos ? std::string::npos : q - p - 1); }
            while (!base.empty() && base.back() == ' ') base.pop_back();
        }
        std::vector<std::string> out;
        if (base.empty()) return out;
        static const std::pair<const char *, const char *> kGood[] = {{"U", "USA"}, {"E", "Europe"}, {"J", "Japan"}, {"UE", "USA, Europe"}, {"EU", "USA, Europe"},
                                                                     {"JU", "Japan, USA"}, {"JUE", "World"}, {"W", "World"}, {"F", "France"}, {"G", "Germany"},
                                                                     {"S", "Spain"}, {"I", "Italy"}, {"K", "Korea"}, {"A", "Australia"}};
        bool mapped = false;
        for (const auto &g : kGood)
            if (region == g.first) { out.push_back(base + " (" + g.second + ")"); mapped = true; }
        if (!mapped && !region.empty()) out.push_back(base + " (" + region + ")"); // already a long region name, without the other tags
        for (const char *r : {"USA", "World", "Europe", "USA, Europe", "Japan"}) // no region or not found: the usual ones
        {
            const std::string v = base + " (" + r + ")";
            if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
        }
        return out;
    }
'''
s = rep(s, '    // ================= v8.79: web panel bridge (commands and snapshots) =================', impl + '    // ================= v8.79: web panel bridge (commands and snapshots) =================')
s = rep(s, '''    mutable float hh_scroll_ = 0.0f; // v8.70: homebrew shop grid''', '''    mutable float hh_scroll_ = 0.0f; // v8.70: homebrew shop grid
    mutable int shop_pf_row_ = -1;   // v8.80: last shop row prefetched from''')
s = rep(s, '''                    for (const std::string &n : names)
                    {
                        std::string body;
                        const std::string url = "https://thumbnails.libretro.com/" + syse + "/" + kind + "/" + lr(n) + ".png";''', '''                    for (std::size_t ni = 0; ni < names.size() && (ni < 2 || std::strcmp(kind, "Named_Boxarts") == 0); ++ni) // v8.80: variants for box art only
                    {
                        const std::string &n = names[ni];
                        std::string body;
                        const std::string url = "https://thumbnails.libretro.com/" + syse + "/" + kind + "/" + lr(n) + ".png";''')
save('src/concepts/psplay.cpp', s)
print('patch_v880_c_covers: ok')
