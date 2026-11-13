# v9.13 (b): Payload Hub store - a small round developer picture at the start of each row, the developer's name
#  under it (user's request). The subtitle keeps only the description; the big top-right picture is gone.
#  Picture: GitHub avatar of the owner of the payload's source (or download URL) when that is on GitHub;
#  otherwise the initial (a same-named GitHub account could be someone else).
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/payload_hub.hpp')
m = re.search(r'struct PmItem\s*\{[^}]*?\n(\s+)std::string dev;[^\n]*\n', h)
assert m, 'PmItem.dev not found'
h = h[:m.end()] + m.group(1) + 'std::string avatar; // v9.13: GitHub picture of the source owner, or empty\n' + h[m.end():]
h = rep(h, '''            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);''', '''            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);
            { // v9.13: the owner's GitHub picture, only when the source (or the file) is on GitHub
                const std::string src = js(it, "source");
                const std::string &u = !src.empty() && !pm_dev_from_url(src).empty() ? src : p.url;
                const std::string own = pm_dev_from_url(u);
                if (!own.empty() && (u.find("github.com/") != std::string::npos || u.find(".github.io") != std::string::npos ||
                                     u.find("githubusercontent.com/") != std::string::npos))
                    p.avatar = "https://github.com/" + own + ".png?size=64";
            }''')
save('src/psplay/payload_hub.hpp', h)

p = load('src/concepts/psplay.cpp')
p = rep(p, '''            ph_list_.style.highlight.kind = ui::HighlightKind::bar;
            hub_enter();''', '''            ph_list_.style.highlight.kind = ui::HighlightKind::bar;
            ph_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                const auto &items = ph_.items(); // v9.13: developer picture + name at the start of a store row
                if (ph_tab_ != 2 || it.header || it.tag < 0 || it.tag >= static_cast<int>(items.size()))
                    return;
                const auto &pi = items[static_cast<std::size_t>(it.tag)];
                if (pi.dev.empty())
                    return;
                const float cx = row.x + 52.0f, cy = row.y + 27.0f, rad = 20.0f;
                c.list.circle(cx, cy, rad, Color::rgb(0x000000, 0.45f));
                const std::uint32_t tex = pi.avatar.empty() ? 0u : psplay::CoverCache::get().texture(pi.avatar);
                if (tex)
                    c.list.image(tex, {cx - rad, cy - rad, rad * 2.0f, rad * 2.0f}, gfx::kFullUv, kWhite, rad);
                else
                {
                    const char ini[2] = {static_cast<char>(std::toupper(static_cast<unsigned char>(pi.dev[0]))), 0};
                    ui::text(c.list, context_.fonts.semibold, ini, cx, cy + 7, 19, kWhite.with_alpha(0.85f), gfx::Align::center);
                }
                c.list.ring(cx, cy, rad - 0.5f, 1.5f, page_accent_.with_alpha(0.6f));
                std::string nm = pi.dev;
                if (nm.size() > 13)
                    nm = nm.substr(0, 12) + "\\xE2\\x80\\xA6";
                ui::text(c.list, context_.fonts.regular, nm.c_str(), cx, row.y + row.h - 6, 13, kWhite.with_alpha(0.7f),
                         gfx::Align::center);
            };
            hub_enter();''')
p, n = re.subn(r'it\.subtitle = \(items\[i\]\.dev\.empty\(\) \? std::string\(\) : std::string\(T\("by ", "di "\)\) \+ items\[i\]\.dev \+ "  \\xC2\\xB7  "\) \+\s*items\[i\]\.desc\.substr\(0, 140\); // v9\.01: the developer first',
               'it.subtitle = items[i].desc.substr(0, 140); // v9.13: the developer is under the picture', p)
assert n == 1, ('subtitle', n)
p = rep(p, '''        ph_list_.set_items(std::move(v));''', '''        ph_list_.style.leading_width = ph_tab_ == 2 ? 104.0f : 0.0f; // v9.13: room for the developer picture
        ph_list_.set_items(std::move(v));''')
p, n = re.subn(r"        if \(ph_tab_ == 2\) // v9\.01: the selected payload's developer and GitHub picture, top right\n.*?\n(        const int ls = ph_\.loader_state\(\);)", r'\1', p, flags=re.S)
assert n == 1, ('top-right block', n)
save('src/concepts/psplay.cpp', p)
print('patch_v913_b_payload_avatars: ok')
