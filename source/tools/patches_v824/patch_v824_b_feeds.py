# v8.24 (b): RSS feeds - series that download by themselves, podcasts
# Feeds are added from the phone (/svc page, "Feeds"), stored in /data/ps_play/config/feeds.txt
# as "series|URL|keywords" or "podcast|URL|".
#  - Series: every hour (first check a minute after start) each series feed is read; a new item
#    whose title contains all the keywords starts as a torrent (magnet link or .torrent file).
#    Items already started are remembered in feeds_seen.txt. A phone alert says what started.
#  - Podcasts: the radio panel on the Music page (Options) gets a third mode with Square:
#    Worldwide -> Italy -> Podcasts, listing the latest episodes of your podcast feeds.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# ---------- WebUI ----------
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/api/clip") == 0) { /* v8.24 */''', '''    if (strcmp(path, "/api/feeds") == 0) { /* v8.24: RSS feeds (series, podcasts) */
        const char *fp = PS_PLAY_CFG "/feeds.txt";
        if (is_post && body) {
            char op[8] = {0}, line[1200] = {0};
            query_param(body, "op", op, sizeof(op));
            query_param(body, "line", line, sizeof(line));
            for (char *c = line; *c; c++) if (*c == '\\n' || *c == '\\r') *c = ' ';
            static char all[16384];
            all[0] = 0;
            FILE *f = fopen(fp, "rb");
            if (f) { size_t n2 = fread(all, 1, sizeof(all) - 1, f); all[n2] = 0; fclose(f); }
            char out[17000]; out[0] = 0;
            for (char *ln = strtok(all, "\\n"); ln; ln = strtok(NULL, "\\n"))
                if (strcmp(ln, line) != 0) { strncat(out, ln, sizeof(out) - strlen(out) - 2); strcat(out, "\\n"); }
            if (strcmp(op, "add") == 0 && (strncmp(line, "series|", 7) == 0 || strncmp(line, "podcast|", 8) == 0))
            { strncat(out, line, sizeof(out) - strlen(out) - 2); strcat(out, "\\n"); }
            mkdir(PS_PLAY_CFG, 0777);
            f = fopen(fp, "wb");
            if (f) { fputs(out, f); fclose(f); }
            reply(fd, "200 OK", "text/plain", "ok\\n");
            goto cleanup;
        }
        static char txt[16384];
        txt[0] = 0;
        FILE *f = fopen(fp, "rb");
        if (f) { size_t n2 = fread(txt, 1, sizeof(txt) - 1, f); txt[n2] = 0; fclose(f); }
        reply(fd, "200 OK", "text/plain; charset=utf-8", txt);
        goto cleanup;
    }
    if (strcmp(path, "/api/clip") == 0) { /* v8.24 */''')
w = rep(w, '''            "<h1 style='margin-top:36px'>Stream proxy</h1>''', '''            "<h1 style='margin-top:36px'>Feeds</h1><p>Series: a torrent RSS feed and the words to look for "
            "(for example: the show name 1080p) - new episodes start by themselves. Podcast: an RSS feed - the "
            "episodes appear in the radio on the Music page.</p>"
            "<select id='ft'><option value='series'>Series (torrent RSS)</option><option value='podcast'>Podcast</option></select>"
            "<input id='fu' placeholder='https://... RSS feed' autocapitalize='off'><input id='fk' placeholder='words to match (series)'>"
            "<button onclick='fadd()'>Add feed</button><div id='fl'></div>"
            "<h1 style='margin-top:36px'>Stream proxy</h1>''')
C_FEEDS_JS = '            "function fl(){fetch(\'/api/feeds\').then(function(r){return r.text()}).then(function(t){var h=\'\';"\n            "t.split(\'\\\\n\').forEach(function(l){if(!l)return;h+=\'<p style=\\\\\'word-break:break-all\\\\\'>\'+l.replace(/</g,\'&lt;\')+"\n            "\' <a href=\\\\\'#\\\\\' onclick=\\\\\'fdel(this.dataset.l);return false\\\\\' data-l=\\\\\'\'+encodeURIComponent(l)+\'\\\\\'>remove</a></p>\'});"\n            "document.getElementById(\'fl\').innerHTML=h||\'<p>No feeds yet.</p>\'})}"\n            "function fpost(op,l){return fetch(\'/api/feeds\',{method:\'POST\',headers:{\'Content-Type\':\'application/x-www-form-urlencoded\'},"\n            "body:\'op=\'+op+\'&line=\'+encodeURIComponent(l)}).then(fl)}"\n            "function fadd(){var t=document.getElementById(\'ft\').value,u=document.getElementById(\'fu\').value.trim(),"\n            "k=document.getElementById(\'fk\').value.trim();if(!u)return;fpost(\'add\',t+\'|\'+u+\'|\'+(t==\'series\'?k:\'\'))}"\n            "function fdel(l){fpost(\'del\',decodeURIComponent(l))}fl();"\n            "function dgo(){'
w = rep(w, '            "function dgo(){', C_FEEDS_JS)
save('src/ppcore/pp_webui.c', w)

# ---------- app ----------
s = load('src/concepts/psplay.cpp')
impl = r'''    // ================= v8.24: RSS feeds =================
    struct RssItem { std::string title, link; };
    static std::string xml_text(const std::string &s)
    {
        std::string t = s;
        const std::size_t c0 = t.find("<![CDATA[");
        if (c0 != std::string::npos) { const std::size_t c1 = t.find("]]>", c0); t = t.substr(c0 + 9, c1 == std::string::npos ? std::string::npos : c1 - c0 - 9); }
        std::string o;
        for (std::size_t i = 0; i < t.size(); ++i)
        {
            if (t[i] == '&')
            {
                if (t.compare(i, 5, "&amp;") == 0) { o += '&'; i += 4; continue; }
                if (t.compare(i, 4, "&lt;") == 0) { o += '<'; i += 3; continue; }
                if (t.compare(i, 4, "&gt;") == 0) { o += '>'; i += 3; continue; }
                if (t.compare(i, 6, "&quot;") == 0) { o += '"'; i += 5; continue; }
                if (t.compare(i, 6, "&#039;") == 0 || t.compare(i, 6, "&apos;") == 0) { o += '\''; i += 5; continue; }
            }
            o += t[i];
        }
        while (!o.empty() && std::isspace(static_cast<unsigned char>(o.back()))) o.pop_back();
        std::size_t b = 0;
        while (b < o.size() && std::isspace(static_cast<unsigned char>(o[b]))) ++b;
        return o.substr(b);
    }
    static std::vector<RssItem> rss_items(const std::string &xml, bool want_audio)
    {
        std::vector<RssItem> v;
        std::size_t at = 0;
        while ((at = xml.find("<item", at)) != std::string::npos && v.size() < 60)
        {
            const std::size_t end = xml.find("</item>", at);
            if (end == std::string::npos) break;
            const std::string it = xml.substr(at, end - at);
            at = end + 7;
            RssItem r;
            const std::size_t t0 = it.find("<title"), t1 = it.find("</title>");
            if (t0 != std::string::npos && t1 != std::string::npos) { const std::size_t gt = it.find('>', t0); r.title = xml_text(it.substr(gt + 1, t1 - gt - 1)); }
            const std::size_t e = it.find("<enclosure");
            if (e != std::string::npos)
            {
                const std::size_t u = it.find("url=\"", e);
                if (u != std::string::npos) r.link = xml_text(it.substr(u + 5, it.find('"', u + 5) - u - 5));
            }
            if (!want_audio)
            {
                const std::size_t m = it.find("magnet:?");
                if (m != std::string::npos)
                {
                    std::size_t me = m;
                    while (me < it.size() && it[me] != '<' && it[me] != '"' && !std::isspace(static_cast<unsigned char>(it[me]))) ++me;
                    r.link = xml_text(it.substr(m, me - m));
                }
                else if (r.link.empty())
                {
                    const std::size_t l0 = it.find("<link>"), l1 = it.find("</link>");
                    if (l0 != std::string::npos && l1 != std::string::npos) r.link = xml_text(it.substr(l0 + 6, l1 - l0 - 6));
                }
            }
            if (!r.title.empty() && !r.link.empty()) v.push_back(r);
        }
        return v;
    }
    static bool all_words(const std::string &title, const std::string &words)
    {
        const std::string lt = kbd_lower(title);
        std::size_t p = 0;
        const std::string lw = kbd_lower(words);
        while (p < lw.size())
        {
            while (p < lw.size() && lw[p] == ' ') ++p;
            std::size_t q = lw.find(' ', p);
            if (q == std::string::npos) q = lw.size();
            if (q > p && lt.find(lw.substr(p, q - p)) == std::string::npos) return false;
            p = q;
        }
        return true;
    }
    static std::vector<std::vector<std::string>> feeds_read()
    {
        std::vector<std::vector<std::string>> v;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/feeds.txt"), "rb"))
        {
            char ln[1300];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                std::vector<std::string> parts;
                std::string cur;
                for (const char *c = ln; *c; ++c) { if (*c == '|') { parts.push_back(cur); cur.clear(); } else cur += *c; }
                parts.push_back(cur);
                if (parts.size() >= 2) v.push_back(parts);
            }
            std::fclose(f);
        }
        return v;
    }
    double feeds_t_ = -3540.0; // first check about a minute after start
    std::atomic<bool> feeds_busy_{false};
    void feeds_tick()
    {
        if (clock_ - feeds_t_ < 3600.0 || feeds_busy_.exchange(true)) return;
        feeds_t_ = clock_;
        std::thread([this] {
            std::set<std::string> seen;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/feeds_seen.txt"), "rb"))
            {
                char ln[1600];
                while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (ln[0]) seen.insert(ln); }
                std::fclose(f);
            }
            for (const auto &fd : feeds_read())
            {
                if (fd[0] != "series") continue;
                std::string xml;
                if (psplay::http_get(fd[1], xml, 4 << 20) != 200) continue;
                const std::string words = fd.size() > 2 ? fd[2] : "";
                for (const RssItem &it : rss_items(xml, false))
                {
                    if (seen.count(it.link) || (!words.empty() && !all_words(it.title, words))) continue;
                    seen.insert(it.link);
                    if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/feeds_seen.txt"), "ab")) { std::fprintf(f, "%s\n", it.link.c_str()); std::fclose(f); }
                    int sl = -1;
                    if (it.link.rfind("magnet:", 0) == 0)
                        sl = psplay::bt_start_magnet(it.link.c_str(), psplay::dp("/data/ps_play/torrents"));
                    else
                    {
                        std::string body;
                        if (psplay::http_get(it.link, body, 8 << 20) == 200 && !body.empty() && body[0] == 'd')
                        {
                            ::mkdir(psplay::dp("/data/ps_play/torrents"), 0777);
                            const std::string tp = std::string(psplay::dp("/data/ps_play/torrents")) + "/feed_" + safe_name(it.title) + ".torrent";
                            if (FILE *tf = std::fopen(tp.c_str(), "wb")) { std::fwrite(body.data(), 1, body.size(), tf); std::fclose(tf); }
                            sl = psplay::bt_start_torrent_file(tp.c_str(), psplay::dp("/data/ps_play/torrents"));
                        }
                    }
                    PPL_I("feeds", "%s -> slot %d", it.title.c_str(), sl);
                    if (sl >= 0) pp_webui_push_event((std::string("New episode started: ") + it.title).c_str());
                }
            }
            feeds_busy_.store(false);
        }).detach();
    }
'''
s = rep(s, '    // ================= v8.24: clips, recordings, comics, handoff =================', impl + '    // ================= v8.24: clips, recordings, comics, handoff =================')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        feeds_tick();        // v8.24: series feeds, once an hour''')
# podcasts as the third radio mode
s = rep(s, '''        const bool italy = radio_italy_ != 0;
        std::thread([this, italy] {
            std::string body;''', '''        const bool italy = radio_italy_ == 1;
        const bool pods = radio_italy_ == 2; // v8.24: podcasts
        std::thread([this, italy, pods] {
            if (pods)
            {
                std::vector<Station> v;
                for (const auto &fd : feeds_read())
                {
                    if (fd[0] != "podcast") continue;
                    std::string xml;
                    if (psplay::http_get(fd[1], xml, 6 << 20) != 200) continue;
                    std::string show;
                    const std::size_t c0 = xml.find("<title"), c1 = xml.find("</title>");
                    if (c0 != std::string::npos && c1 != std::string::npos) { const std::size_t gt = xml.find('>', c0); show = xml_text(xml.substr(gt + 1, c1 - gt - 1)); }
                    int k = 0;
                    for (const RssItem &it : rss_items(xml, true))
                        if (k++ < 15) v.push_back({it.title, it.link, show});
                }
                std::lock_guard<std::mutex> lk(radio_mx_);
                radio_.swap(v);
                radio_state_.store(2);
                return;
            }
            std::string body;''')
s = rep(s, '''            radio_italy_ = !radio_italy_;''', '''            radio_italy_ = (radio_italy_ + 1) % 3; // v8.24: worldwide -> Italy -> podcasts''')
s = rep(s, '''        ui::text(list, fonts.display, radio_italy_ ? T("Radio  \\xC2\\xB7  Italy", "Radio  \\xC2\\xB7  Italia")
                                                   : T("Radio  \\xC2\\xB7  Worldwide", "Radio  \\xC2\\xB7  Mondo"), 120, 130, 40, kWhite);''',
        '''        ui::text(list, fonts.display, radio_italy_ == 2 ? T("Podcasts", "Podcast")
                                     : radio_italy_ ? T("Radio  \\xC2\\xB7  Italy", "Radio  \\xC2\\xB7  Italia")
                                                    : T("Radio  \\xC2\\xB7  Worldwide", "Radio  \\xC2\\xB7  Mondo"), 120, 130, 40, kWhite);''')
s = rep(s, '''        draw_hint_line(list, fonts.regular, T("X: play  \\xC2\\xB7  Square: worldwide/Italy  \\xC2\\xB7  O: close",
                                              "X: ascolta  \\xC2\\xB7  Quadrato: mondo/Italia  \\xC2\\xB7  O: chiudi"),''',
        '''        draw_hint_line(list, fonts.regular, T("X: play  \\xC2\\xB7  Square: worldwide/Italy/podcasts  \\xC2\\xB7  O: close",
                                              "X: ascolta  \\xC2\\xB7  Quadrato: mondo/Italia/podcast  \\xC2\\xB7  O: chiudi"),''')
save('src/concepts/psplay.cpp', s)
print('patch_v824_b_feeds: ok')
