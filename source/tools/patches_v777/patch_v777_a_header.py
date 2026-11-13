# v7.77 (a): header della home
#  - testo di Games / Media & tools sulla linea di base giusta (56 invece di 28): ora sta
#    dentro il contorno di selezione (16..74) invece che sopra
#  - notifiche nell'header su 5 colonne (2 in piu' a sinistra), larghe 270 invece di 330 per
#    non toccare le schede; ordine di lettura da sinistra; fino a 10 voci
#  - navigazione: dalla zona delle schede, Destra oltre l'ultima scheda entra nelle notifiche
#    (contorno bianco), Croce apre l'app relativa, Sinistra sulla prima torna alle schede
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            if (active && zone_tabs_)
                list.bordered_rect({x - 16, 16, w + 32, 58}, 6, Color::rgb(0x000000, 0.0f),
                                   1.5f, kWhite.with_alpha(0.95f));
            ui::text(list, active ? fonts.semibold : fonts.regular, t, x, 28, 32,''', '''            if (active && zone_tabs_ && hdr_notif_ < 0)
                list.bordered_rect({x - 16, 16, w + 32, 58}, 6, Color::rgb(0x000000, 0.0f),
                                   1.5f, kWhite.with_alpha(0.95f));
            // v7.77: linea di base al centro del contorno (prima 28: il testo stava sopra)
            ui::text(list, active ? fonts.semibold : fonts.regular, t, x, 56, 32,''')
# griglia delle notifiche: 5 colonne, da sinistra
s = rep(s, '''        constexpr float kW = 330.0f, kH = 34.0f, kGapX = 10.0f, kGapY = 6.0f, kRight = 1860.0f;
        const int n = static_cast<int>(v.size()), shown = std::min(n, n > 6 ? 5 : 6);
        for (int i = 0; i < shown; ++i)
        {
            const auto &e = v[static_cast<std::size_t>(i)];
            const int row = i / 3, col = i % 3;
            const Rect r{kRight - (col + 1) * kW - col * kGapX, 16 + row * (kH + kGapY), kW, kH};
            list.rounded_rect(r, 10, Color::rgb(0x0b0e17, 0.86f));
            list.bordered_rect(r, 10, Color::rgb(0x000000, 0.0f), 1.0f, e.col.with_alpha(0.45f));''', '''        // v7.77: 5 colonne lette da sinistra (prima 3 da destra); fino a 10 voci
        const int n = static_cast<int>(v.size()), shown = hdr_shown(n);
        for (int i = 0; i < shown; ++i)
        {
            const auto &e = v[static_cast<std::size_t>(i)];
            const Rect r = hdr_rect(i);
            list.rounded_rect(r, 10, Color::rgb(0x0b0e17, 0.86f));
            const bool hf = zone_tabs_ && hdr_notif_ == i;
            list.bordered_rect(r, 10, Color::rgb(0x000000, 0.0f), hf ? 2.5f : 1.0f,
                               hf ? kWhite : e.col.with_alpha(0.45f));''')
s = rep(s, '''        if (n > shown) // altre attivita'
        {
            const int i = shown, row = i / 3, col = i % 3;
            const Rect r{kRight - (col + 1) * kW - col * kGapX, 16 + row * (kH + kGapY), kW, kH};''', '''        if (n > shown) // altre attivita'
        {
            const Rect r = hdr_rect(shown);''')
# funzioni di geometria e attivazione
s = rep(s, '''    // v7.40: widget delle attivita' nell'header (download con barra, mini player, piu' righe)
    void draw_activity_widgets(gfx::DrawList &list) const
    {''', '''    // ---- v7.77: notifiche dell'header ----
    int hdr_notif_ = -1; // voce evidenziata (-1: nessuna, il fuoco e' sulle schede)
    static constexpr int kHdrCols = 5;
    static int hdr_shown(int n)
    {
        return std::min(n, n > 2 * kHdrCols ? 2 * kHdrCols - 1 : 2 * kHdrCols);
    }
    static Rect hdr_rect(int i)
    {
        constexpr float kW = 270.0f, kH = 34.0f, kGapX = 10.0f, kGapY = 6.0f, kRight = 1860.0f;
        constexpr float kLeft = kRight - kHdrCols * kW - (kHdrCols - 1) * kGapX;
        const int row = i / kHdrCols, col = i % kHdrCols;
        return {kLeft + col * (kW + kGapX), 16 + row * (kH + kGapY), kW, kH};
    }
    void hdr_activate(int i, app::Feedback &feedback)
    {
        const auto v = notif_entries();
        if (i < 0 || i >= static_cast<int>(v.size()))
            return;
        const NotifEntry &cur = v[static_cast<std::size_t>(i)];
        hdr_notif_ = -1;
        zone_tabs_ = false;
        if (cur.kind == 2) // download: la pagina del gioco nello Shop, se c'e'
            for (std::size_t k = 0; k < shop_items_.size(); ++k)
                if (!cur.key.empty() && (shop_items_[k].name == cur.key || shop_items_[k].name + ".pkg" == cur.key))
                {
                    shop_item_idx_ = static_cast<int>(k);
                    shop_mirror_ = 0;
                    page_ = Page::shopitem;
                    apply_palette(false);
                    feedback.play(audio::Cue::open, 0.9f);
                    return;
                }
        if (cur.target != Page::home)
            open_page(cur.target, feedback);
        else
            feedback.play(audio::Cue::modal_close, 0.8f);
    }

    // v7.40: widget delle attivita' nell'header (download con barra, mini player, piu' righe)
    void draw_activity_widgets(gfx::DrawList &list) const
    {''')
# navigazione
s = rep(s, '''            if (zone_tabs_)
            {
                const int next = tab_ + (input.nav == Direction::right ? 1 : -1);
                if (next >= 0 && next < static_cast<int>(tabs_.size()))''', '''            if (zone_tabs_ && hdr_notif_ >= 0) // v7.77: dentro le notifiche dell'header
            {
                const int shown = hdr_shown(static_cast<int>(notif_entries().size()));
                const int next = hdr_notif_ + (input.nav == Direction::right ? 1 : -1);
                if (next < 0)
                    hdr_notif_ = -1; // torna alle schede
                else if (next < shown)
                    hdr_notif_ = next;
                else
                    refused = !input.nav_repeat;
                feedback.play(audio::Cue::focus, 0.9f);
            }
            else if (zone_tabs_ && input.nav == Direction::right && tab_ == static_cast<int>(tabs_.size()) - 1 &&
                     !notif_entries().empty())
            {
                hdr_notif_ = 0; // v7.77: dall'ultima scheda verso le notifiche
                feedback.play(audio::Cue::focus, 0.9f, 0.0f, 1.2f);
            }
            else if (zone_tabs_)
            {
                const int next = tab_ + (input.nav == Direction::right ? 1 : -1);
                if (next >= 0 && next < static_cast<int>(tabs_.size()))''')
s = rep(s, '''            if (zone_tabs_)
            {
                zone_tabs_ = false;
                feedback.play(audio::Cue::focus, 0.9f, 0.0f, 0.8f);
            }''', '''            if (zone_tabs_)
            {
                zone_tabs_ = false;
                hdr_notif_ = -1; // v7.77
                feedback.play(audio::Cue::focus, 0.9f, 0.0f, 0.8f);
            }''')
s = rep(s, '''        if (input.is_pressed(Action::confirm))
        {
            const Tile &ft = focused_tile();
            if (ft.page == Page::games && !ft.data.empty())
            {''', '''        if (input.is_pressed(Action::confirm) && zone_tabs_ && hdr_notif_ >= 0) // v7.77: apre l'app della notifica
        {
            hdr_activate(hdr_notif_, feedback);
            return;
        }
        if (input.is_pressed(Action::confirm))
        {
            const Tile &ft = focused_tile();
            if (ft.page == Page::games && !ft.data.empty())
            {''')
save('src/concepts/psplay.cpp', s)
print('patch_v777_a_header: ok')
