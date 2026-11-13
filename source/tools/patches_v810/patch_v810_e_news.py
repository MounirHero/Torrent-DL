# v8.10 (e): scene news
# Settings > System > "Scene news": the latest headlines from the Wololo RSS feed (PS5/PS4
# homebrew, payloads, firmware), loaded in the background. Up/Down to choose, Cross opens the
# article in the system browser, Circle closes.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# control + label + group (index 55, at the end)
s = rep(s, '''            {T("Send logs to phone", "Invia i log al telefono"), &logqr_row_, 0, 0, kJbNames}, // v8.10''',
        '''            {T("Send logs to phone", "Invia i log al telefono"), &logqr_row_, 0, 0, kJbNames}, // v8.10
            {T("Scene news", "Notizie della scena"), &news_row_, 0, 0, kJbNames},           // v8.10''')
s = rep(s, '''        Row rows[55]; // v8.10: + send logs to phone''', '''        Row rows[56]; // v8.10: + send logs to phone, scene news''')
s = rep(s, '''        rows[54] = {T("Send logs to phone", "Invia i log al telefono"), ""}; // v8.10''',
        '''        rows[55] = {T("Scene news", "Notizie della scena"), ""}; // v8.10
        std::snprintf(rows[55].value, 32, "%s", T("Open", "Apri"));
        rows[54] = {T("Send logs to phone", "Invia i log al telefono"), ""}; // v8.10''')
s = rep(s, '''            {20, 49, 54, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54 logs QR)''',
        '''            {20, 49, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54 logs QR, 55 news)''')
s = rep(s, '''            else if (settings_sel_ == 54) // v8.10: logs to the phone''', '''            else if (settings_sel_ == 55) // v8.10: scene news
                news_open(feedback);
            else if (settings_sel_ == 54) // v8.10: logs to the phone''')
