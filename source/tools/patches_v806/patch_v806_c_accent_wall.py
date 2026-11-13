# v8.06 (c): testo leggibile sull'accento scuro + wallpaper picker che non blocca
#  1) Con l'accento "Black" le scritte sulle superfici dell'accento restavano scure su scuro.
#     Nuovo on_accent(): sceglie nero o bianco in base alla luminosita' dell'accento, e lo stile
#     delle icone dei tasti segue la stessa regola. Applicato a tutte le scritte su accento.
#  2) Il wallpaper picker leggeva USB e /data sul thread dell'interfaccia (l'app si bloccava).
#     Ora la scansione avviene in background e intanto il pannello mostra "Caricamento...".
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) helper di contrasto
s = rep(s, '    Color accent_or(Color fallback) const', '''    // v8.06: colore leggibile sopra l'accento (l'accento "Black" rendeva i testi invisibili)
    static bool color_is_dark(Color c)
    {
        return (0.299f * c.r + 0.587f * c.g + 0.114f * c.b) < 0.55f;
    }
    Color on_accent() const
    {
        return color_is_dark(page_accent_) ? Color::rgb(0xf2f4f8) : Color::rgb(0x0b0d16);
    }
    ui::GlyphStyle accent_glyphs() const
    {
        return color_is_dark(page_accent_) ? ui::GlyphStyle::light() : ui::GlyphStyle::dark();
    }
    Color accent_or(Color fallback) const''')
# sostituisci le scritte su accento
n = s.count('Color::rgb(0x0b0d16)')
s = s.replace('Color::rgb(0x0b0d16)', 'on_accent()')
# le pillole bianche fisse (PLAY, Download) restano scure: li' lo sfondo e' bianco
s = s.replace('''            ui::text(list, fonts.display, T("PLAY", "AVVIA"), pb.x + 150, pb.cy() + 14, 40, on_accent());''',
              '''            ui::text(list, fonts.display, T("PLAY", "AVVIA"), pb.x + 150, pb.cy() + 14, 40, Color::rgb(0x0b0d16));''')
s = s.replace('''            const float tri[6] = {px - 14, pcy - 20, px - 14, pcy + 20, px + 20, pcy};
            list.polygon(tri, 3, on_accent());''',
              '''            const float tri[6] = {px - 14, pcy - 20, px - 14, pcy + 20, px + 20, pcy};
            list.polygon(tri, 3, Color::rgb(0x0b0d16));''')
s = s.replace('''            ui::text(list, fonts.semibold, act, b.x + 96, b.cy() + 11, 28, on_accent());''',
              '''            ui::text(list, fonts.semibold, act, b.x + 96, b.cy() + 11, 28, Color::rgb(0x0b0d16));''')
s = s.replace('''            ui::text(list, fonts.semibold, T("Downloaded", "Scaricato"), b.x + 96,
                     b.cy() + 11, 28, on_accent());''',
              '''            ui::text(list, fonts.semibold, T("Downloaded", "Scaricato"), b.x + 96,
                     b.cy() + 11, 28, Color::rgb(0x0b0d16));''')
print('  scritte su accento adattate: %d' % n)

# 2) wallpaper picker in background
s = rep(s, '''    void wallpick_open(app::Feedback &feedback)
    {
        wall_list_.clear();
        std::vector<std::pair<std::string,std::string>> found;
        static const char *kRoots[] = {"/mnt/usb0","/mnt/usb1","/mnt/usb2","/mnt/usb3"};
        for (const char *r : kRoots) scan_media_into(r,{"jpg","jpeg","png","webp"},found,2);
        scan_media_into(psplay::data_root().c_str(),{"jpg","jpeg","png","webp"},found,1);
        for (const auto &it : found) wall_list_.push_back(it.second);
        std::sort(wall_list_.begin(), wall_list_.end());
        wallpick_open_ = true;
        wallpick_sel_ = 0; wallpick_top_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }''', '''    // v8.06: la scansione va in background (prima bloccava l'app leggendo USB e /data)
    std::mutex wallscan_mx_;
    std::vector<std::string> wallscan_result_;
    std::atomic<int> wallscan_state_{0}; // 0 ferma, 1 in corso, 2 pronta
    void wallpick_open(app::Feedback &feedback)
    {
        wall_list_.clear();
        wallpick_open_ = true;
        wallpick_sel_ = 0; wallpick_top_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
        if (wallscan_state_.exchange(1) == 1)
            return; // gia' in corso
        std::thread([this] {
            std::vector<std::pair<std::string,std::string>> found;
            static const char *kRoots[] = {"/mnt/usb0","/mnt/usb1","/mnt/usb2","/mnt/usb3"};
            for (const char *r : kRoots) scan_media_into(r,{"jpg","jpeg","png","webp"},found,2);
            scan_media_into(psplay::data_root().c_str(),{"jpg","jpeg","png","webp"},found,1);
            std::vector<std::string> out;
            for (const auto &it : found) out.push_back(it.second);
            std::sort(out.begin(), out.end());
            {
                std::lock_guard<std::mutex> lk(wallscan_mx_);
                wallscan_result_.swap(out);
            }
            wallscan_state_.store(2);
        }).detach();
    }
    void wallpick_poll()
    {
        if (wallscan_state_.load() != 2)
            return;
        wallscan_state_.store(0);
        std::lock_guard<std::mutex> lk(wallscan_mx_);
        wall_list_.swap(wallscan_result_);
        wallscan_result_.clear();
        wallpick_sel_ = 0;
        wallpick_top_ = 0;
    }''')
s = rep(s, '''    void wallpick_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!wallpick_open_) return;''', '''    void wallpick_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!wallpick_open_) return;
        wallpick_poll(); // v8.06: raccoglie l'esito della scansione''')
# messaggio durante la scansione
s = rep(s, '''        const int n=static_cast<int>(wall_list_.size())+1, cols=4;''',
        '''        if (wall_list_.empty() && wallscan_state_.load() != 0)
        {
            ui::text(list, fonts.display, T("Loading...", "Caricamento..."), 960, 540, 34,
                     kWhite.with_alpha(0.65f), gfx::Align::center);
            return;
        }
        const int n=static_cast<int>(wall_list_.size())+1, cols=4;''')
save('src/concepts/psplay.cpp', s)
print('patch_v806_c_accent_wall: ok')
