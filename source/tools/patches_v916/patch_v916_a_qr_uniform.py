# v9.16 (a): QR codes - uniform, cheaper, and links that work (user's screenshots, 16 Oct).
#  1) Every QR is a cached texture (one image draw) instead of one rect per dark module (hundreds of GL batches per QR
#     per frame - the batches that trigger the driver's periodic stall); the old cache held one URL only.
#  2) draw_page_qr: one badge style and place on every page - top right under the clock (x right 1872, y 72), caption
#     on its left. Chosen from the screenshots: the bottom-right corner is taken by the Music bar, the IPTV status pill
#     and the PKG panel; the top right is free once the DLNA and RetroAchievements lines move left of the badge.
#     Pages: Torrent (overlapped "Add from the phone"), IPTV (overlapped "TV guide: ..."), Files (hidden behind the
#     info panel in folders), DLNA (big QR in the card -> small badge); new on Emulators (ROM upload), PKG installer
#     (send a .pkg link), Catalogues and services, Gallery (screenshots), Music.
#  3) Web panel router: "#fs=<path>" opens Files on that folder and "#dl" opens Downloads - before, both fell back to the
#     dashboard, so the File manager and Download QRs never opened what they promised.
#  4) Fixes seen on the screenshots: DLNA "No devices" drawn over "RECENT MEDIA" (y did not advance); the Shop's
#     background catalog note ("Homebrew evoX: 84 titoli") showing on Emulators / Homebrew Shop.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')

# --- 1) texture QR
old_body = p[p.index('    void draw_qr_small(gfx::DrawList &list, const std::string &url, float x, float y,'):]
old_body = old_body[:old_body.index('    // ---------------- downloads: intake coda dal telefono ----------------')]
p = rep(p, old_body, '''    // v9.16: a QR is a texture made once per URL (black modules, 4-module quiet zone, nearest filter) - one image draw
    std::pair<std::uint32_t, int> qr_texture(const std::string &url) const
    {
        const auto it = qr_tex_.find(url);
        if (it != qr_tex_.end())
            return it->second;
        if (qr_tex_.size() >= 24) // a few URLs per session; start over if something keeps making new ones
        {
            for (auto &kv : qr_tex_)
                if (kv.second.first)
                {
                    GLuint nm = kv.second.first;
                    glDeleteTextures(1, &nm);
                }
            qr_tex_.clear();
        }
        std::pair<std::uint32_t, int> r{0u, 0};
        std::vector<std::uint8_t> mods;
        const int n = psplay::qr_encode(url.c_str(), mods);
        if (n > 0 && mods.size() >= static_cast<std::size_t>(n * n))
        {
            const int t = n + 8;
            std::vector<std::uint8_t> px(static_cast<std::size_t>(t * t * 4), 255);
            for (int my = 0; my < n; ++my)
                for (int mx = 0; mx < n; ++mx)
                    if (mods[static_cast<std::size_t>(my * n + mx)])
                    {
                        std::uint8_t *q = &px[static_cast<std::size_t>(((my + 4) * t + mx + 4) * 4)];
                        q[0] = q[1] = q[2] = 0;
                    }
            GLuint name = 0;
            glGenTextures(1, &name);
            glBindTexture(GL_TEXTURE_2D, name);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t, t, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            r = {name, t};
        }
        qr_tex_[url] = r;
        return r;
    }
    void draw_qr_small(gfx::DrawList &list, const std::string &url, float x, float y,
                       float side) const
    {
        if (url.empty())
            return;
        const auto q = qr_texture(url);
        if (!q.first)
            return;
        // v8.28: at least 5 px per module (tested with OpenCV on blurred, half-size renders); whole-pixel modules
        const float cell = std::max(5.0f, std::floor(side / static_cast<float>(q.second)));
        const float drawn = cell * static_cast<float>(q.second);
        const float ox = std::floor(x + (side - drawn) * 0.5f), oy = std::floor(y + (side - drawn) * 0.5f);
        list.rounded_rect({ox - 6, oy - 6, drawn + 12, drawn + 12}, 10, Color::rgb(0xffffff)); // card
        list.image(q.first, {ox, oy, drawn, drawn}, gfx::kFullUv, kWhite, 0.0f);
    }
    // v9.16: the page QR badge - same place and look on every page: top right under the clock, caption on its left
    static constexpr float kPageQrLeft = 1872.0f - 150.0f - 6.0f; // the left edge of the badge card, for text beside it
    void draw_page_qr(gfx::DrawList &list, const std::string &url, const char *title, const char *sub) const
    {
        if (url.empty())
            return;
        const auto q = qr_texture(url);
        if (!q.first)
            return;
        const float cell = std::max(3.0f, std::floor(150.0f / static_cast<float>(q.second)));
        const float drawn = cell * static_cast<float>(q.second);
        const float ox = std::floor(1872.0f - drawn), oy = 72.0f;
        list.rounded_rect({ox - 6, oy - 6, drawn + 12, drawn + 12}, 10, Color::rgb(0xffffff));
        list.image(q.first, {ox, oy, drawn, drawn}, gfx::kFullUv, kWhite, 0.0f);
        const float tx = ox - 24.0f, cy = oy + drawn * 0.5f;
        ui::text(list, context_.fonts.semibold, title, tx, cy - 2, 16, page_accent_, gfx::Align::right, 1.5f);
        if (sub && *sub)
            ui::text(list, context_.fonts.regular, sub, tx, cy + 22, 15, kWhite.with_alpha(0.5f), gfx::Align::right);
    }

''')
p = rep(p, '''    mutable std::string qr_last_url_;
    mutable std::vector<std::uint8_t> qr_small_modules_;''', '''    mutable std::string qr_last_url_;
    mutable std::vector<std::uint8_t> qr_small_modules_;
    mutable std::map<std::string, std::pair<std::uint32_t, int>> qr_tex_; // v9.16: url -> (texture, side in modules)''')

