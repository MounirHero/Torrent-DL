# v8.83 (a): emulator video options (in-game menu, touchpad).
#  - Scale: Integer (pixel perfect, as before) / Fit (largest that fits) / Stretch (whole screen).
#  - Aspect: Original (square pixels) / 4:3 (as on the TVs of the time).
#  - Filter: Sharp (nearest) / Smooth (linear).
#  - Scanlines: Off / Light / CRT - one per native line of the game at any size (the v8.23 CRT filter drew a line every 3
#    screen pixels, which beat against the game's lines unless the scale was 3); CRT adds the soft vignette.
#  The game's region is taken from the 1920x1080 buffer the core glue lays out (integer scale, centred; the whole buffer for
#  cores that draw full screen, e.g. PS1) and drawn again with the chosen geometry and filter. Saved in config/emu_video.txt.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        std::vector<int> v = {0, 1, 2, 5, 6, 7};''', '''        std::vector<int> v = {0, 1, 2, 5, 6, 7, 8, 9, 10}; // v8.83: + scale, aspect, filter''')
s = rep(s, '''            else if (delta && emu_menu_sel_ == 5) // v8.23: save slot''', '''            else if (delta && emu_menu_sel_ >= 7 && emu_menu_sel_ <= 10) // v8.83: video options
                emu_video_step(emu_menu_sel_, delta);
            else if (delta && emu_menu_sel_ == 5) // v8.23: save slot''')
s = rep(s, '''                else if (emu_menu_sel_ == 7) // v8.23: CRT filter
                    emu_crt_ = !emu_crt_;''', '''                else if (emu_menu_sel_ >= 7 && emu_menu_sel_ <= 10) // v8.83: video options (v8.23 CRT toggle)
                    emu_video_step(emu_menu_sel_, 1);''')
s = rep(s, '''            const Rect p{660, 170, 600, 700}; // v8.23: more entries''', '''            const Rect p{660, 120, 600, 820}; // v8.83: 10 entries''')
s = rep(s, '''            const char *items[8] = {T("Resume", "Riprendi"), T("Save state", "Salva stato"),
                                    T("Load state", "Carica stato"),
                                    T("Exit", "Esci"),
                                    T("Switch disc", "Cambia disco"),
                                    T("Slot", "Slot"), T("Fast forward", "Avanti veloce"),
                                    T("CRT filter", "Filtro CRT")};''', '''            const char *items[11] = {T("Resume", "Riprendi"), T("Save state", "Salva stato"),
                                    T("Load state", "Carica stato"),
                                    T("Exit", "Esci"),
                                    T("Switch disc", "Cambia disco"),
                                    T("Slot", "Slot"), T("Fast forward", "Avanti veloce"),
                                    T("Scanlines", "Scanline"), T("Scale", "Scala"), T("Aspect", "Formato"), T("Filter", "Filtro")};''')
s = rep(s, '''                const Rect r{p.x + 30, y, p.w - 60, 64};''', '''                const Rect r{p.x + 30, y, p.w - 60, 58};''')
s = rep(s, '''                if (i == 7) label += emu_crt_ ? ": ON" : ": OFF";''', '''                if (i >= 7 && i <= 10) label += std::string(": ") + emu_video_label(i) + "  \\xE2\\x97\\x80 \\xE2\\x96\\xB6"; // v8.83''')
s = rep(s, '''                ui::text(list, fonts.semibold, label.c_str(), r.x + 22, r.y + 30, 23,
                         kWhite.with_alpha(i == emu_menu_sel_ ? 1.0f : 0.7f));
                y += 76.0f;''', '''                ui::text(list, fonts.semibold, label.c_str(), r.x + 22, r.y + 37, 23,
                         kWhite.with_alpha(i == emu_menu_sel_ ? 1.0f : 0.7f));
                y += 66.0f; // v8.83: 10 entries fit''')
