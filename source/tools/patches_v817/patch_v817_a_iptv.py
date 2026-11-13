# v8.17 (a): IPTV - TV guide, favourites, smooth scrolling, stream proxy
#  - Smooth scrolling: the channel list loaded every logo synchronously on the interface thread
#    (load_cover), so each new logo entering the screen stalled a frame - the "IPTV freezes while
#    scrolling" report. Logos now come from the asynchronous cover cache.
#  - Favourites: Square marks a channel (star), favourites go to the top of the list
#    (/data/ps_play/config/iptv_favs.txt).
#  - TV guide: R2 opens a grid of 8 channels around the selected one, from 30 minutes ago to
#    2.5 hours ahead, with a "now" line. Up/Down move, Cross plays the channel, Circle/R2 close.
#    New EPG query pp_epg_schedule(); results cached for 60 s per channel.
#  - Stream proxy: services.cfg "proxy_url=http://host:port" (settable from the phone page /svc)
#    is passed to FFmpeg as http_proxy for http streams.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# ---- EPG schedule query ----
h = load('src/ppcore/pp_epg.h')
h = rep(h, '''#ifdef __cplusplus
}
#endif
#endif /* PP_EPG_H */''', '''/* v8.17: programmes of a channel overlapping [from, to), sorted by start. Returns the count. */
typedef struct { long start, stop; char title[96]; } pp_epg_slot;
int pp_epg_schedule(const char *tvg_id, const char *channel_name, long from, long to,
                    pp_epg_slot *out, int max);

#ifdef __cplusplus
}
#endif
#endif /* PP_EPG_H */''')
save('src/ppcore/pp_epg.h', h)
c = load('src/ppcore/pp_epg.c')
c += r'''
/* v8.17: programmes of a channel in a time window (TV guide grid) */
int pp_epg_schedule(const char *tvg_id, const char *channel_name, long from, long to,
                    pp_epg_slot *out, int max)
{
    char key_id[PP_EPG_CHANID], key_nm[PP_EPG_CHANID];
    int n = 0;
    norm_key(tvg_id, key_id, sizeof(key_id));
    norm_key(channel_name, key_nm, sizeof(key_nm));
    if ((!key_id[0] && !key_nm[0]) || !out || max <= 0) return 0;
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; g_prog && i < g_count && n < max; i++) {
        const pp_epg_prog *e = &g_prog[i];
        if (!((key_id[0] && strcmp(e->channel, key_id) == 0) || (key_nm[0] && strcmp(e->channel, key_nm) == 0)))
            continue;
        if ((long)e->stop <= from || (long)e->start >= to) continue;
        out[n].start = (long)e->start; out[n].stop = (long)e->stop;
        snprintf(out[n].title, sizeof(out[n].title), "%s", e->title);
        n++;
    }
    pthread_mutex_unlock(&g_mtx);
    for (int i = 1; i < n; i++) { /* insertion sort by start (few items) */
        pp_epg_slot t = out[i]; int j = i - 1;
        while (j >= 0 && out[j].start > t.start) { out[j + 1] = out[j]; j--; }
        out[j + 1] = t;
    }
    return n;
}
'''
save('src/ppcore/pp_epg.c', c)

s = load('src/concepts/psplay.cpp')
# ---- async logos ----
s = rep(s, '''                psplay::crumb(std::string("iptvlogo:") + ch.logo);
                const std::uint32_t ltex = psplay::load_cover(ch.logo);
                if (ltex)
                {
                    list.image(ltex, {kMargin + 10, y + 4, 36, 36}, {0, 0, 1, 1},
                               gfx::Color::rgb(0xffffff), 8.0f);
                    tx = kMargin + 56;
                }''', '''                // v8.17: logos from the asynchronous cache (the synchronous load stalled scrolling)
                auto &lcc = psplay::CoverCache::get();
                std::uint32_t ltex = lcc.texture_if_ready(ch.logo);
                if (!ltex) lcc.texture(ch.logo);
                if (ltex)
                    list.image(ltex, {kMargin + 10, y + 4, 36, 36}, {0, 0, 1, 1},
                               gfx::Color::rgb(0xffffff), 8.0f);
                tx = kMargin + 56;''')
