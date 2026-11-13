# v8.67 (a): Jailbreak News - its own home tile (the user's icon, white on black like the others) and page.
#  - Feeds: wololo.net, PSX-Place and PSXHax (standard XenForo RSS) plus any URL in config/news_feeds.txt (one per line;
#    when the file exists it replaces the defaults). RSS and Atom; fetched in a worker; merged and sorted by date.
#  - Picture of each story: media:content, media:thumbnail, an image enclosure, or the first <img> of the article text.
#  - Google-News-like layout: the top story large with picture and preview, the others as cards on two columns with
#    picture, title, source and "how long ago". Cross opens the article in the console browser, Triangle refreshes
#    (also automatic every 30 minutes). Settings > Network > Scene news now opens this page.
import io, os, shutil, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for d in ('assets/icons', 'assets/icons/mono'):
    shutil.copyfile(os.path.join(HERE, 'files', 'news.jpg'), os.path.join(ROOT, d, 'news.jpg'))
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    archview, // v7.87: contenuto archivio
};''', '''    archview, // v7.87: contenuto archivio
    news,     // v8.67: Jailbreak News
};''')
s = rep(s, '''            "PKG Install", "Settings", "Wine (PC)", "Ladybird"};''', '''            "PKG Install", "Settings", "Wine (PC)", "Ladybird", "Jailbreak News"};''')
s = rep(s, '''            "pkg", "settings", "wine", "browser"};
        for (int i = 0; i < 17; ++i)''', '''            "pkg", "settings", "wine", "browser", "news"};
        for (int i = 0; i < 18; ++i)''')
s = rep(s, '''        // v7.54: Wine, nella lista che la home mostra davvero (questa viene ricostruita qui)''', '''        tm.tiles.push_back({"Jailbreak News", "PS5 and PS4 scene news with pictures", Color::rgb(0x2e86c1), Page::news, // v8.67
                            FilesMode::all, {{"Wololo, PSX-Place, PSXHax", d}, {"Your feeds: config/news_feeds.txt", d}}, "Tools", ""});
        // v7.54: Wine, nella lista che la home mostra davvero (questa viene ricostruita qui)''')
s = rep(s, '''            else if (settings_sel_ == 55) // v8.10: scene news
                news_open(feedback);''', '''            else if (settings_sel_ == 55) // v8.10: scene news (v8.67: the Jailbreak News page)
                open_page(Page::news, feedback);''')
s = rep(s, '''            case Page::emuplay:
                draw_emuplay(list);''', '''            case Page::news:
                draw_news_page(list); // v8.67
                break;
            case Page::emuplay:
                draw_emuplay(list);''')
s = rep(s, '''        case Page::emuplay:
            update_emuplay(input, feedback);''', '''        case Page::news:
            news_page_update(input, feedback); // v8.67
            break;
        case Page::emuplay:
            update_emuplay(input, feedback);''')
