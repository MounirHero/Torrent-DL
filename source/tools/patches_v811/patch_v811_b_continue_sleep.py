# v8.11 (b): Continue watching + gentle sleep timer
# Continue watching: resume.txt now also stores the length (path|seconds|duration; old lines
# without a duration still work). The Recent page shows a progress bar and "x min left" on
# every video you stopped halfway; reopening it resumes there (existing behaviour).
# Gentle sleep: in the last 60 seconds of the sleep timer the volume fades out and the screen
# dims slowly, instead of stopping at once. Volume is restored right after the pause.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) save the duration with the position
s = rep(s, '''                    lines.push_back(media_path_ + "|" +
                                    std::to_string(static_cast<int>(video_.position())));''',
        '''                    lines.push_back(media_path_ + "|" +
                                    std::to_string(static_cast<int>(video_.position())) + "|" +
                                    std::to_string(static_cast<int>(video_.duration()))); // v8.11''')

# 2) Recent: progress from resume.txt (cached, re-read every 2 s)
s = rep(s, '''    void draw_recenti(gfx::DrawList &list) const
    {''', '''    // v8.11: positions saved in resume.txt (path -> seconds, duration)
    mutable std::map<std::string, std::pair<int, int>> resume_cache_;
    mutable double resume_cache_t_ = -10.0;
    const std::pair<int, int> *resume_of(const std::string &path) const
    {
        if (clock_ - resume_cache_t_ > 2.0)
        {
            resume_cache_t_ = clock_;
            resume_cache_.clear();
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/resume.txt"), "rb"))
            {
                char ln[1200];
                while (std::fgets(ln, sizeof(ln), f))
                {
                    std::string l = ln;
                    while (!l.empty() && (l.back() == '\\n' || l.back() == '\\r')) l.pop_back();
                    const std::size_t b2 = l.rfind('|');
                    if (b2 == std::string::npos) continue;
                    std::size_t b1 = l.rfind('|', b2 - 1);
                    int pos, dur = 0;
                    std::string p;
                    if (b1 == std::string::npos || b2 == 0) { p = l.substr(0, b2); pos = std::atoi(l.c_str() + b2 + 1); }
                    else
                    {
                        // path|pos|dur (new) or a path that contains '|' followed by |pos (old)
                        const std::string mid = l.substr(b1 + 1, b2 - b1 - 1);
                        const bool num = !mid.empty() && mid.find_first_not_of("0123456789") == std::string::npos;
                        if (num) { p = l.substr(0, b1); pos = std::atoi(mid.c_str()); dur = std::atoi(l.c_str() + b2 + 1); }
                        else { p = l.substr(0, b2); pos = std::atoi(l.c_str() + b2 + 1); }
                    }
                    resume_cache_[p] = {pos, dur};
                }
                std::fclose(f);
            }
        }
        auto it = resume_cache_.find(path);
        return it == resume_cache_.end() ? nullptr : &it->second;
    }
    void draw_recenti(gfx::DrawList &list) const
    {''')
s = rep(s, '''            ui::text(list, fonts.regular, remote ? T("stream", "stream") : T("local", "locale"),
                     row.x + row.w - 24, row.y + 34, 20, kWhite.with_alpha(0.45f), gfx::Align::right);''',
        '''            ui::text(list, fonts.regular, remote ? T("stream", "stream") : T("local", "locale"),
                     row.x + row.w - 24, row.y + 34, 20, kWhite.with_alpha(0.45f), gfx::Align::right);
            // v8.11: Continue watching - progress and time left
            if (const auto *rp = resume_of(h.second))
                if (rp->first > 10)
                {
                    const Rect bar{th.x, th.y + th.h - 6, th.w, 6};
                    list.rounded_rect(bar, 3, Color::rgb(0x000000, 0.6f));
                    if (rp->second > 0)
                    {
                        const float fr = std::clamp(rp->first / static_cast<float>(rp->second), 0.0f, 1.0f);
                        list.rounded_rect({bar.x, bar.y, bar.w * fr, bar.h}, 3, page_accent_);
                        const int left = std::max(0, rp->second - rp->first) / 60;
                        char t[64];
                        std::snprintf(t, sizeof(t), "%s  \\xC2\\xB7  %d %s", T("Continue", "Continua"), left,
                                      T("min left", "min rimasti"));
                        ui::text(list, fonts.semibold, t, row.x + row.w - 24, row.y + 64, 18, page_accent_,
                                 gfx::Align::right);
                    }
                    else
                        ui::text(list, fonts.semibold, T("Continue", "Continua"), row.x + row.w - 24, row.y + 64, 18,
                                 page_accent_, gfx::Align::right);
                }''')

# 3) gentle sleep: fade the last 60 s, then pause and restore the volume
s = rep(s, '''        // sleep timer
        if (sleep_at_ > 0 && std::time(nullptr) >= sleep_at_)
        {
            sleep_at_ = 0;''', '''        // v8.11: gentle sleep - fade volume and dim the screen in the last 60 s
        sleep_dim_ = 0.0f;
        if (sleep_at_ > 0 && context_.mixer)
        {
            const double left = std::difftime(sleep_at_, std::time(nullptr));
            if (left < 60.0 && left > 0.0)
            {
                const float k = static_cast<float>(left / 60.0);
                context_.mixer->set_stream_gain(1, k, 0.2f);
                context_.mixer->set_stream_gain(0, k * context_.settings.music_volume / 10.0f, 0.2f);
                sleep_dim_ = (1.0f - k) * 0.75f;
                sleep_fading_ = true;
            }
        }
        // sleep timer
        if (sleep_at_ > 0 && std::time(nullptr) >= sleep_at_)
        {
            sleep_at_ = 0;
            if (sleep_fading_ && context_.mixer) // v8.11: restore the volume for next time
            {
                sleep_fading_ = false;
                context_.mixer->set_stream_gain(1, 1.0f, 0.5f);
                context_.mixer->set_stream_gain(0, context_.settings.music_volume / 10.0f, 0.5f);
            }''')
s = rep(s, '''    std::time_t sleep_at_ = 0;''', '''    std::time_t sleep_at_ = 0;
    float sleep_dim_ = 0.0f;     // v8.11: screen dimming while the sleep timer fades
    bool sleep_fading_ = false;''')
s = rep(s, '''        draw_hints(frame.overlay);
        // v7.34: tolta la scritta''', '''        draw_hints(frame.overlay);
        if (sleep_dim_ > 0.01f) // v8.11: gentle sleep
            frame.overlay.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                                       Color::rgb(0x000000, sleep_dim_));
        // v7.34: tolta la scritta''')
save('src/concepts/psplay.cpp', s)
print('patch_v811_b_continue_sleep: ok')
