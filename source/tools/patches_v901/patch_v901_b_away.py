# v9.01 (b): "While you were away" instead of the What's new table at start (user, for beta1).
#  PS Play writes the time to config/last_seen.txt every 30 s (after its first minute). At the next start, files in the
#  download folder (and one level of sub-folders: torrents too) finished after that time - partial files left out -
#  are listed with their size. Nothing finished: no window at all. The What's new window is no longer shown (the
#  version is still recorded).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                if (!notes.empty())
                {
                    info_pending_title_ = std::string(T("What's new in ", "Novita' di ")) + me;
                    info_pending_body_ = notes;
                }
            }''', '''                (void)notes; // v9.01: no What's new window at start (user); the version is still recorded
            }
            { // v9.01: what finished in the background while PS Play was closed
                const std::string away = away_summary();
                if (!away.empty())
                {
                    info_pending_title_ = T("While you were away", "Mentre eri via");
                    info_pending_body_ = away;
                }
            }''')
helpers = r'''    // ================= v9.01: while you were away =================
    double seen_write_t_ = 0.0;
    void last_seen_tick() // the time PS Play was last open (every 30 s, after the first minute)
    {
        if (clock_ < 60.0 || clock_ - seen_write_t_ < 30.0) return;
        seen_write_t_ = clock_;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/last_seen.txt"), "wb")) { std::fprintf(f, "%ld\n", static_cast<long>(std::time(nullptr))); std::fclose(f); }
    }
    std::string away_summary() const
    {
        long since = 0;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/last_seen.txt"), "rb")) { if (std::fscanf(f, "%ld", &since) != 1) since = 0; std::fclose(f); }
        if (since <= 0) return "";
        std::vector<std::pair<long, std::string>> done; // mtime, "name  (size)"
        auto partial = [](const std::string &n) {
            for (const char *e : {".part", ".tmp", ".crdownload", ".aria2", ".!ut", ".!qb", ".download"})
                if (n.size() > std::strlen(e) && n.compare(n.size() - std::strlen(e), std::strlen(e), e) == 0) return true;
            return false;
        };
        std::function<void(const std::string &, int)> scan = [&](const std::string &dir, int depth) {
            DIR *d = ::opendir(dir.c_str());
            if (!d) return;
            while (dirent *e = ::readdir(d))
            {
                if (e->d_name[0] == '.') continue;
                const std::string full = dir + "/" + e->d_name;
                struct stat st {};
                if (::stat(full.c_str(), &st) != 0) continue;
                if (S_ISDIR(st.st_mode)) { if (depth > 0) scan(full, depth - 1); continue; }
                if (st.st_mtime <= since || st.st_size <= 0 || partial(e->d_name)) continue;
                done.push_back({static_cast<long>(st.st_mtime), std::string(e->d_name) + "  (" + shop_human_bytes(static_cast<unsigned long long>(st.st_size)) + ")"});
            }
            ::closedir(d);
        };
        scan(psplay::Downloader::kDir(), 1);
        if (done.empty()) return "";
        std::sort(done.begin(), done.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        std::string out = T("Finished downloading:\n", "Download completati:\n");
        for (std::size_t i = 0; i < done.size() && i < 12; ++i) out += "  \xE2\x80\xA2 " + done[i].second + "\n";
        if (done.size() > 12) out += std::string("  + ") + std::to_string(done.size() - 12) + T(" more in Downloads", " altri in Download");
        PPL_I("ui", "while you were away: %zu finished downloads", done.size());
        return out;
    }
'''
s = rep(s, '    void info_poll()\n', helpers + '    void info_poll()\n')
s = rep(s, '''        https_tick();            // v8.95: the HTTPS web panel''', '''        https_tick();            // v8.95: the HTTPS web panel
        last_seen_tick();        // v9.01: for "While you were away"''')
if '#include <functional>' not in s:
    s = s.replace('#include <algorithm>\n', '#include <algorithm>\n#include <functional>\n', 1)
save('src/concepts/psplay.cpp', s)
print('patch_v901_b_away: ok')
