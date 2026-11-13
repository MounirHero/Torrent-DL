# v9.18 (a): Jailbreak News - choose your news sites (user's request), on the console and from the phone.
#  The page already reads its RSS feeds from /data/ps_play/config/news_feeds.txt (one link per line; empty/missing =
#  Wololo + PSXHax). Console: Square opens "News sites" - the two built-in sites on/off, your own sites (remove), add a
#  site by its RSS link (keyboard), back to the defaults; closing reloads the stories. Web panel: a "News" page that
#  edits the same file with the panel's existing calls (/api/fs/get to read, /upload/fs to write - it overwrites, O_TRUNC).
#  Page QR badge (v9.16 style) opens that page.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''    int nw_sel_ = 0;
    double nw_loaded_t_ = -1e9;''', '''    int nw_sel_ = 0;
    double nw_loaded_t_ = -1e9;
    bool nw_sites_open_ = false, nw_sites_ui_ = false, nw_sites_changed_ = false; // v9.18: News sites panel
    ui::ListView nw_sites_list_;''')
p = rep(p, '''    static std::vector<std::string> nw_feeds()
    {''', '''    // v9.18: the built-in sites; the file holds the active list
    static const std::vector<std::pair<std::string, std::string>> &nw_presets()
    {
        static const std::vector<std::pair<std::string, std::string>> k = {
            {"Wololo", "https://wololo.net/feed/"}, {"PSXHax", "https://www.psxhax.com/forums/-/index.rss"}};
        return k;
    }
    static void nw_feeds_save(const std::vector<std::string> &v)
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/news_feeds.txt"), "wb"))
        {
            for (const std::string &u : v) std::fprintf(f, "%s\\n", u.c_str());
            std::fclose(f);
        }
    }
    void nw_sites_rebuild()
    {
        const std::vector<std::string> cur = nw_feeds();
        auto has = [&cur](const std::string &u) { return std::find(cur.begin(), cur.end(), u) != cur.end(); };
        std::vector<ui::ListItem> v;
        ui::ListItem h; h.title = T("BUILT-IN SITES", "SITI INTEGRATI"); h.header = true; v.push_back(h);
        for (std::size_t i = 0; i < nw_presets().size(); ++i)
        {
            ui::ListItem it;
            it.title = nw_presets()[i].first; it.subtitle = nw_presets()[i].second; it.tag = 100 + static_cast<int>(i);
            it.value = has(nw_presets()[i].second) ? T("On", "Attivo") : T("Off", "Spento");
            v.push_back(it);
        }
        ui::ListItem h2; h2.title = T("YOUR SITES", "I TUOI SITI"); h2.header = true; v.push_back(h2);
        int j = 0;
        for (const std::string &u : cur)
        {
            bool preset = false;
            for (const auto &pr : nw_presets()) preset = preset || pr.second == u;
            if (preset) { ++j; continue; }
            ui::ListItem it;
            std::string host = u.substr(u.find("://") == std::string::npos ? 0 : u.find("://") + 3);
            host = host.substr(0, host.find('/'));
            it.title = host; it.subtitle = u; it.value = T("Remove", "Rimuovi"); it.tag = 200 + j++;
            v.push_back(it);
        }
        ui::ListItem add; add.title = T("Add a site (its RSS feed link)", "Aggiungi un sito (il link del suo feed RSS)"); add.tag = 1; add.chevron = true; v.push_back(add);
        ui::ListItem def; def.title = T("Back to the built-in sites", "Torna ai siti integrati"); def.tag = 2; v.push_back(def);
        rebuild_keep(nw_sites_list_, std::move(v));
    }
    void nw_sites_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!nw_sites_ui_)
        {
            nw_sites_ui_ = true;
            list_setup(nw_sites_list_);
            nw_sites_list_.set_bounds({420, 300, 1080, 560});
            nw_sites_list_.style.row_height = 70.0f;
            nw_sites_list_.style.subtitle_size = 16.0f;
        }
        list_theme(nw_sites_list_);
        nw_sites_list_.update(fm_dt_);
        if (input.is_pressed(Action::back) || input.is_pressed(Action::west))
        {
            nw_sites_open_ = false;
            feedback.play(audio::Cue::back, 0.85f);
            if (nw_sites_changed_) { nw_sites_changed_ = false; nw_state_.store(0); nw_fetch(); } // reload the stories
            return;
        }
        if (nw_sites_list_.handle(input, feedback) != ui::Event::activated)
            return;
        const auto &rows = nw_sites_list_.items();
        const int f = nw_sites_list_.focus();
        if (f < 0 || f >= static_cast<int>(rows.size()) || rows[static_cast<std::size_t>(f)].header)
            return;
        const int tag = rows[static_cast<std::size_t>(f)].tag;
        std::vector<std::string> cur = nw_feeds();
        if (tag >= 100 && tag < 100 + static_cast<int>(nw_presets().size()))
        {
            const std::string &u = nw_presets()[static_cast<std::size_t>(tag - 100)].second;
            const auto it = std::find(cur.begin(), cur.end(), u);
            if (it != cur.end()) cur.erase(it); else cur.push_back(u);
            nw_feeds_save(cur); // an empty file means the built-in sites again
        }
        else if (tag >= 200 && tag - 200 < static_cast<int>(cur.size()))
        {
            cur.erase(cur.begin() + (tag - 200));
            nw_feeds_save(cur);
        }
        else if (tag == 1)
        {
            kbd_open(96, feedback, "https://");
            return;
        }
        else if (tag == 2)
            ::unlink(psplay::dp("/data/ps_play/config/news_feeds.txt"));
        nw_sites_changed_ = true;
        feedback.play(audio::Cue::toggle, 0.85f);
        nw_sites_rebuild();
    }
    static std::vector<std::string> nw_feeds()
    {''')
p = rep(p, '''        if (nw_state_.load() == 0 || (nw_state_.load() == 2 && clock_ - nw_loaded_t_ > 1800.0)) nw_fetch();
        if (input.is_pressed(Action::north)) { nw_state_.store(0); nw_fetch(); feedback.play(audio::Cue::toggle, 0.85f); }''', '''        if (nw_sites_open_) { nw_sites_update(input, feedback); return; } // v9.18
        if (input.is_pressed(Action::west)) // v9.18: Square - the news sites
        {
            nw_sites_open_ = true;
            nw_sites_rebuild();
            feedback.play(audio::Cue::open, 0.9f);
            return;
        }
        if (nw_state_.load() == 0 || (nw_state_.load() == 2 && clock_ - nw_loaded_t_ > 1800.0)) nw_fetch();
        if (input.is_pressed(Action::north)) { nw_state_.store(0); nw_fetch(); feedback.play(audio::Cue::toggle, 0.85f); }''')
p = rep(p, '''T("X: read  \\xC2\\xB7  Triangle: refresh", "X: leggi  \\xC2\\xB7  Triangolo: aggiorna");
        if (st == 1)''', '''T("X: read  \\xC2\\xB7  Triangle: refresh  \\xC2\\xB7  Square: sites", "X: leggi  \\xC2\\xB7  Triangolo: aggiorna  \\xC2\\xB7  Quadrato: siti");
        if (st == 1)''')
# draw: QR badge + the sites panel on top
a = p.index('    void draw_news_page(gfx::DrawList &list) const')
b = p.index('\n    }\n', a)
assert b - a < 12000, b - a
p = p[:b] + '''
        draw_page_qr(list, webpanel_.url() + "/#/news", T("SITES FROM PHONE", "SITI DAL TELEFONO"),
                     T("choose your news sites", "scegli i siti di notizie")); // v9.18
        if (nw_sites_open_) // v9.18: News sites panel
        {
            list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.82f));
            const Rect panel{380, 170, 1160, 740};
            list.rounded_rect(panel, 28, Color::rgb(0x0d1220, 0.98f));
            list.bordered_rect(panel, 28, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.6f));
            ui::text(list, context_.fonts.semibold, T("NEWS SITES", "SITI DI NOTIZIE"), panel.x + 40, panel.y + 70, 26, page_accent_,
                     gfx::Align::left, 2.0f);
            ui::text(list, context_.fonts.regular, T("X: change  \\xC2\\xB7  Circle or Square: close and reload",
                                                     "X: cambia  \\xC2\\xB7  Cerchio o Quadrato: chiudi e ricarica"),
                     panel.x + 40, panel.y + 105, 18, kWhite.with_alpha(0.5f));
            ui::Canvas canvas{list, context_.fonts, 0, clock_};
            nw_sites_list_.draw(canvas);
        }''' + p[b:]
# keyboard: a site link
p = rep(p, '''        if (kbd_target_ == 95) // v9.17: Shop settings - a catalog from a link''', '''        if (kbd_target_ == 96) // v9.18: News sites - an RSS feed link
        {
            std::string u = q;
            while (!u.empty() && u.back() == ' ') u.pop_back();
            while (!u.empty() && u.front() == ' ') u.erase(0, 1);
            if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0)
            {
                std::vector<std::string> cur = nw_feeds();
                if (std::find(cur.begin(), cur.end(), u) == cur.end()) cur.push_back(u);
                nw_feeds_save(cur);
                nw_sites_changed_ = true;
                nw_sites_rebuild();
            }
            else
                nw_note_ = T("A feed link starts with http:// or https://", "Un link di feed inizia con http:// o https://");
            return;
        }
        if (kbd_target_ == 95) // v9.17: Shop settings - a catalog from a link''')
