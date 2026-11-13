# v8.05 (a): Gallery / visualizzatore foto - niente piu' schermata trasparente
# photo_texture() teneva TUTTE le texture delle foto viste (una foto da telefono ~48 MB di
# memoria video) e non le liberava mai: dopo un po' di foto la memoria finiva e le nuove texture
# non si creavano (schermata trasparente, piu' facile dalla Gallery dove si scorre di fila).
# Inoltre decodificava sul thread UI e, se falliva, riprovava a ogni fotogramma.
# Ora: decodifica in background, rotazione e riduzione a max 3840 px nel worker, una sola
# texture viva (la precedente viene liberata), errori ricordati, "Caricamento..." intanto.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
a = s.find('    std::uint32_t photo_texture() const\n')
b = s.find('    void draw_player(gfx::DrawList &list) const', a)
assert a > 0 and b > a
new_fn = r'''    // v8.05: visualizzatore foto asincrono, una sola texture viva
    mutable std::mutex ph_mx_;
    mutable std::string ph_ready_key_, ph_busy_key_;
    mutable std::vector<std::uint8_t> ph_rgba_;
    mutable int ph_w_ = 0, ph_h_ = 0;
    mutable std::set<std::string> ph_failed_;
    static void photo_prepare(std::vector<std::uint8_t> &rgba, int &w, int &h, int rot)
    {
        // riduzione a media d'area fino a stare in 3840x3840
        const int f = std::max(1, (std::max(w, h) + 3839) / 3840);
        if (f > 1)
        {
            const int nw = w / f, nh = h / f;
            std::vector<std::uint8_t> out(static_cast<std::size_t>(nw) * nh * 4);
            for (int y = 0; y < nh; ++y)
                for (int x = 0; x < nw; ++x)
                {
                    unsigned acc[4] = {0, 0, 0, 0};
                    for (int yy = 0; yy < f; ++yy)
                    {
                        const std::uint8_t *p = &rgba[(static_cast<std::size_t>(y * f + yy) * w + x * f) * 4];
                        for (int xx = 0; xx < f; ++xx, p += 4)
                            for (int c = 0; c < 4; ++c) acc[c] += p[c];
                    }
                    std::uint8_t *d = &out[(static_cast<std::size_t>(y) * nw + x) * 4];
                    for (int c = 0; c < 4; ++c) d[c] = static_cast<std::uint8_t>(acc[c] / (f * f));
                }
            rgba.swap(out); w = nw; h = nh;
        }
        const int q = rot & 3;
        if (q)
        {
            std::vector<std::uint8_t> out(rgba.size());
            const int nw = (q & 1) ? h : w, nh = (q & 1) ? w : h;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    int dx, dy;
                    if (q == 1) { dx = h - 1 - y; dy = x; }
                    else if (q == 2) { dx = w - 1 - x; dy = h - 1 - y; }
                    else { dx = y; dy = w - 1 - x; }
                    std::memcpy(out.data() + (static_cast<std::size_t>(dy) * nw + dx) * 4,
                                rgba.data() + (static_cast<std::size_t>(y) * w + x) * 4, 4);
                }
            rgba.swap(out); w = nw; h = nh;
        }
    }
    bool photo_failed() const
    {
        std::lock_guard<std::mutex> lk(ph_mx_);
        return ph_failed_.count(media_path_ + "#r" + std::to_string(photo_rot_)) != 0;
    }
    std::uint32_t photo_texture() const
    {
        const std::string key = media_path_ + "#r" + std::to_string(photo_rot_);
        auto it = photo_tex_cache_.find(key);
        if (it != photo_tex_cache_.end())
            return it->second;
        if (!has_ext(media_path_.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))
            return 0;
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        {
            std::lock_guard<std::mutex> lk(ph_mx_);
            if (ph_failed_.count(key))
                return 0;
            if (ph_ready_key_ == key)
            {
                rgba.swap(ph_rgba_); w = ph_w_; h = ph_h_;
                ph_ready_key_.clear();
            }
            else if (ph_busy_key_ != key)
            {
                ph_busy_key_ = key;
                const std::string path = media_path_;
                const int rot = photo_rot_;
                psplay::crumb(std::string("photo:") + path);
                std::thread([this, key, path, rot] {
                    std::vector<std::uint8_t> px;
                    int pw = 0, ph = 0;
                    const bool ok = psplay::image_decode(path, px, pw, ph) && pw > 0 && ph > 0;
                    if (ok) photo_prepare(px, pw, ph, rot);
                    std::lock_guard<std::mutex> lk(ph_mx_);
                    if (ph_busy_key_ == key) ph_busy_key_.clear();
                    if (!ok) { ph_failed_.insert(key); return; }
                    ph_rgba_.swap(px); ph_w_ = pw; ph_h_ = ph; ph_ready_key_ = key;
                }).detach();
                return 0;
            }
            else
                return 0;
        }
        // una sola texture viva: libera le foto precedenti
        for (auto &kv : photo_tex_cache_)
            if (kv.second) { GLuint old = kv.second; glDeleteTextures(1, &old); }
        photo_tex_cache_.clear();
        GLuint t = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        photo_tex_cache_[key] = t;
        photo_dims_ = {w, h};
        return t;
    }
    mutable std::pair<int, int> photo_dims_{0, 0};

'''
s = s[:a] + new_fn + s[b:]
# disegno: proporzioni giuste, "Caricamento..." o errore
s = rep(s, '''            const std::uint32_t t = photo_texture();
            if (t)
            {
                const Rect fit{0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight};
                list.image(t, fit, gfx::kFullUv, kWhite, 0.0f);
            }''', '''            const std::uint32_t t = photo_texture();
            if (t)
            {
                // v8.05: adatta mantenendo le proporzioni
                const float iw = static_cast<float>(std::max(1, photo_dims_.first));
                const float ih = static_cast<float>(std::max(1, photo_dims_.second));
                const float sc = std::min(gfx::kVirtualWidth / iw, gfx::kVirtualHeight / ih);
                const float dw = iw * sc, dh = ih * sc;
                list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000));
                list.image(t, {(gfx::kVirtualWidth - dw) * 0.5f, (gfx::kVirtualHeight - dh) * 0.5f, dw, dh},
                           gfx::kFullUv, kWhite, 0.0f);
            }
            else
            {
                list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000));
                ui::text(list, fonts.regular, photo_failed() ? T("Cannot open this image", "Impossibile aprire l'immagine")
                                                              : T("Loading...", "Caricamento..."),
                         960, 540, 28, kWhite.with_alpha(0.6f), gfx::Align::center);
            }''')
# la Gallery apre come il file manager (palette e stato del player)
s = rep(s, '''                        photo_from_gallery_ = true; // v7.84: il back torna all'album
                        page_ = Page::player;''', '''                        photo_from_gallery_ = true; // v7.84: il back torna all'album
                        play_time_ = 0.0f;   // v8.05: come il file manager
                        playing_ = false;
                        apply_palette(false);
                        page_ = Page::player;''')
save('src/concepts/psplay.cpp', s)
print('patch_v805_a_photo: ok')