# --- 2) pages
p = rep(p, '''            draw_qr_small(list, webpanel_.url(), 1824 - 108, 84, 108); // v8.75: smaller and higher, clear of the line below
            ui::text(list, context_.fonts.regular, T("Add from the phone", "Aggiungi dal telefono"), 1824 - 122, 120, 17,
                     kWhite.with_alpha(0.55f), gfx::Align::right);
            ui::text(list, context_.fonts.regular, T("magnets and .torrent files", "magnet e file .torrent"), 1824 - 122, 144, 15,
                     kWhite.with_alpha(0.4f), gfx::Align::right);''', '''            draw_page_qr(list, webpanel_.url() + "/#dl", T("ADD FROM PHONE", "AGGIUNGI DAL TELEFONO"),
                         T("magnets and .torrent files", "magnet e file .torrent")); // v9.16''')
old2 = '''        draw_qr_small(list, webpanel_.url(), 1824 - 150, 110, 150);'''
assert p.count(old2) == 2, p.count(old2)
i1 = p.index(old2); i2 = p.index(old2, i1 + 1)
p = (p[:i1] + '''        draw_page_qr(list, webpanel_.url() + "/#dl", T("ADD FROM PHONE", "AGGIUNGI DAL TELEFONO"), ""); // v9.16''' +
     p[i1 + len(old2):i2] + '''        draw_page_qr(list, webpanel_.url() + "/#/iptv", T("ON YOUR PHONE", "SUL TELEFONO"),
                     T("channels and lists", "canali e liste")); // v9.16''' + p[i2 + len(old2):])
p = rep(p, '''            draw_qr_small(list, u, 1506 - 90, 330, 180);
            ui::text(list, fonts.regular, T("OPEN ON PHONE", "APRI SUL TELEFONO"), 1506, 540, 18, page_accent_,
                     gfx::Align::center, 1.5f);
            ui::text(list, fonts.regular, files_cwd_.empty() ? T("upload / download", "carica / scarica")
                                                             : T("this folder", "questa cartella"),
                     1506, 568, 17, Color::rgb(0x67748C), gfx::Align::center);''', '''            draw_page_qr(list, u, T("OPEN ON PHONE", "APRI SUL TELEFONO"), // v9.16: the page badge (was behind the info panel)
                         files_cwd_.empty() ? T("upload / download", "carica / scarica") : T("this folder", "questa cartella"));''')
p = rep(p, '''            draw_qr_small(list, webpanel_.url(), rc.cx() - 100, rc.y + 300, 200);
            ui::text(list, fonts.regular, "Web Panel :2124", rc.cx(), rc.y + 520, 18,
                     Color::rgb(0x67748C), gfx::Align::center);''', '''            draw_page_qr(list, webpanel_.url() + "/#/cast", T("CAST FROM PHONE", "TRASMETTI DAL TELEFONO"),
                         "Web Panel :2124"); // v9.16: a small badge instead of the big QR in the card''')