save('src/concepts/psplay.cpp', p)

w = load('webui/app.js')
w = rep(w, "const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'stream', 'cast', 'library', 'shop', 'settings', 'js', 'logs'];",
           "const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'stream', 'cast', 'library', 'shop', 'news', 'settings', 'js', 'logs']; // v9.18: news")
w = rep(w, "P.logs = {", '''// v9.18: Jailbreak News sites - the same file the console reads (one RSS link per line)
P.news = {
  title: 'News sites', icon: 'log',
  FILE: '/data/ps_play/config/news_feeds.txt',
  PRESETS: [['Wololo', 'https://wololo.net/feed/'], ['PSXHax', 'https://www.psxhax.com/forums/-/index.rss']],
  render(v) {
    v.innerHTML = `<div class="card"><p class="muted">The RSS feeds of Jailbreak News on the PS5. Press Triangle there to see the change.</p>
      <div id="nw-list" class="list"><div class="skel"></div></div>
      <div class="row" style="margin-top:12px;gap:8px"><input id="nw-url" placeholder="https://site/feed/" style="flex:1">
      <button class="btn acc" id="nw-add">${icon('plus')}Add</button></div>
      <div class="row" style="margin-top:8px"><button class="btn sm" id="nw-reset">Built-in sites</button></div></div>`;
    this.feeds = [];
    this.load();
    $('#nw-add').onclick = () => { const u = $('#nw-url').value.trim(); if (!/^https?:\\/\\//.test(u)) { toast('A feed link starts with http:// or https://', 'err'); return; }
      if (!this.feeds.includes(u)) this.feeds.push(u); $('#nw-url').value = ''; this.save(); };
    $('#nw-reset').onclick = () => { this.feeds = this.PRESETS.map(p => p[1]); this.save(); };
    v.onclick = e => { const t = e.target.closest('[data-tg]'), r = e.target.closest('[data-rm]');
      if (t) { const u = t.dataset.tg; this.feeds = this.feeds.includes(u) ? this.feeds.filter(x => x !== u) : [...this.feeds, u]; this.save(); }
      else if (r) { this.feeds = this.feeds.filter(x => x !== r.dataset.rm); this.save(); } };
  },
  load() {
    api('/api/fs/get?inline=1&path=' + enc(this.FILE)).then(t => { this.feeds = t.split(/\\r?\\n/).filter(l => /^http/.test(l)); if (!this.feeds.length) this.feeds = this.PRESETS.map(p => p[1]); this.draw(); }) // v9.18: no file = the built-in sites
      .catch(() => { this.feeds = this.PRESETS.map(p => p[1]); this.draw(); });
  },
  draw() {
    const active = this.feeds.length ? this.feeds : this.PRESETS.map(p => p[1]); // empty file = the built-in sites
    const own = active.filter(u => !this.PRESETS.some(p => p[1] === u)).map(u => [u.replace(/^https?:\\/\\//, '').split('/')[0], u, true]);
    $('#nw-list').innerHTML = [...this.PRESETS, ...own].map(([n, u, mine]) => `<div class="item"><div style="flex:1;min-width:0"><b>${esc(n)}</b>
      <div class="muted sm" style="overflow:hidden;text-overflow:ellipsis">${esc(u)}</div></div>${mine
      ? `<button class="btn sm" data-rm="${esc(u)}">${icon('trash')}Remove</button>`
      : `<button class="btn sm ${active.includes(u) ? 'acc' : ''}" data-tg="${esc(u)}">${active.includes(u) ? 'On' : 'Off'}</button>`}</div>`).join('');
  },
  save() {
    if (!this.feeds.length) this.feeds = []; // nothing left = the built-in sites on the console
    fetch('/upload/fs?dir=' + enc('/data/ps_play/config'), {method: 'POST', headers: {'X-Filename': encodeURIComponent('news_feeds.txt'), 'X-Filename-Encoding': 'uri'},
      body: this.feeds.join('\\n') + '\\n'}).then(need_login).then(r => { if (!r.ok) throw new Error(); toast('Saved - press Triangle in Jailbreak News', 'ok'); this.draw(); })
      .catch(() => toast('Could not save', 'err'));
  }
};

P.logs = {''')
save('webui/app.js', w)
print('patch_v918_a_news_sites: ok')