impl = r'''    // ================= v8.67: Jailbreak News =================
    struct NwItem { std::string title, link, img, source, snippet; long long t = 0; };
    std::vector<NwItem> nw_items_;
    std::mutex nw_mx_;
    std::atomic<int> nw_state_{0}; // 0 never, 1 loading, 2 ready
    std::string nw_note_;
    int nw_sel_ = 0;
    double nw_loaded_t_ = -1e9;
    mutable float nw_scroll_ = 0.0f;
    static std::vector<std::string> nw_feeds()
    {
        std::vector<std::string> v;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/news_feeds.txt"), "rb"))
        {
            char ln[1024];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (std::strncmp(ln, "http", 4) == 0) v.push_back(ln); }
            std::fclose(f);
        }
        if (v.empty()) v = {"https://wololo.net/feed/", "https://www.psx-place.com/forums/-/index.rss", "https://www.psxhax.com/forums/-/index.rss"};
        return v;
    }
    static std::string nw_inner(const std::string &blk, const char *tag) // text of <tag ...>...</tag>, CDATA unwrapped
    {
        const std::string o = std::string("<") + tag, c = std::string("</") + tag + ">";
        std::size_t a = 0;
        while ((a = blk.find(o, a)) != std::string::npos)
        {
            const char nx = a + o.size() < blk.size() ? blk[a + o.size()] : 0;
            if (nx == '>' || nx == ' ' || nx == '\t' || nx == '\n') break;
            a += o.size();
        }
        if (a == std::string::npos) return "";
        const std::size_t gt = blk.find('>', a);
        if (gt == std::string::npos || blk[gt - 1] == '/') return "";
        const std::size_t e = blk.find(c, gt);
        if (e == std::string::npos) return "";
        std::string t = blk.substr(gt + 1, e - gt - 1);
        const std::size_t cd = t.find("<![CDATA[");
        if (cd != std::string::npos) { const std::size_t ce = t.find("]]>", cd); t = t.substr(cd + 9, ce == std::string::npos ? std::string::npos : ce - cd - 9); }
        return t;
    }
    static std::string nw_attr(const std::string &blk, const char *tag, const char *attr, std::size_t from = 0)
    {
        const std::size_t a = blk.find(std::string("<") + tag, from);
        if (a == std::string::npos) return "";
        const std::size_t e = blk.find('>', a);
        const std::string t = blk.substr(a, e == std::string::npos ? std::string::npos : e - a);
        for (const char q : {'"', '\''})
        {
            const std::size_t p = t.find(std::string(attr) + "=" + q);
            if (p != std::string::npos)
            {
                const std::size_t s0 = p + std::strlen(attr) + 2, s1 = t.find(q, s0);
                if (s1 != std::string::npos) return t.substr(s0, s1 - s0);
            }
        }
        return "";
    }
    static std::string nw_text(const std::string &html) // tags removed, common entities decoded, spaces collapsed
    {
        std::string o;
        bool tag = false;
        for (std::size_t i = 0; i < html.size(); ++i)
        {
            const char c = html[i];
            if (c == '<') { tag = true; continue; }
            if (c == '>') { tag = false; o += ' '; continue; }
            if (tag) continue;
            if (c == '&')
            {
                const std::size_t sc = html.find(';', i);
                if (sc != std::string::npos && sc - i <= 8)
                {
                    const std::string e = html.substr(i + 1, sc - i - 1);
                    const char *r = e == "amp" ? "&" : e == "lt" ? "<" : e == "gt" ? ">" : e == "quot" ? "\"" : e == "#39" || e == "apos" || e == "#8217" || e == "#8216" ? "'"
                                  : e == "#8220" || e == "#8221" ? "\"" : e == "#8211" || e == "#8212" ? "-" : e == "nbsp" || e == "#160" ? " " : e == "#8230" ? "..." : nullptr;
                    if (r) { o += r; i = sc; continue; }
                }
            }
            o += c;
        }
        std::string r;
        for (const char c : o) { if ((c == ' ' || c == '\n' || c == '\r' || c == '\t') && (r.empty() || r.back() == ' ')) continue; r += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c; }
        while (!r.empty() && r.back() == ' ') r.pop_back();
        return r;
    }
    static long long nw_time(const std::string &d) // RFC 822 (RSS) or ISO 8601 (Atom), UTC
    {
        int Y = 0, M = 0, D = 0, h = 0, mi = 0, se = 0;
        if (d.size() >= 19 && d[4] == '-' && d[7] == '-') std::sscanf(d.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &mi, &se);
        else
        {
            char mon[8] = "";
            const char *p = std::strchr(d.c_str(), ',');
            std::sscanf(p ? p + 1 : d.c_str(), " %d %3s %d %d:%d:%d", &D, mon, &Y, &h, &mi, &se);
            static const char *kM = "JanFebMarAprMayJunJulAugSepOctNovDec";
            const char *f = mon[0] ? std::strstr(kM, mon) : nullptr;
            M = f ? static_cast<int>((f - kM) / 3) + 1 : 0;
        }
        if (Y < 1970 || M < 1) return 0;
        const int y = Y - (M <= 2), era = y / 400, yoe = y - era * 400, mp = (M + 9) % 12; // days from civil (Howard Hinnant)
        const int doy = (153 * mp + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        const long long days = static_cast<long long>(era) * 146097 + doe - 719468;
        return days * 86400 + h * 3600 + mi * 60 + se;
    }
    static void nw_parse(const std::string &xml, const std::string &source, std::vector<NwItem> &out)
    {
        const bool atom = xml.find("<entry") != std::string::npos && xml.find("<item") == std::string::npos;
        const char *open = atom ? "<entry" : "<item", *close = atom ? "</entry>" : "</item>";
        for (std::size_t a = xml.find(open); a != std::string::npos && out.size() < 400; a = xml.find(open, a + 4))
        {
            const std::size_t e = xml.find(close, a);
            if (e == std::string::npos) break;
            const std::string b = xml.substr(a, e - a);
            NwItem it;
            it.title = nw_text(nw_inner(b, "title"));
            it.link = atom ? nw_attr(b, "link", "href") : nw_text(nw_inner(b, "link"));
            it.t = nw_time(nw_text(nw_inner(b, atom ? "updated" : "pubDate")));
            if (!it.t && atom) it.t = nw_time(nw_text(nw_inner(b, "published")));
            const std::string body = nw_inner(b, "content:encoded") + nw_inner(b, "description") + nw_inner(b, "content") + nw_inner(b, "summary");
            std::string dec = body; // HTML inside the feed may be entity-escaped: decode it before removing the tags
            for (std::size_t p; (p = dec.find("&lt;")) != std::string::npos;) dec.replace(p, 4, "<");
            for (std::size_t p; (p = dec.find("&gt;")) != std::string::npos;) dec.replace(p, 4, ">");
            for (std::size_t p; (p = dec.find("&quot;")) != std::string::npos;) dec.replace(p, 6, "\"");
            it.img = nw_attr(b, "media:content", "url");
            if (it.img.empty()) it.img = nw_attr(b, "media:thumbnail", "url");
            if (it.img.empty() && nw_attr(b, "enclosure", "type").rfind("image", 0) == 0) it.img = nw_attr(b, "enclosure", "url");
            if (it.img.empty()) it.img = nw_attr(dec, "img", "src");
            if (it.img.rfind("http", 0) != 0) it.img.clear();
            std::string sn = nw_text(dec);
            if (sn.size() > 260) { sn.resize(260); sn += "..."; }
            it.snippet = sn;
            it.source = source;
            if (!it.title.empty() && !it.link.empty()) out.push_back(std::move(it));
        }
    }
    void nw_fetch()
    {
        if (nw_state_.exchange(1) == 1) return;
        nw_loaded_t_ = clock_;
        std::thread([this] {
            psplay::log::thread_enter("news_fetch");
            std::vector<NwItem> all;
            int ok = 0, bad = 0;
            for (const std::string &u : nw_feeds())
            {
                std::string body;
                const int st = psplay::http_get(u, body, 4 << 20);
                std::string host = u.substr(u.find("://") + 3);
                host = host.substr(0, host.find('/'));
                if (host.rfind("www.", 0) == 0) host.erase(0, 4);
                const std::size_t before = all.size();
                if (st >= 200 && st < 400) nw_parse(body, host, all);
                if (all.size() > before) ++ok; else { ++bad; PPL_W("news", "feed %s: HTTP %d, %zu bytes, no stories", u.c_str(), st, body.size()); }
            }
            std::sort(all.begin(), all.end(), [](const NwItem &a, const NwItem &b) { return a.t > b.t; });
            if (all.size() > 80) all.resize(80);
            PPL_I("news", "%zu stories from %d feeds (%d without stories)", all.size(), ok, bad);
            std::lock_guard<std::mutex> lk(nw_mx_);
            nw_items_ = std::move(all);
            nw_note_ = bad ? std::to_string(bad) + T(" source(s) not reachable", " fonte/i non raggiungibili") : "";
            nw_state_.store(2);
        }).detach();
    }
    static std::string nw_ago(long long t)
    {
        if (t <= 0) return "";
        const long long d = static_cast<long long>(std::time(nullptr)) - t;
        if (d < 3600) return std::to_string(std::max(1LL, d / 60)) + " min";
        if (d < 86400) return std::to_string(d / 3600) + " h";
        return std::to_string(d / 86400) + " d";
    }
    void news_page_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (nw_state_.load() == 0 || (nw_state_.load() == 2 && clock_ - nw_loaded_t_ > 1800.0)) nw_fetch();
        if (input.is_pressed(Action::north)) { nw_state_.store(0); nw_fetch(); feedback.play(audio::Cue::toggle, 0.85f); }
        int n;
        std::string link;
        {
            std::lock_guard<std::mutex> lk(nw_mx_);
            n = static_cast<int>(nw_items_.size());
            if (nw_sel_ >= n) nw_sel_ = std::max(0, n - 1);
            if (n) link = nw_items_[static_cast<std::size_t>(nw_sel_)].link;
        }
        if (n == 0) return;
        const int old = nw_sel_;
        if (nw_sel_ == 0) { if (input.nav == Direction::down || input.nav == Direction::right) nw_sel_ = std::min(1, n - 1); }
        else
        {
            const int col = (nw_sel_ - 1) % 2;
            if (input.nav == Direction::right && col == 0 && nw_sel_ + 1 < n) ++nw_sel_;
            if (input.nav == Direction::left && col == 1) --nw_sel_;
            if (input.nav == Direction::down && nw_sel_ + 2 < n) nw_sel_ += 2;
            if (input.nav == Direction::up) nw_sel_ = nw_sel_ <= 2 ? 0 : nw_sel_ - 2;
        }
        if (nw_sel_ != old) feedback.play(audio::Cue::focus, 0.8f);
        if (input.is_pressed(Action::confirm) && !link.empty())
        {
            const int rc = pp_sysbrowser_open(link.c_str());
            if (rc < 0) store_note_ = std::string(T("Could not open the browser: ", "Impossibile aprire il browser: ")) + link;
            feedback.play(audio::Cue::open, 0.9f);
        }
    }
    void draw_nw_pic(gfx::DrawList &list, const NwItem &it, const Rect &r, float radius) const
    {
        std::uint32_t tex = 0;
        if (!it.img.empty())
        {
            auto &cc = psplay::CoverCache::get();
            tex = cc.texture_if_ready(it.img);
            if (!tex) cc.texture(it.img);
        }
        if (tex) { list.image(tex, r, gfx::kFullUv, kWhite, radius); return; }
        list.gradient_rect(r, radius, gfx::mix(page_accent_, Color::rgb(0x0b0e17), 0.35f), Color::rgb(0x0b0e17));
        ui::text(list, context_.fonts.semibold, it.source.c_str(), r.cx(), r.cy() + 8, 22, kWhite.with_alpha(0.5f), gfx::Align::center);
    }
    void draw_news_page(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        page_header(list, "Tools", "Jailbreak News");
        std::vector<NwItem> items;
        std::string note;
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(nw_mx_));
            items = nw_items_;
            note = nw_note_;
        }
        const int st = nw_state_.load();
        std::string sub = std::to_string(items.size()) + T(" stories", " notizie") + "  \xC2\xB7  " + T("X: read  \xC2\xB7  Triangle: refresh", "X: leggi  \xC2\xB7  Triangolo: aggiorna");
        if (st == 1) sub = T("Updating...", "Aggiornamento...");
        if (!note.empty()) sub += "  \xC2\xB7  " + note;
        ui::text(list, fonts.regular, sub.c_str(), kMargin, 258, 21, kWhite.with_alpha(0.55f));
        if (items.empty())
        {
            ui::text(list, fonts.regular, st == 1 ? T("Loading the news...", "Carico le notizie...")
                                                  : T("No news: check the connection or config/news_feeds.txt", "Nessuna notizia: controlla la rete o config/news_feeds.txt"),
                     kMargin, 360, 26, kWhite.with_alpha(0.5f));
            return;
        }
        // scroll so the selected story is visible
        constexpr float hero_h = 400.0f, card_h = 190.0f, gap = 22.0f, top = 300.0f;
        const float sel_y = nw_sel_ == 0 ? 0.0f : hero_h + gap + ((nw_sel_ - 1) / 2) * (card_h + gap);
        const float want = std::clamp(sel_y - 120.0f, 0.0f, 1e6f);
        nw_scroll_ += (want - nw_scroll_) * 0.18f;
        list.push_clip({0, top - 6, 1920, 1080 - top + 6});
        { // top story
            const NwItem &it = items[0];
            const Rect r{kMargin - 10, top - nw_scroll_, 1760, hero_h};
            const bool sel = nw_sel_ == 0;
            if (sel) list.glow(r, 24, 30, page_accent_.with_alpha(0.45f));
            list.rounded_rect(r, 22, Color::rgb(0x0b0e17, 0.92f));
            draw_nw_pic(list, it, {r.x, r.y, 711, r.h}, 22.0f);
            ui::text(list, fonts.semibold, (it.source + "  \xC2\xB7  " + nw_ago(it.t)).c_str(), r.x + 750, r.y + 50, 20, page_accent_);
            ui::paragraph(list, fonts.display, it.title.c_str(), r.x + 750, r.y + 100, 34, r.w - 790, 44, kWhite, 3);
            ui::paragraph(list, fonts.regular, it.snippet.c_str(), r.x + 750, r.y + 260, 20, r.w - 790, 28, kWhite.with_alpha(0.6f), 4);
            if (sel) list.bordered_rect(r, 22, Color::rgb(0x000000, 0.0f), 3, page_accent_);
        }
        for (int i = 1; i < static_cast<int>(items.size()); ++i)
        {
            const int col = (i - 1) % 2, row = (i - 1) / 2;
            const Rect r{kMargin - 10 + col * 890.0f, top - nw_scroll_ + hero_h + gap + row * (card_h + gap), 870, card_h};
            if (r.y > 1080 || r.y + r.h < top - 10) continue;
            const NwItem &it = items[static_cast<std::size_t>(i)];
            const bool sel = i == nw_sel_;
            if (sel) list.glow(r, 20, 24, page_accent_.with_alpha(0.4f));
            list.rounded_rect(r, 18, Color::rgb(0x0b0e17, 0.9f));
            draw_nw_pic(list, it, {r.x, r.y, 338, r.h}, 18.0f);
            ui::paragraph(list, sel ? fonts.semibold : fonts.regular, it.title.c_str(), r.x + 362, r.y + 44, 23, r.w - 384, 31, kWhite, 3);
            ui::text(list, fonts.regular, (it.source + "  \xC2\xB7  " + nw_ago(it.t)).c_str(), r.x + 362, r.y + r.h - 24, 18, kWhite.with_alpha(0.5f));
            if (sel) list.bordered_rect(r, 18, Color::rgb(0x000000, 0.0f), 3, page_accent_);
        }
        list.pop_clip();
    }
'''
s = rep(s, '    // ================= v8.66: torrent sections =================', impl + '    // ================= v8.66: torrent sections =================')
save('src/concepts/psplay.cpp', s)
print('patch_v867_a_news: ok')
