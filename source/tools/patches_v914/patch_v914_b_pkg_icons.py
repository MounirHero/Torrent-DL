# v9.14 (b): PKG installer list - each PKG's own icon before its row (user's request), like the Payload store.
#  The icon is already read in the background and cached by pkg_meta (PkgMeta::icon_path); rows keep its path and the
#  list's leading slot draws it. First decode of an icon happens on the UI thread, so at most ONE new icon per frame
#  (a long list fills in over a few frames instead of one stall); generic PKG icon until it is ready.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''    ui::ListView music_list_, pkg_list_;''', '''    ui::ListView music_list_, pkg_list_;
    std::vector<std::string> pkg_icons_;      // v9.14: icon path per PKG row (from pkg_meta), "" = not read yet
    std::set<std::string> pkg_icon_loaded_;   // v9.14: icons already decoded
    int pkg_icon_budget_ = 1;                 // v9.14: new icons decoded this frame''')
p = rep(p, '''        std::vector<ui::ListItem> v;
        const std::string cache = psplay::data_root() + "/cache";
        for (std::size_t i = 0; i < pkgs_.size(); ++i)
        {
            const std::string &p = pkgs_[i].name;
            const psplay::PkgMeta *m = pkg_meta_.get(p, cache);''', '''        std::vector<ui::ListItem> v;
        const std::string cache = psplay::data_root() + "/cache";
        pkg_icons_.assign(pkgs_.size(), std::string()); // v9.14
        for (std::size_t i = 0; i < pkgs_.size(); ++i)
        {
            const std::string &p = pkgs_[i].name;
            const psplay::PkgMeta *m = pkg_meta_.get(p, cache);
            if (m)
                pkg_icons_[i] = m->icon_path; // v9.14''')
p = rep(p, '''            pkg_list_.set_bounds({kMargin, 268, 1180, 740});''', '''            pkg_list_.set_bounds({kMargin, 268, 1180, 740});
            pkg_list_.style.leading_width = 84.0f; // v9.14: the PKG's own icon before each row
            pkg_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                if (it.header || it.tag < 0 || it.tag >= static_cast<int>(pkg_icons_.size()))
                    return;
                const float sz = std::min(56.0f, row.h - 12.0f);
                const gfx::Rect r{row.x + 14.0f, row.y + (row.h - sz) * 0.5f, sz, sz};
                const std::string &ip = pkg_icons_[static_cast<std::size_t>(it.tag)];
                std::uint32_t tex = 0;
                if (!ip.empty() && (pkg_icon_loaded_.count(ip) != 0 || pkg_icon_budget_ > 0))
                {
                    if (pkg_icon_loaded_.insert(ip).second)
                        --pkg_icon_budget_; // one new decode per frame
                    tex = psplay::load_texture(ip);
                }
                if (!tex)
                    tex = psplay::load_texture("/app0/assets/icons/pkgfile.jpg");
                if (tex)
                    c.list.image(tex, r, gfx::kFullUv, kWhite, 10.0f);
                else
                    c.list.rounded_rect(r, 10, kWhite.with_alpha(0.08f));
            };''')
p = rep(p, '''        pkg_list_.update(fm_dt_);''', '''        pkg_list_.update(fm_dt_);
        pkg_icon_budget_ = 1; // v9.14''')
save('src/concepts/psplay.cpp', p)
print('patch_v914_b_pkg_icons: ok')
