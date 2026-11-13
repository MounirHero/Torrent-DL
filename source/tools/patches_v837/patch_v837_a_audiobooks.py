# v8.37 (a): audiobooks and long audio remember where you stopped (idea 32)
#  - Any audio file of 20 minutes or more (audiobooks, long podcasts, mixes) and every .m4b keeps a
#    bookmark: the position is saved every 10 s while it plays and when it stops
#    (/data/ps_play/stats/bookmarks.txt). Playing it again resumes there ("Resumed at 1:23:45").
#    Near the end (last 30 s) the bookmark is cleared, so a finished book starts over.
#  - .m4b (the usual audiobook format) is now recognised as audio.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# .m4b as audio everywhere the audio extensions are listed
before = s.count('"wav", "wma"')
s = s.replace('"aac", "wav", "wma"}', '"aac", "wav", "wma", "m4b"}')
s = s.replace('"aac", "opus", "wma"}', '"aac", "opus", "wma", "m4b"}')
s = s.replace('ext == "m4a" || ext == "aac" || ext == "wav" || ext == "wma")', 'ext == "m4a" || ext == "aac" || ext == "wav" || ext == "wma" || ext == "m4b")')
assert s.count('m4b') >= 4, s.count('m4b')
# resume on play
s = rep(s, '''        record_history("audio", tr.first, tr.second);
        mu_note_.clear();
        mu_dirty_ = true;
        PPL_I("music", "play %s", tr.second.c_str());
        return true;''', '''        record_history("audio", tr.first, tr.second);
        mu_note_.clear();
        mu_dirty_ = true;
        PPL_I("music", "play %s", tr.second.c_str());
        bm_pending_ = bookmark_get(tr.second); // v8.37: resume once the length is known
        bm_t_ = 0;
        return true;''')
impl = r'''    // ================= v8.37: audiobook bookmarks =================
    int bm_pending_ = 0;   // seconds to resume at, applied when the file has started
    double bm_t_ = 0;
    std::map<std::string, int> bookmarks_;
    bool bookmarks_loaded_ = false;
    void bookmarks_load()
    {
        bookmarks_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/bookmarks.txt"), "rb"))
        {
            char ln[1200];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                char *tab = std::strrchr(ln, '\t');
                if (tab) { *tab = 0; bookmarks_[ln] = std::atoi(tab + 1); }
            }
            std::fclose(f);
        }
    }
    int bookmark_get(const std::string &p)
    {
        if (!bookmarks_loaded_) bookmarks_load();
        const auto it = bookmarks_.find(p);
        return it == bookmarks_.end() ? 0 : it->second;
    }
    void bookmark_set(const std::string &p, int sec)
    {
        if (!bookmarks_loaded_) bookmarks_load();
        if (sec <= 0) bookmarks_.erase(p); else bookmarks_[p] = sec;
        ::mkdir(psplay::dp("/data/ps_play/stats"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/bookmarks.txt"), "wb"))
        {
            for (const auto &kv : bookmarks_) std::fprintf(f, "%s\t%d\n", kv.first.c_str(), kv.second);
            std::fclose(f);
        }
    }
    static bool is_long_audio(const std::string &p, double dur)
    {
        return dur >= 20 * 60 || has_ext(p.c_str(), {"m4b"});
    }
    void bookmark_tick(double dt)
    {
        if (!bgm_on_ || bgm_path_.empty() || video_.opening()) return;
        const double dur = video_.duration(), pos = video_.position();
        if (dur <= 0) return;
        if (bm_pending_ > 0) // resume
        {
            if (is_long_audio(bgm_path_, dur) && bm_pending_ > 30 && bm_pending_ < dur - 30)
            {
                video_.seek_rel(bm_pending_ - pos);
                char t[64];
                std::snprintf(t, sizeof(t), "%s %d:%02d:%02d", T("Resumed at", "Ripreso da"), bm_pending_ / 3600,
                              (bm_pending_ / 60) % 60, bm_pending_ % 60);
                mu_note_ = t;
                store_note_ = t;
            }
            bm_pending_ = 0;
            return;
        }
        if (!is_long_audio(bgm_path_, dur)) return;
        bm_t_ += dt;
        if (bm_t_ < 10.0) return;
        bm_t_ = 0;
        bookmark_set(bgm_path_, pos > dur - 30 ? 0 : static_cast<int>(pos)); // finished -> start over next time
    }
'''
s = rep(s, '    // ================= v8.35: themes =================', impl + '    // ================= v8.35: themes =================')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        bookmark_tick(dt);   // v8.37: audiobook bookmarks''')
# save on stop too
s = rep(s, '''    void bgm_stop()
    {''', '''    void bgm_stop()
    {
        if (bgm_on_ && !bgm_path_.empty() && video_.duration() > 0 && is_long_audio(bgm_path_, video_.duration())) // v8.37
            bookmark_set(bgm_path_, video_.position() > video_.duration() - 30 ? 0 : static_cast<int>(video_.position()));''')
save('src/concepts/psplay.cpp', s)
print('patch_v837_a_audiobooks: ok')