# state + fetch + draw
s = rep(s, '''    bool logqr_open_ = false; int logqr_row_ = 0; // v8.10''', r'''    bool logqr_open_ = false; int logqr_row_ = 0; // v8.10
    // v8.10: scene news (Wololo RSS)
    struct NewsItem { std::string title, link, date; };
    bool news_open_ = false;
    int news_row_ = 0, news_sel_ = 0;
    std::mutex news_mx_;
    std::vector<NewsItem> news_;
    std::atomic<int> news_state_{0}; // 0 idle, 1 loading, 2 ready, -1 failed
    static std::string rss_tag(const std::string &blk, const char *tag)
    {
        const std::string o = std::string("<") + tag + ">", c = std::string("</") + tag + ">";
        const std::size_t a = blk.find(o);
        if (a == std::string::npos) return "";
        const std::size_t b = blk.find(c, a);
        if (b == std::string::npos) return "";
        std::string v = blk.substr(a + o.size(), b - a - o.size());
        if (v.rfind("<![CDATA[", 0) == 0 && v.size() > 12) v = v.substr(9, v.size() - 12);
        for (const auto &e : std::vector<std::pair<std::string, std::string>>{
                 {"&amp;", "&"}, {"&#8217;", "'"}, {"&#8216;", "'"}, {"&#8220;", "\""}, {"&#8221;", "\""},
                 {"&#8211;", "-"}, {"&#8230;", "..."}, {"&quot;", "\""}, {"&#039;", "'"}})
            for (std::size_t p = v.find(e.first); p != std::string::npos; p = v.find(e.first, p))
                v.replace(p, e.first.size(), e.second);
        return v;
    }
    void news_open(app::Feedback &feedback)
    {
        news_open_ = true;
        news_sel_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
        if (news_state_.exchange(1) == 1) return;
        std::thread([this] {
            std::string body;
            const int st = psplay::http_get("https://wololo.net/feed/", body, 2 << 20);
            std::vector<NewsItem> out;
            std::size_t at = 0;
            while (st == 200 && out.size() < 25)
            {
                const std::size_t a = body.find("<item>", at);
                if (a == std::string::npos) break;
                const std::size_t b = body.find("</item>", a);
                if (b == std::string::npos) break;
                const std::string blk = body.substr(a, b - a);
                NewsItem it{rss_tag(blk, "title"), rss_tag(blk, "link"), rss_tag(blk, "pubDate")};
                if (it.date.size() > 16) it.date = it.date.substr(0, 16); // "Mon, 12 Oct 2026"
                if (!it.title.empty()) out.push_back(std::move(it));
                at = b + 7;
            }
            PPL_I("news", "feed: HTTP %d, %d articles", st, static_cast<int>(out.size()));
            std::lock_guard<std::mutex> lk(news_mx_);
            news_.swap(out);
            news_state_.store(news_.empty() ? -1 : 2);
        }).detach();
    }
    void news_update(const InputFrame &input, app::Feedback &feedback)
    {
        std::lock_guard<std::mutex> lk(news_mx_);
        const int n = static_cast<int>(news_.size());
        if (input.nav == Direction::down && news_sel_ < n - 1) { ++news_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && news_sel_ > 0) { --news_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::confirm) && news_sel_ < n)
        {
            const int rc = pp_sysbrowser_open(news_[static_cast<std::size_t>(news_sel_)].link.c_str());
            feedback.play(rc == 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
        }
        if (input.is_pressed(Action::back))
        {
            news_open_ = false;
            page_ate_back_ = true;
            feedback.play(audio::Cue::modal_close, 0.8f);
        }
    }
    void draw_news(gfx::DrawList &list) const
    {
        if (!news_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.86f));
        const Rect card{260, 100, 1400, 880};
        list.rounded_rect(card, 30, Color::rgb(0x0f1218, 0.98f));
        ui::text(list, fonts.display, T("Scene news", "Notizie della scena"), card.x + 60, card.y + 80, 40, kWhite);
        ui::text(list, fonts.regular, "wololo.net", card.x + card.w - 60, card.y + 80, 20,
                 kWhite.with_alpha(0.45f), gfx::Align::right);
        std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(news_mx_));
        const int st = news_state_.load();
        if (news_.empty())
        {
            ui::text(list, fonts.regular, st == -1 ? T("Feed not reachable", "Feed non raggiungibile")
                                                   : T("Loading...", "Caricamento..."),
                     card.cx(), card.cy(), 26, kWhite.with_alpha(0.6f), gfx::Align::center);
        }
        const int rows = 9, top = std::max(0, news_sel_ - rows + 1);
        for (int i = top; i < static_cast<int>(news_.size()) && i < top + rows; ++i)
        {
            const NewsItem &it = news_[static_cast<std::size_t>(i)];
            const Rect r{card.x + 40, card.y + 120 + (i - top) * 78.0f, card.w - 80, 70};
            const bool sel = i == news_sel_;
            if (sel) list.rounded_rect(r, 14, page_accent_.with_alpha(0.22f));
            const std::string t = fonts.semibold.font ? fonts.semibold.font->fit(it.title, 24, r.w - 40) : it.title;
            ui::text(list, sel ? fonts.semibold : fonts.regular, t.c_str(), r.x + 20, r.y + 32, 24,
                     sel ? kWhite : kWhite.with_alpha(0.82f));
            ui::text(list, fonts.regular, it.date.c_str(), r.x + 20, r.y + 58, 17, kWhite.with_alpha(0.45f));
        }
        draw_hint_line(list, fonts.regular,
                       T("Up/Down: choose  \xC2\xB7  Cross: read in the browser  \xC2\xB7  Circle: close",
                         "Su/Giu': scegli  \xC2\xB7  Croce: leggi nel browser  \xC2\xB7  Cerchio: chiudi"),
                       card.cx(), card.y + card.h - 30, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }''')
s = rep(s, '''            if (logqr_open_) // v8.10
            {''', '''            if (news_open_) { news_update(input, feedback); break; } // v8.10
            if (logqr_open_) // v8.10
            {''')
s = rep(s, '''        draw_wallpick_wrap(frame);     // v8.00''', '''        draw_wallpick_wrap(frame);     // v8.00
        draw_news(frame.overlay);      // v8.10''')
save('src/concepts/psplay.cpp', s)
print('patch_v810_e_news: ok')