# drawing with the chosen geometry, filter and scanlines
s = rep(s, '''        const Rect dst{0, 0, 1920, 1080}; // v7.39: il buffer e' gia' 1920x1080 impaginato
        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);
        if (emu_crt_) // v8.23: CRT filter - scanlines and a soft vignette
        {
            for (float yy = dst.y; yy < dst.y + dst.h; yy += 3.0f)
                list.rounded_rect({dst.x, yy, dst.w, 1.0f}, 0, Color::rgb(0x000000, 0.32f));
            list.gradient_rect({dst.x, dst.y, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.35f), Color::rgb(0x000000, 0.0f));
            list.gradient_rect({dst.x, dst.y + dst.h * 0.88f, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.35f));
        }''', '''        // v8.83: the game's region in the laid-out buffer, drawn again with the chosen scale, aspect, filter and scanlines
        const int vsc = std::max(1, std::min(1920 / nw, 1080 / nh));
        const bool boxed = nw * vsc <= 1920 && nh * vsc <= 1080 && (nw * vsc < 1920 || nh * vsc < 1080) &&
                           (g_emu_screen[0] & 0x00ffffffu) == 0; // the glue centred it (a full-screen core fills the buffer)
        const float rw = boxed ? static_cast<float>(nw * vsc) : 1920.0f, rh = boxed ? static_cast<float>(nh * vsc) : 1080.0f;
        const Rect src{(1920.0f - rw) / 2.0f / 1920.0f, (1080.0f - rh) / 2.0f / 1080.0f, rw / 1920.0f, rh / 1080.0f};
        const float ar = emu_aspect_ == 1 ? 4.0f / 3.0f : static_cast<float>(nw) / static_cast<float>(nh);
        float dw = rw, dh = rh;
        if (emu_scale_ == 0) dw = emu_aspect_ == 1 ? rh * ar : rw;                 // integer (the glue's scale)
        else if (emu_scale_ == 1) { dh = 1080.0f; dw = dh * ar; if (dw > 1920.0f) { dw = 1920.0f; dh = dw / ar; } } // fit
        else { dw = 1920.0f; dh = 1080.0f; }                                       // stretch
        const Rect dst{(1920.0f - dw) / 2.0f, (1080.0f - dh) / 2.0f, dw, dh};
        glBindTexture(GL_TEXTURE_2D, emu_tex_);
        const GLint flt = emu_filter_ == 1 ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, flt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, flt);
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000));
        list.image(emu_tex_, dst, src, kWhite, 0.0f);
        if (emu_scan_ > 0) // one scanline per native line, at any size
        {
            const float lh = dst.h / static_cast<float>(nh);
            const Color sl = Color::rgb(0x000000, emu_scan_ == 2 ? 0.36f : 0.2f);
            if (lh >= 1.5f)
                for (int ln = 0; ln < nh; ++ln)
                    list.rounded_rect({dst.x, dst.y + ln * lh + lh * 0.55f, dst.w, std::max(1.0f, lh * 0.45f)}, 0, sl);
            if (emu_scan_ == 2) // CRT: soft vignette at the top and bottom
            {
                list.gradient_rect({dst.x, dst.y, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.35f), Color::rgb(0x000000, 0.0f));
                list.gradient_rect({dst.x, dst.y + dst.h * 0.88f, dst.w, dst.h * 0.12f}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.35f));
            }
        }''')
impl = r'''    // ================= v8.83: emulator video options =================
    int emu_scan_ = 0, emu_scale_ = 0, emu_aspect_ = 0, emu_filter_ = 0; // scanlines, scale, aspect, filter
    bool emu_video_loaded_ = false;
    const char *emu_video_label(int item) const
    {
        switch (item)
        {
        case 7: return emu_scan_ == 0 ? T("Off", "No") : emu_scan_ == 1 ? T("Light", "Leggere") : "CRT";
        case 8: return emu_scale_ == 0 ? T("Integer", "Intera") : emu_scale_ == 1 ? T("Fit", "Adatta") : T("Stretch", "Allunga");
        case 9: return emu_aspect_ == 0 ? T("Original", "Originale") : "4:3";
        default: return emu_filter_ == 0 ? T("Sharp", "Netto") : T("Smooth", "Levigato");
        }
    }
    void emu_video_load()
    {
        if (emu_video_loaded_) return;
        emu_video_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/emu_video.txt"), "rb"))
        {
            int a = 0, b = 0, c = 0, d = 0;
            if (std::fscanf(f, "%d %d %d %d", &a, &b, &c, &d) == 4)
            { emu_scan_ = std::clamp(a, 0, 2); emu_scale_ = std::clamp(b, 0, 2); emu_aspect_ = std::clamp(c, 0, 1); emu_filter_ = std::clamp(d, 0, 1); }
            std::fclose(f);
        }
    }
    void emu_video_step(int item, int delta)
    {
        emu_video_load();
        int *v = item == 7 ? &emu_scan_ : item == 8 ? &emu_scale_ : item == 9 ? &emu_aspect_ : &emu_filter_;
        const int n = item == 7 || item == 8 ? 3 : 2;
        *v = ((*v + delta) % n + n) % n;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/emu_video.txt"), "wb"))
        {
            std::fprintf(f, "%d %d %d %d\n", emu_scan_, emu_scale_, emu_aspect_, emu_filter_);
            std::fclose(f);
        }
    }
'''
s = rep(s, '    // ================= v8.81: Homebrew Store - search, genres, favourites, sizes =================', impl + '    // ================= v8.81: Homebrew Store - search, genres, favourites, sizes =================')
# load the saved choice when a game starts
s = rep(s, '''        emu_cur_sys_ = sys;
        emu_cur_name_ = em.name;''', '''        emu_cur_sys_ = sys;
        emu_cur_name_ = em.name;
        emu_video_load(); // v8.83: saved video options''')
save('src/concepts/psplay.cpp', s)
print('patch_v883_a_emu_video: ok')
