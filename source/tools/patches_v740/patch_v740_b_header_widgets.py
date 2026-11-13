# v7.40: header - widget delle attivita' al posto del bollino; download simultanei regolabili
#  - il bollino col numero in alto a destra diventa una serie di widget (fino a 3 per riga,
#    2 righe, poi "+N"): download/torrent/copie con barra di avanzamento e percentuale,
#    musica/video in riproduzione con icona play/pausa, titolo e avanzamento (mini player).
#    Stesse voci del pannello notifiche (notif_entries)
#  - Impostazioni > STREAMING: "Download simultanei" 1-6 (predefinito 6), applicato al motore
#  - pagina dei sistemi emulatori: suggerimento "Quadrato: Shop homebrew"
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            if (active > 0)
            {
                char badge[16];
                std::snprintf(badge, sizeof(badge), "%d", active);
                const Rect b{1760, 22, 34, 34};
                list.glow(b, 17, 12, Color::rgb(0xf5b041, 0.5f));
                list.circle(b.cx(), b.cy(), 17, Color::rgb(0xf5b041));
                ui::text(list, fonts.semibold, badge, b.cx(), b.cy() + 7, 20,
                         Color::rgb(0x0b0d16), gfx::Align::center);
            }''', '''            (void)active;
            draw_activity_widgets(list); // v7.40: widget al posto del bollino''')
s = rep(s, '''    // Disegna l'icona della tile in vettoriale (stile bicolore blu/verde della UI''', '''    // v7.40: widget delle attivita' nell'header (download con barra, mini player, piu' righe)
    void draw_activity_widgets(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const auto v = notif_entries();
        if (v.empty())
            return;
        constexpr float kW = 330.0f, kH = 34.0f, kGapX = 10.0f, kGapY = 6.0f, kRight = 1860.0f;
        const int n = static_cast<int>(v.size()), shown = std::min(n, n > 6 ? 5 : 6);
        for (int i = 0; i < shown; ++i)
        {
            const auto &e = v[static_cast<std::size_t>(i)];
            const int row = i / 3, col = i % 3;
            const Rect r{kRight - (col + 1) * kW - col * kGapX, 16 + row * (kH + kGapY), kW, kH};
            list.rounded_rect(r, 10, Color::rgb(0x0b0e17, 0.86f));
            list.bordered_rect(r, 10, Color::rgb(0x000000, 0.0f), 1.0f, e.col.with_alpha(0.45f));
            float tx = r.x + 12;
            if (e.kind == 1) // mini player
            {
                const bool pl = bgm_on_ ? !video_.paused() : playing_;
                if (pl)
                {
                    list.rounded_rect({tx, r.cy() - 7, 4, 14}, 1, kWhite);
                    list.rounded_rect({tx + 7, r.cy() - 7, 4, 14}, 1, kWhite);
                }
                else
                    tri_dir(list, tx + 6, r.cy(), 11, 14, 1, kWhite);
                tx += 22;
            }
            char pct[16] = "";
            if (e.progress >= 0.0f && e.kind != 1)
                std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(e.progress * 100.0f + 0.5f));
            const float pw = pct[0] ? fonts.semibold.measure(pct, 15) + 10 : 0.0f;
            const std::string title = fonts.regular.font ? fonts.regular.font->fit(e.title, 15, r.x + r.w - 12 - pw - tx) : e.title;
            ui::text(list, fonts.regular, title.c_str(), tx, r.y + 20, 15, kWhite.with_alpha(0.92f));
            if (pct[0])
                ui::text(list, fonts.semibold, pct, r.x + r.w - 10, r.y + 20, 15, e.col, gfx::Align::right);
            if (e.progress >= 0.0f) // barra sottile in basso
            {
                const Rect bar{r.x + 10, r.y + r.h - 7, r.w - 20, 3};
                list.rounded_rect(bar, 1.5f, kWhite.with_alpha(0.12f));
                list.rounded_rect({bar.x, bar.y, bar.w * std::clamp(e.progress, 0.0f, 1.0f), bar.h}, 1.5f, e.col);
            }
        }
        if (n > shown) // altre attivita'
        {
            const int i = shown, row = i / 3, col = i % 3;
            const Rect r{kRight - (col + 1) * kW - col * kGapX, 16 + row * (kH + kGapY), kW, kH};
            list.rounded_rect(r, 10, Color::rgb(0x0b0e17, 0.86f));
            char more[48];
            std::snprintf(more, sizeof(more), T("+%d more \\xC2\\xB7 touchpad", "+%d altre \\xC2\\xB7 touchpad"), n - shown);
            ui::text(list, fonts.semibold, more, r.cx(), r.y + 22, 15, kWhite.with_alpha(0.75f), gfx::Align::center);
        }
    }

    // Disegna l'icona della tile in vettoriale (stile bicolore blu/verde della UI''')