# star on favourites (prefix in the drawn name)
s = rep(s, '''            const auto &ch = channels_[static_cast<std::size_t>(i)];
            const float y = top + static_cast<float>(i) * row_h - off;''', '''            const auto &ch = channels_[static_cast<std::size_t>(i)];
            const float y = top + static_cast<float>(i) * row_h - off;
            if (iptv_is_fav(ch.name) && y > top - 30 && y < 1010) // v8.17: favourite star
                ui::text(list, context_.fonts.semibold, "\\xE2\\x98\\x85", kMargin - 4, y + 32, 20, Color::rgb(0xf5c542));''')

# ---- input: Square favourite, R2 guide ----
s = rep(s, '''                update_list_nav(input, feedback, static_cast<int>(channels_.size()),
                                iptv_sel_, 1, 56.0f);
            }
        }''', '''                if (!iptv_guide_)
                    update_list_nav(input, feedback, static_cast<int>(channels_.size()),
                                    iptv_sel_, 1, 56.0f);
            }
            iptv_favs_apply(); // v8.17: favourites on top once the list has loaded
            if (iptv_guide_) // v8.17: TV guide grid
            {
                const int n = static_cast<int>(channels_.size());
                if (input.nav == Direction::down && iptv_sel_ < n - 1) { ++iptv_sel_; feedback.play(audio::Cue::focus, 0.8f); }
                if (input.nav == Direction::up && iptv_sel_ > 0) { --iptv_sel_; feedback.play(audio::Cue::focus, 0.8f); }
                if (input.is_pressed(Action::back) || input.is_pressed(Action::jump_next))
                {
                    iptv_guide_ = false;
                    page_ate_back_ = true;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                    break;
                }
                if (input.is_pressed(Action::confirm))
                {
                    iptv_guide_ = false; // the Cross below plays the selected channel
                }
                else
                    break;
            }
            else if (input.is_pressed(Action::jump_next) && !channels_.empty())
            {
                iptv_guide_ = true;
                feedback.play(audio::Cue::modal_open, 0.85f);
                break;
            }
            if (input.is_pressed(Action::west) && iptv_sel_ >= 0 && iptv_sel_ < static_cast<int>(channels_.size()))
            {
                const std::string name = channels_[static_cast<std::size_t>(iptv_sel_)].name;
                iptv_fav_toggle(name);
                store_note_ = iptv_is_fav(name) ? std::string(T("Favourite: ", "Preferito: ")) + name
                                                : std::string(T("Removed from favourites: ", "Tolto dai preferiti: ")) + name;
                feedback.play(audio::Cue::toggle, 0.85f);
            }
        }''')

