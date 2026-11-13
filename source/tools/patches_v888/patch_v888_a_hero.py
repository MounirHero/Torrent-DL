# v8.88 (a): more live data in the home hero.
#  - Files: one bar per storage (internal, extended storage, USB 1-4) with "free of total"; through disk_space() /
#    pp_disk_space (statvfs crashes on the PS5, v8.29/v8.32), USB mounts checked with opendir first (stat fails there in the
#    sandbox, v8.75); refreshed every 10 s; the same disk seen twice is shown once.
#  - IPTV: what is on now on up to 3 channels (favourites first, then the channels watched lately) with the programme's
#    progress, its end time and what comes next - from the guide (guide_slots, cached 60 s).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        case Page::iptv:
        case Page::browser:
            hist_thumbs(true);''', '''        case Page::iptv:
        case Page::browser:
            if (tile.page == Page::iptv) hero_iptv_now(h); // v8.88: what is on now
            hist_thumbs(true);''')
s = rep(s, '''        case Page::dlna:
        {
            h.status = T("Cast to this PS5''', '''        case Page::files: // v8.88: storage
            h.status = tile_tagline(tile);
            hero_disks(h);
            h.acts = {{open, kHeroOpen, ""}};
            break;
        case Page::dlna:
        {
            h.status = T("Cast to this PS5''')
impl = r'''    // ================= v8.88: storage and "on now" in the hero =================
    mutable std::vector<HeroBar> hero_disk_cache_;
    mutable double hero_disk_t_ = -100.0;
    static std::string hero_size(unsigned long long b)
    {
        char t[32];
        const double gb = b / 1073741824.0;
        if (gb >= 1000.0) std::snprintf(t, sizeof(t), "%.1f TB", gb / 1024.0);
        else std::snprintf(t, sizeof(t), gb >= 100.0 ? "%.0f GB" : "%.1f GB", gb);
        return t;
    }
    void hero_disks(HeroInfo &h) const
    {
        if (clock_ - hero_disk_t_ > 10.0)
        {
            hero_disk_t_ = clock_;
            hero_disk_cache_.clear();
            static const char *const kPath[] = {"/user", "/mnt/ext0", "/mnt/ext1", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"};
            const char *name[] = {T("Internal storage", "Memoria interna"), T("Extended storage", "Memoria estesa"), T("Extended storage 2", "Memoria estesa 2"),
                                  "USB 1", "USB 2", "USB 3", "USB 4"};
            std::set<std::pair<unsigned long long, unsigned long long>> seen;
            for (int i = 0; i < 7 && hero_disk_cache_.size() < 4; ++i)
            {
                if (i > 0)
                {
                    DIR *d = ::opendir(kPath[i]); // mounted? (stat fails on these in the sandbox)
                    if (!d) continue;
                    ::closedir(d);
                }
                unsigned long long fb = 0, tb = 0;
                if (!disk_space(kPath[i], fb, tb) || tb == 0 || !seen.insert({fb, tb}).second) continue;
                const float used = static_cast<float>(1.0 - static_cast<double>(fb) / static_cast<double>(tb));
                // the long text goes on the left (fitted to 520 px), the right column is short (not fitted)
                hero_disk_cache_.push_back({std::string(name[i]) + "  \xC2\xB7  " + hero_size(fb) + T(" free of ", " liberi su ") + hero_size(tb),
                                            std::to_string(static_cast<int>(used * 100.0f + 0.5f)) + "%", used});
            }
        }
        for (const HeroBar &b : hero_disk_cache_) h.bars.push_back(b);
    }
    void hero_iptv_now(HeroInfo &h) const
    {
        if (channels_.empty()) return;
        if (!iptv_favs_loaded_) const_cast<PsPlay *>(this)->iptv_favs_load();
        std::vector<const psplay::M3uChannel *> pick;
        for (const auto &c : channels_) // favourites first
            if (iptv_favs_.count(c.name) && pick.size() < 3) pick.push_back(&c);
        for (int i = 0; i < static_cast<int>(history_.size()) && pick.size() < 3; ++i) // then the channels watched lately
            for (const auto &c : channels_)
                if (c.url == history_[static_cast<std::size_t>(i)].second && std::find(pick.begin(), pick.end(), &c) == pick.end()) { pick.push_back(&c); break; }
        const long now = static_cast<long>(std::time(nullptr));
        for (const psplay::M3uChannel *c : pick)
        {
            const auto &sl = guide_slots(*c, now, now + 3 * 3600);
            for (std::size_t k = 0; k < sl.size(); ++k)
            {
                if (!(sl[k].start <= now && now < sl[k].stop)) continue;
                char until[16] = "";
                const std::time_t st = static_cast<std::time_t>(sl[k].stop);
                std::tm lt{};
                localtime_r(&st, &lt);
                std::strftime(until, sizeof(until), "%H:%M", &lt);
                std::string txt = c->name + "  \xC2\xB7  " + sl[k].title; // left, fitted to 520 px
                if (k + 1 < sl.size()) txt += std::string("  \xC2\xB7  ") + T("then ", "poi ") + sl[k + 1].title;
                const float frac = static_cast<float>(now - sl[k].start) / static_cast<float>(std::max(1L, sl[k].stop - sl[k].start));
                h.bars.push_back({txt, std::string(T("until ", "fino alle ")) + until, frac});
                break;
            }
        }
    }
'''
s = rep(s, '    HeroInfo hero_build(const Tile &tile) const\n', impl + '    HeroInfo hero_build(const Tile &tile) const\n')
save('src/concepts/psplay.cpp', s)
print('patch_v888_a_hero: ok')
