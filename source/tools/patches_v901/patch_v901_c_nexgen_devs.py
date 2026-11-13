# v9.01 (c): Payload Hub > Store - who made each payload.
#  The Nexgen catalog (payloads.json) has name, url, filename, description, category, version, checksum - no author.
#  The developer is the catalog's "author" / "developer" / "dev" when present, else the owner in the download URL
#  (github.com/<owner>/..., raw.githubusercontent.com/<owner>/..., <owner>.github.io). Each Store row starts its second
#  line with "by <developer>"; the selected payload's developer and GitHub profile picture (github.com/<owner>.png, via
#  the cover cache, which follows GitHub's redirect) are shown at the top right of the Store tab.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/payload_hub.hpp')
h = rep(h, '''struct PmItem
{
    std::string name, desc, url, file, cat, ver, chk;
};''', '''struct PmItem
{
    std::string name, desc, url, file, cat, ver, chk;
    std::string dev; // v9.01: who made it (catalog field, else the GitHub owner in the URL)
};
// v9.01: the GitHub owner in a download URL ("" when it is not a GitHub address)
inline std::string pm_dev_from_url(const std::string &u)
{
    auto seg = [&](std::size_t from) {
        const std::size_t e = u.find_first_of("/?#", from);
        return u.substr(from, e == std::string::npos ? std::string::npos : e - from);
    };
    for (const char *host : {"://github.com/", "://www.github.com/", "://raw.githubusercontent.com/", "://objects.githubusercontent.com/github-production-release-asset/"})
    {
        const std::size_t p = u.find(host);
        if (p != std::string::npos && std::string(host).find("objects.") == std::string::npos) return seg(p + std::strlen(host));
    }
    const std::size_t s = u.find("://");
    if (s != std::string::npos)
    {
        const std::string host = seg(s + 3);
        const std::size_t g = host.find(".github.io");
        if (g != std::string::npos && g > 0) return host.substr(0, g);
    }
    return "";
}''')
h = rep(h, '''            p.chk = js(it, "checksum");
            out.push_back(std::move(p));''', '''            p.chk = js(it, "checksum");
            for (const char *k : {"author", "developer", "dev"}) // v9.01
                if (p.dev.empty()) p.dev = js(it, k);
            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);
            out.push_back(std::move(p));''')
save('src/psplay/payload_hub.hpp', h)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                it.title = items[i].name;
                it.subtitle = items[i].desc.substr(0, 140);
                it.value = items[i].ver.empty() ? "" : "v" + items[i].ver;''', '''                it.title = items[i].name;
                it.subtitle = (items[i].dev.empty() ? std::string() : std::string(T("by ", "di ")) + items[i].dev + "  \\xC2\\xB7  ") +
                              items[i].desc.substr(0, 140); // v9.01: the developer first
                it.value = items[i].ver.empty() ? "" : "v" + items[i].ver;''')
s = rep(s, '''        draw_switcher(list, kTabs, ph_tab_, 128.0f);
        const int ls = ph_.loader_state();''', '''        draw_switcher(list, kTabs, ph_tab_, 128.0f);
        if (ph_tab_ == 2) // v9.01: the selected payload's developer and GitHub picture, top right
        {
            const int f = ph_list_.focus();
            const auto &rows = ph_list_.items();
            const auto &items = ph_.items();
            if (f >= 0 && f < static_cast<int>(rows.size()) && !rows[static_cast<std::size_t>(f)].header)
            {
                const int idx = rows[static_cast<std::size_t>(f)].tag;
                if (idx >= 0 && idx < static_cast<int>(items.size()) && !items[static_cast<std::size_t>(idx)].dev.empty())
                {
                    const std::string &dev = items[static_cast<std::size_t>(idx)].dev;
                    const float cx = 1872.0f - 30.0f, cy = 196.0f;
                    list.circle(cx, cy, 30.0f, Color::rgb(0x000000, 0.45f));
                    const bool gh = items[static_cast<std::size_t>(idx)].url.find("github") != std::string::npos;
                    std::uint32_t tex = 0;
                    if (gh)
                    {
                        const std::string av = "https://github.com/" + dev + ".png?size=120";
                        auto &cc = psplay::CoverCache::get();
                        tex = cc.texture_if_ready(av);
                        if (!tex) cc.texture(av);
                    }
                    if (tex) list.image(tex, {cx - 28.0f, cy - 28.0f, 56.0f, 56.0f}, gfx::kFullUv, kWhite, 28.0f);
                    else
                    {
                        char ini[2] = {static_cast<char>(std::toupper(static_cast<unsigned char>(dev[0]))), 0};
                        ui::text(list, fonts.semibold, ini, cx, cy + 9, 26, kWhite.with_alpha(0.85f), gfx::Align::center);
                    }
                    list.ring(cx, cy, 29.0f, 1.5f, page_accent_.with_alpha(0.7f));
                    ui::text(list, fonts.regular, T("Developer", "Sviluppatore"), cx - 44.0f, cy - 6, 16, kWhite.with_alpha(0.55f), gfx::Align::right);
                    ui::text(list, fonts.semibold, dev.c_str(), cx - 44.0f, cy + 18, 22, kWhite, gfx::Align::right);
                }
            }
        }
        const int ls = ph_.loader_state();''')
save('src/concepts/psplay.cpp', s)
print('patch_v901_c_nexgen_devs: ok')