# ---- state, helpers and the guide drawing ----
impl = r'''    // ================= v8.17: IPTV favourites + TV guide =================
    bool iptv_guide_ = false;
    std::set<std::string> iptv_favs_;
    bool iptv_favs_loaded_ = false;
    std::size_t iptv_favs_sorted_n_ = 0;
    bool iptv_is_fav(const std::string &name) const
    {
        if (!iptv_favs_loaded_) const_cast<PsPlay *>(this)->iptv_favs_load();
        return iptv_favs_.count(name) != 0;
    }
    void iptv_favs_load()
    {
        iptv_favs_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_favs.txt"), "rb"))
        {
            char ln[300];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (ln[0]) iptv_favs_.insert(ln); }
            std::fclose(f);
        }
    }
    void iptv_fav_toggle(const std::string &name)
    {
        if (!iptv_favs_loaded_) iptv_favs_load();
        if (!iptv_favs_.erase(name)) iptv_favs_.insert(name);
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_favs.txt"), "wb"))
        {
            for (const auto &n : iptv_favs_) std::fprintf(f, "%s\n", n.c_str());
            std::fclose(f);
        }
        iptv_favs_sorted_n_ = 0; // re-sort, keeping the selection on the same channel
        const std::string keep = iptv_sel_ >= 0 && iptv_sel_ < static_cast<int>(channels_.size())
                                     ? channels_[static_cast<std::size_t>(iptv_sel_)].name : "";
        iptv_favs_apply();
        for (int i = 0; i < static_cast<int>(channels_.size()); ++i)
            if (channels_[static_cast<std::size_t>(i)].name == keep) { iptv_sel_ = i; break; }
    }
    void iptv_favs_apply()
    {
        if (channels_.size() == iptv_favs_sorted_n_ || iptv_loading_.load()) return;
        if (!iptv_favs_loaded_) iptv_favs_load();
        std::stable_partition(channels_.begin(), channels_.end(),
                              [this](const psplay::M3uChannel &c) { return iptv_favs_.count(c.name) != 0; });
        iptv_favs_sorted_n_ = channels_.size();
    }
    mutable std::map<std::string, std::pair<double, std::vector<pp_epg_slot>>> guide_cache_;
    const std::vector<pp_epg_slot> &guide_slots(const psplay::M3uChannel &ch, long from, long to) const
    {
        auto &e = guide_cache_[ch.name];
        if (e.first <= 0 || clock_ - e.first > 60.0)
        {
            e.first = clock_;
            pp_epg_slot tmp[48];
            const int n = pp_epg_schedule(ch.tvg_id.c_str(), ch.name.c_str(), from - 3600, to + 3600, tmp, 48);
            e.second.assign(tmp, tmp + std::max(0, n));
        }
        return e.second;
    }
    void draw_iptv_guide(gfx::DrawList &list) const
    {
        if (!iptv_guide_ || page_ != Page::iptv) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.92f));
        ui::text(list, fonts.display, T("TV guide", "Guida TV"), 90, 110, 40, kWhite);
        const long now = static_cast<long>(std::time(nullptr));
        const long from = now - 30 * 60, to = now + 150 * 60;
        const float gx = 420, gw = 1440, gy = 200, rh = 92;
        const float ppm = gw / 180.0f; // pixels per minute
        // hour marks
        for (long t = (from / 1800 + 1) * 1800; t < to; t += 1800)
        {
            const float x = gx + (t - from) / 60.0f * ppm;
            std::tm lt{}; const std::time_t tt = static_cast<std::time_t>(t); localtime_r(&tt, &lt);
            char hm[8]; std::strftime(hm, sizeof(hm), "%H:%M", &lt);
            ui::text(list, fonts.regular, hm, x + 6, gy - 16, 18, kWhite.with_alpha(0.5f));
            list.rounded_rect({x, gy - 8, 1, 8 * rh + 8}, 0, kWhite.with_alpha(0.08f));
        }
        const int n = static_cast<int>(channels_.size());
        const int first = std::clamp(iptv_sel_ - 3, 0, std::max(0, n - 8));
        for (int r = 0; r < 8 && first + r < n; ++r)
        {
            const int ci = first + r;
            const auto &ch = channels_[static_cast<std::size_t>(ci)];
            const float y = gy + r * rh;
            const bool sel = ci == iptv_sel_;
            list.rounded_rect({60, y + 4, gx - 80, rh - 10}, 12, sel ? page_accent_.with_alpha(0.35f) : kWhite.with_alpha(0.05f));
            const std::string cn = fonts.semibold.font ? fonts.semibold.font->fit(ch.name, 22, gx - 130) : ch.name;
            ui::text(list, sel ? fonts.semibold : fonts.regular, cn.c_str(), 84, y + rh * 0.5f + 8, 22, kWhite);
            const auto &slots = guide_slots(ch, from, to);
            if (slots.empty())
                ui::text(list, fonts.regular, T("No guide for this channel", "Nessuna guida per questo canale"),
                         gx + 12, y + rh * 0.5f + 8, 18, kWhite.with_alpha(0.3f));
            for (const auto &p : slots)
            {
                if (p.stop <= from || p.start >= to) continue;
                const float x0 = gx + std::max(0L, p.start - from) / 60.0f * ppm;
                const float x1 = gx + std::min(to - from, p.stop - from) / 60.0f * ppm;
                const bool on = p.start <= now && now < p.stop;
                const Rect b{x0 + 2, y + 4, std::max(4.0f, x1 - x0 - 4), rh - 10};
                list.rounded_rect(b, 10, on ? gfx::mix(Color::rgb(0x1a2238), page_accent_, sel ? 0.55f : 0.3f)
                                            : Color::rgb(0x151a26, sel ? 1.0f : 0.85f));
                if (b.w > 40)
                {
                    const std::string pt = fonts.regular.font ? fonts.regular.font->fit(p.title, 18, b.w - 20) : p.title;
                    ui::text(list, on ? fonts.semibold : fonts.regular, pt.c_str(), b.x + 10, b.y + 34, 18, kWhite.with_alpha(on ? 1.0f : 0.75f));
                    std::tm lt{}; const std::time_t tt = static_cast<std::time_t>(p.start); localtime_r(&tt, &lt);
                    char hm[8]; std::strftime(hm, sizeof(hm), "%H:%M", &lt);
                    if (b.w > 70) ui::text(list, fonts.regular, hm, b.x + 10, b.y + 62, 15, kWhite.with_alpha(0.45f));
                }
            }
        }
        const float nx = gx + (now - from) / 60.0f * ppm; // now line
        list.rounded_rect({nx - 1, gy - 10, 3, 8 * rh + 10}, 1, Color::rgb(0xff5a5a));
        draw_hint_line(list, fonts.regular, T("Up/Down: channel  \xC2\xB7  X: watch  \xC2\xB7  O: close",
                                              "Su/Giu: canale  \xC2\xB7  X: guarda  \xC2\xB7  O: chiudi"),
                       960, 1040, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.16: games =================', impl + '    // ================= v8.16: games =================')
s = rep(s, '''        draw_tool(frame.overlay);      // v8.15''', '''        draw_tool(frame.overlay);      // v8.15
        draw_iptv_guide(frame.overlay); // v8.17''')
