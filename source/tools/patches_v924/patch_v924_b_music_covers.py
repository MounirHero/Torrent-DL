# v9.24 (b): Music - a cover at the start of every row (user), like the PKG installer and the Payload Hub.
#  1) The picture stored inside the file (music_art::extract_cached, MP3/FLAC/M4A, v8.92 - used only for the playing
#     track until now), read by a background thread one track at a time (no USB reads on the UI thread), cached.
#  2) "As songs are recognised": What's this song? already asks AcoustID for release groups; the first group's id now
#     gives a Cover Art Archive picture (coverartarchive.org/release-group/<id>/front-250), remembered for that track in
#     /data/ps_play/cache/music_art/recognized.txt (used when the file has no picture of its own).
#  3) At most one new picture decoded per frame; a letter tile until it is ready.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/psplay/song_id.hpp')
s = rep(s, 'struct SongMatch { std::string title, artist, album; int score = 0; };',
           'struct SongMatch { std::string title, artist, album, cover; int score = 0; }; // v9.24: cover = Cover Art Archive URL')
s = rep(s, '''                    if (cJSON_IsString(rt)) m.album = rt->valuestring;''', '''                    if (cJSON_IsString(rt)) m.album = rt->valuestring;
                    const cJSON *rid = cJSON_GetObjectItem(cJSON_GetArrayItem(rg, 0), "id"); // v9.24: its cover
                    if (cJSON_IsString(rid) && std::strlen(rid->valuestring) == 36)
                        m.cover = std::string("https://coverartarchive.org/release-group/") + rid->valuestring + "/front-250";''')
if '#include <cstring>' not in s:
    s = s.replace('#pragma once\n', '#pragma once\n#include <cstring>\n', 1)
save('src/psplay/song_id.hpp', s)

p = load('src/concepts/psplay.cpp')
p = rep(p, '''                          (m.album.empty() ? "" : "  (" + m.album + ")") + "  " + std::to_string(m.score) + "%";
                    pp_webui_push_event(res.c_str());''', '''                          (m.album.empty() ? "" : "  (" + m.album + ")") + "  " + std::to_string(m.score) + "%";
                    pp_webui_push_event(res.c_str());
                    if (!m.cover.empty()) // v9.24: remember the recognised cover for this track
                    {
                        ::mkdir(psplay::dp("/data/ps_play/cache/music_art"), 0777);
                        if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/cache/music_art/recognized.txt"), "ab"))
                        {
                            std::fprintf(rf, "%s\\t%s\\n", src.c_str(), m.cover.c_str());
                            std::fclose(rf);
                        }
                        std::lock_guard<std::mutex> lk(mu_arts_mx_);
                        mu_arts_[src] = m.cover;
                    }''')
p = rep(p, '''    ui::ListView music_list_, pkg_list_;''', '''    ui::ListView music_list_, pkg_list_;
    std::mutex mu_arts_mx_;                         // v9.24: Music row covers
    std::map<std::string, std::string> mu_arts_;    // track -> local picture path or cover URL ("" = none)
    std::atomic<bool> mu_art_running_{false};
    std::set<std::string> mu_art_loaded_;
    int mu_art_budget_ = 1;''')
p = rep(p, '''        rebuild_keep(music_list_, std::move(v));''', '''        rebuild_keep(music_list_, std::move(v));
        mu_art_start(); // v9.24: covers for the rows, in the background''')
p = rep(p, '''    void music_rebuild()
    {''', '''    // v9.24: the cover of every track - the picture inside the file, else the one found by What's this song?
    void mu_art_start()
    {
        if (music_.empty() || mu_art_running_.exchange(true))
            return;
        std::vector<std::string> todo;
        {
            std::lock_guard<std::mutex> lk(mu_arts_mx_);
            for (const auto &tr : music_)
                if (!mu_arts_.count(tr.second)) todo.push_back(tr.second);
        }
        if (todo.empty()) { mu_art_running_.store(false); return; }
        std::thread([this, todo] {
            psplay::log::thread_enter("music_art");
            std::map<std::string, std::string> rec; // recognised covers
            if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/cache/music_art/recognized.txt"), "rb"))
            {
                char line[2048];
                while (std::fgets(line, sizeof line, rf))
                {
                    std::string l = line;
                    while (!l.empty() && (l.back() == '\\n' || l.back() == '\\r')) l.pop_back();
                    const std::size_t t = l.find('\\t');
                    if (t != std::string::npos) rec[l.substr(0, t)] = l.substr(t + 1);
                }
                std::fclose(rf);
            }
            int found = 0;
            for (const std::string &tr : todo)
            {
                std::string a = psplay::music_art::extract_cached(tr, psplay::dp("/data/ps_play/cache/music_art"));
                if (a.empty())
                {
                    const auto it = rec.find(tr);
                    if (it != rec.end()) a = it->second;
                }
                found += !a.empty();
                std::lock_guard<std::mutex> lk(mu_arts_mx_);
                mu_arts_[tr] = a;
            }
            PPL_I("music", "covers: %d of %zu tracks", found, todo.size());
            mu_art_running_.store(false);
        }).detach();
    }
    void music_rebuild()
    {''')
p = rep(p, '''            music_list_.set_bounds({kMargin, 250, 1080, 590}); // v8.75: higher (no top progress bar), clear of the mini player''', '''            music_list_.set_bounds({kMargin, 250, 1080, 590}); // v8.75: higher (no top progress bar), clear of the mini player
            music_list_.style.leading_width = 80.0f; // v9.24: the track cover before each row
            music_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                if (it.header || it.tag < 0 || it.tag >= static_cast<int>(music_.size()))
                    return;
                const float sz = std::min(54.0f, row.h - 12.0f);
                const gfx::Rect r{row.x + 14.0f, row.y + (row.h - sz) * 0.5f, sz, sz};
                std::string art;
                {
                    std::lock_guard<std::mutex> lk(mu_arts_mx_);
                    const auto f = mu_arts_.find(music_[static_cast<std::size_t>(it.tag)].second);
                    if (f != mu_arts_.end()) art = f->second;
                }
                std::uint32_t tex = 0;
                if (art.rfind("http", 0) == 0)
                    tex = psplay::CoverCache::get().texture(art);
                else if (!art.empty() && (mu_art_loaded_.count(art) || mu_art_budget_ > 0))
                {
                    if (mu_art_loaded_.insert(art).second) --mu_art_budget_; // one new decode per frame
                    tex = psplay::load_texture(art);
                }
                if (tex)
                    c.list.image(tex, r, gfx::kFullUv, kWhite, 8.0f);
                else
                {
                    c.list.rounded_rect(r, 8, page_accent_.with_alpha(0.35f));
                    const char ini[2] = {static_cast<char>(std::toupper(static_cast<unsigned char>(it.title.empty() ? '?' : it.title[0]))), 0};
                    ui::text(c.list, context_.fonts.semibold, ini, r.cx(), r.cy() + 9, 24, kWhite.with_alpha(0.85f), gfx::Align::center);
                }
            };''')
p = rep(p, '''        music_list_.update(fm_dt_);''', '''        music_list_.update(fm_dt_);
        mu_art_budget_ = 1; // v9.24''')
save('src/concepts/psplay.cpp', p)
print('patch_v924_b_music_covers: ok')
