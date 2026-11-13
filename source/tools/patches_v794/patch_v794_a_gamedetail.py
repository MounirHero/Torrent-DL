# v7.94 (a): pagina gioco - tasto play e pic1 come sfondo immersivo
#  - sfondo a piena immersione: il pic1 locale del gioco (/user/appmeta/<id>/pic1.png), con
#    ripiego su pic0 e sulla hero della tabella pubblica; caricato dalla cache HD, sfumato
#  - tasto PLAY a pillola bianca nello spazio a destra delle informazioni: avvia il gioco
#    (Quadrato continua a funzionare; ora c'e' anche il pulsante visibile)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# sfondo: pic1 locale a piena immersione invece della sola hero piccola
s = rep(s, '''        // v7.42: immagine panoramica del gioco come sfondo sfumato
        if (const GameArt *a = game_art(detail_tid_))
            if (!a->hero.empty())
                // v7.53: solo se gia' scaricata: il download lo fanno i thread della cache
                if (const std::uint32_t hero = psplay::CoverCache::get().texture_if_ready(a->hero))
                {
                    list.image(hero, {0, 0, gfx::kVirtualWidth, 720}, gfx::kFullUv, kWhite.with_alpha(0.42f), 0.0f);
                    list.gradient_rect({0, 360, gfx::kVirtualWidth, 360}, 0, Color::rgb(0x05070f, 0.0f), Color::rgb(0x05070f, 1.0f));
                }''', '''        // v7.94: pic1 del gioco come sfondo a piena immersione (hero_art: pic1/pic0 locale o tabella)
        {
            const std::string &bg = hero_art(detail_tid_);
            auto &cc = psplay::CoverCache::get();
            std::uint32_t t = cc.texture_hd_if_ready(bg);
            if (!t) { t = cc.texture_if_ready(bg); if (!bg.empty()) cc.request_hd(bg); }
            if (t)
            {
                list.image(t, {0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, gfx::kFullUv, kWhite.with_alpha(0.5f), 0.0f);
                const Color dark = Color::rgb(0x05070f);
                list.gradient_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, dark.with_alpha(0.55f), dark.with_alpha(0.9f));
                list.gradient_rect_h({0, 0, 1100, gfx::kVirtualHeight}, 0, dark.with_alpha(0.85f), dark.with_alpha(0.0f));
            }
        }''')
# tasto PLAY a destra delle informazioni
s = rep(s, '''        if (detail_update_)
            ui::text(list, fonts.regular, T("Update available in the nexgen catalog", "Aggiornamento disponibile nel catalogo nexgen"),
                     x, y + 8, 21, Color::rgb(0xf5b041));''', '''        if (detail_update_)
            ui::text(list, fonts.regular, T("Update available in the nexgen catalog", "Aggiornamento disponibile nel catalogo nexgen"),
                     x, y + 8, 21, Color::rgb(0xf5b041));
        // v7.94: tasto PLAY a pillola bianca nello spazio a destra delle informazioni
        if (gd_view_ < 0)
        {
            const Rect pb{1430, 360, 400, 92};
            list.shadow({pb.x, pb.y + 10, pb.w, pb.h}, 46, 28, Color::rgb(0x000000, 0.5f));
            list.rounded_rect(pb, 46, Color::rgb(0xf5f6f8));
            // triangolo play
            const float px = pb.x + 54, pcy = pb.cy();
            const float tri[6] = {px - 14, pcy - 20, px - 14, pcy + 20, px + 20, pcy};
            list.polygon(tri, 3, Color::rgb(0x0b0d16));
            ui::text(list, fonts.display, T("PLAY", "AVVIA"), pb.x + 150, pb.cy() + 14, 40, Color::rgb(0x0b0d16));
            ui::text(list, fonts.regular, T("Square", "Quadrato"), pb.cx(), pb.y + pb.h + 28, 19,
                     kWhite.with_alpha(0.6f), gfx::Align::center);
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v794_a_gamedetail: ok')