save('src/concepts/psplay.cpp', s)

# ---- stream proxy ----
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''        av_dict_set(&opts, "buffer_size", "8388608", 0);''', '''        av_dict_set(&opts, "buffer_size", "8388608", 0);
        if (url_.rfind("http", 0) == 0) // v8.17: optional proxy for streams (services.cfg proxy_url=)
            if (FILE *pf = std::fopen("/data/ps_play/services.cfg", "rb"))
            {
                char ln[512];
                while (std::fgets(ln, sizeof(ln), pf))
                    if (std::strncmp(ln, "proxy_url=", 10) == 0)
                    {
                        ln[std::strcspn(ln, "\\r\\n")] = 0;
                        if (ln[10]) av_dict_set(&opts, "http_proxy", ln + 10, 0);
                    }
                std::fclose(pf);
            }''')
save('src/psplay/video_engine_ps5.hpp', v)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''            int ok = (strncmp(k, "url_", 4) == 0 || strncmp(k, "user_", 5) == 0 || strncmp(k, "pass_", 5) == 0);''',
        '''            int ok = (strncmp(k, "url_", 4) == 0 || strncmp(k, "user_", 5) == 0 || strncmp(k, "pass_", 5) == 0 ||
                      strcmp(k, "proxy_url") == 0); /* v8.17: stream proxy */''')
w = rep(w, '''            "<h1 style='margin-top:36px'>Debrid services</h1>"''', '''            "<h1 style='margin-top:36px'>Stream proxy</h1><p>Optional: IPTV and Stremio streams go through this "
            "HTTP proxy (for example http://192.168.1.20:8080). Leave empty and save to turn it off.</p>"
            "<input id='px' placeholder='http://host:port' autocapitalize='off'>"
            "<button onclick=\\"put('proxy_url',document.getElementById('px').value.trim()).then(function(){"
            "document.getElementById('pst').textContent='Saved.'})\\">Save proxy</button><div id='pst'></div>"
            "<h1 style='margin-top:36px'>Debrid services</h1>"''')
save('src/ppcore/pp_webui.c', w)
print('patch_v817_a_iptv: ok')
