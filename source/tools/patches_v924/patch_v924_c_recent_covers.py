# v9.24 (c): Recent - no picture for music (user). Recent already showed thumbnails for local photos/videos and cached
#  stream covers; audio rows (the user's are MP3s on USB) had nothing. Now they use the Music covers of (b): the picture
#  inside the file or the one found by What's this song?. Opening Recent also queues its audio files for the cover reader
#  (they may not be in the Music list). Pictures load through CoverCache (decoded off the UI thread).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''    std::mutex mu_arts_mx_;                         // v9.24: Music row covers''', '''    mutable std::mutex mu_arts_mx_;                 // v9.24: Music row covers (read while drawing)''')
p = rep(p, '''    void mu_art_start()
    {
        if (music_.empty() || mu_art_running_.exchange(true))
            return;
        std::vector<std::string> todo;
        {
            std::lock_guard<std::mutex> lk(mu_arts_mx_);
            for (const auto &tr : music_)
                if (!mu_arts_.count(tr.second)) todo.push_back(tr.second);
        }''', '''    void mu_art_start(const std::vector<std::string> &extra = {})
    {
        if ((music_.empty() && extra.empty()) || mu_art_running_.exchange(true))
            return;
        std::vector<std::string> todo;
        {
            std::lock_guard<std::mutex> lk(mu_arts_mx_);
            for (const auto &tr : music_)
                if (!mu_arts_.count(tr.second)) todo.push_back(tr.second);
            for (const std::string &x : extra) // v9.24 (c): Recent audio files
                if (!mu_arts_.count(x) && std::find(todo.begin(), todo.end(), x) == todo.end()) todo.push_back(x);
        }''')
p = rep(p, '''        else if (page == Page::iptv)
        {
            iptv_preview_ = false;''', '''        else if (page == Page::recenti) // v9.24: covers for the audio files in Recent
        {
            std::vector<std::string> au;
            for (const auto &h : history_)
                if (h.second.rfind("http", 0) != 0 && fm_type(h.second, false) == FType::audio) au.push_back(h.second);
            mu_art_start(au);
        }
        else if (page == Page::iptv)
        {
            iptv_preview_ = false;''')
p = rep(p, '''            else
            {
                const std::string cov = psplay::cover_path(h.second); // copertina gia' in cache''', '''            else if (!remote && fm_type(h.second, false) == FType::audio) // v9.24: the track's cover (Music)
            {
                std::string art;
                {
                    std::lock_guard<std::mutex> lk(mu_arts_mx_);
                    const auto f = mu_arts_.find(h.second);
                    if (f != mu_arts_.end()) art = f->second;
                }
                if (!art.empty())
                {
                    tex = cc.texture_if_ready(art);
                    if (!tex) cc.texture(art);
                }
            }
            else
            {
                const std::string cov = psplay::cover_path(h.second); // copertina gia' in cache''')
save('src/concepts/psplay.cpp', p)
print('patch_v924_c_recent_covers: ok')