p = rep(p, '''                     1824, 222, 20, Color::rgb(0x58d68d), gfx::Align::right);''', '''                     kPageQrLeft - 24.0f, 222, 20, Color::rgb(0x58d68d), gfx::Align::right); // v9.16: left of the QR badge''')
p = rep(p, '''            if (dlna_.empty())
                ui::text(list, fonts.regular, T("No devices: Square to retry", "Nessun dispositivo: Quadrato per riprovare"),
                         sx, y + 24, 21, kWhite.with_alpha(0.45f));''', '''            if (dlna_.empty())
            {
                ui::text(list, fonts.regular, T("No devices: Square to retry", "Nessun dispositivo: Quadrato per riprovare"),
                         sx, y + 24, 21, kWhite.with_alpha(0.45f));
                y += 48.0f; // v9.16: the next section started on the same line
            }''')
p = rep(p, '''                     1824, 214, 20, ra_user_.empty() ? kWhite.with_alpha(0.5f) : Color::rgb(0xf1c40f), gfx::Align::right); // v8.75: above the tabs''', '''                     kPageQrLeft - 24.0f, 214, 20, ra_user_.empty() ? kWhite.with_alpha(0.5f) : Color::rgb(0xf1c40f), gfx::Align::right); // v8.75: above the tabs; v9.16: left of the QR
        if (emu_level_ == 0) // v9.16: upload ROMs from the phone
            draw_page_qr(list, webpanel_.url() + "/#fs=/data/ps_play/roms", T("ROMS FROM PHONE", "ROM DAL TELEFONO"),
                         T("upload to /data/ps_play/roms", "carica in /data/ps_play/roms"));''')
def add_after_header(fn, call):
    global p
    a = p.index('    void %s(gfx::DrawList &list) const' % fn)
    b = p.index('page_header(list', a)
    e = p.index(';\n', b) + 2
    assert e - a < 3000, (fn, e - a)
    p = p[:e] + call + p[e:]
add_after_header('draw_pkg_page', '''        draw_page_qr(list, webpanel_.url() + "/#dl", T("PKG FROM PHONE", "PKG DAL TELEFONO"),
                     T("send a .pkg link, then install", "invia un link .pkg, poi installa")); // v9.16
''')
add_after_header('draw_services', '''        draw_page_qr(list, webpanel_.url() + "/#/stream", T("ON YOUR PHONE", "SUL TELEFONO"),
                     T("streaming from the web panel", "streaming dal pannello web")); // v9.16
''')
add_after_header('draw_gallery', '''        draw_page_qr(list, webpanel_.url() + "/#fs=/user/av_contents/photo", T("PHOTOS ON PHONE", "FOTO SUL TELEFONO"),
                     T("download screenshots", "scarica gli screenshot")); // v9.16
''')
add_after_header('draw_music', '''        draw_page_qr(list, webpanel_.url() + "/#fs=/data/ps_play/music", T("MUSIC FROM PHONE", "MUSICA DAL TELEFONO"),
                     T("upload songs", "carica brani")); // v9.16
''')

# --- 4) the Shop's background catalog note stays in the Shop
p = rep(p, '''                                           : label + ": " + shop_res_note_;
                shop_loading_.clear();''', '''                                           : label + ": " + shop_res_note_;
                if (page_ != Page::shop && page_ != Page::shopitem)
                    store_note_.clear(); // v9.16: was shown on Emulators / Homebrew Shop
                shop_loading_.clear();''')
save('src/concepts/psplay.cpp', p)

# --- 3) web panel router
w = load('webui/app.js')
w = rep(w, '''  const h = location.hash.replace(/^#\\/?/, '') || 'dash';''', '''  let h = location.hash.replace(/^#\\/?/, '') || 'dash';
  if (h.startsWith('fs=')) { FS.path = decodeURIComponent(h.slice(3)); localStorage.setItem('fs.path', FS.path); h = 'files'; } // v9.16: QR deep links
  else if (h === 'dl') h = 'downloads'; // v9.16''')
save('webui/app.js', w)
print('patch_v916_a_qr_uniform: ok')