# impostazione: download simultanei (riga 45, sezione STREAMING)
s = rep(s, '''            {T("Fallback audio language", "Lingua audio di riserva"), &audio_lang2_, 0, kAudioLangN - 1, nullptr},
        };''', '''            {T("Fallback audio language", "Lingua audio di riserva"), &audio_lang2_, 0, kAudioLangN - 1, nullptr},
            {T("Simultaneous downloads", "Download simultanei"), &dl_parallel_, 1, 6, nullptr}, // v7.40
        };''')
s = rep(s, '''        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 44};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];''', '''        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 45};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];''')
s = rep(s, '''            if (settings_sel_ == 43 || settings_sel_ == 44) // v7.39: lingue audio
                audio_lang_apply(true);''', '''            if (settings_sel_ == 43 || settings_sel_ == 44) // v7.39: lingue audio
                audio_lang_apply(true);
            if (settings_sel_ == 45) // v7.40: download simultanei
                dl_parallel_apply(true);''')
s = rep(s, '''        Row rows[45];''', '''        Row rows[46];''')
s = rep(s, '''        rows[43] = {T("Preferred audio language", "Lingua audio preferita"), ""}; // v7.39''', '''        rows[45] = {T("Simultaneous downloads", "Download simultanei"), ""}; // v7.40
        std::snprintf(rows[45].value, 32, "%d", dl_parallel_);
        rows[43] = {T("Preferred audio language", "Lingua audio preferita"), ""}; // v7.39''')
s = rep(s, '''        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 44};
        float tx = kMargin - 10;''', '''        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 45};
        float tx = kMargin - 10;''')
s = rep(s, '''    int audio_lang1_ = 0, audio_lang2_ = 0;''', '''    int audio_lang1_ = 0, audio_lang2_ = 0;
    int dl_parallel_ = 6; // v7.40
    void dl_parallel_apply(bool save)
    {
        dl_parallel_ = std::clamp(dl_parallel_, 1, 6);
        pp_dl_set_max_active(dl_parallel_);
        if (save)
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/dl_parallel.txt"), "wb"))
            {
                std::fprintf(f, "%d\\n", dl_parallel_);
                std::fclose(f);
            }
    }''')
s = rep(s, '''        audio_lang_apply(false);''', '''        audio_lang_apply(false);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/dl_parallel.txt"), "rb")) // v7.40
        {
            int a = 6;
            if (std::fscanf(f, "%d", &a) == 1)
                dl_parallel_ = a;
            std::fclose(f);
        }
        dl_parallel_apply(false);''')
# suggerimento Shop nella pagina dei sistemi
s = rep(s, '''        add(B::circle, "Indietro");
        if (page_ == Page::gallery || page_ == Page::music || page_ == Page::stremio)''', '''        add(B::circle, "Indietro");
        if (page_ == Page::emulators && emu_level_ == 0 && !hh_open_) // v7.40
            add(B::square, T("Homebrew Shop", "Shop homebrew"));
        if (page_ == Page::gallery || page_ == Page::music || page_ == Page::stremio)''')
if 'void pp_dl_set_max_active(int' not in s.split('class PsPlay')[0]:
    s = rep(s, '''extern "C" int sceUserServiceGetInitialUser(int *user); // v7.34''', '''extern "C" int sceUserServiceGetInitialUser(int *user); // v7.34
extern "C" void pp_dl_set_max_active(int n);           // v7.40''')
save('src/concepts/psplay.cpp', s)
print('patch_v740_b_header_widgets: ok')
