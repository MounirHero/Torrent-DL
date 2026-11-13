# v7.90 (a): copertine dei media recenti nella hero (Recenti, Musica)
# Sotto il testo della hero, una fascia di mini-copertine dei file recenti: per le immagini
# la foto stessa, per gli altri un riquadro con l'iniziale del nome. Le copertine passano
# dalla cache asincrona (non bloccano il thread UI), nello spirito della v7.82.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# helper che disegna una fascia di mini-copertine dai percorsi dati
s = rep(s, '''    void draw_hero_extra(gfx::DrawList &list, const Tile &tile, const Color &acc) const
    {''', '''    // v7.90: fascia di mini-copertine dei media recenti (non blocca: cache asincrona)
    void hero_recent_covers(gfx::DrawList &list, const std::vector<std::string> &paths,
                            const std::vector<std::string> &names, const Color &acc) const
    {
        const float x = 300.0f, y = 712.0f, cw = 96.0f, ch = 96.0f, gap = 14.0f;
        auto &cc = psplay::CoverCache::get();
        const ui::Fonts &fonts = context_.fonts;
        for (int i = 0; i < 6 && i < static_cast<int>(paths.size()); ++i)
        {
            const Rect r{x + i * (cw + gap), y, cw, ch};
            const std::string &p = paths[static_cast<std::size_t>(i)];
            std::uint32_t t = 0;
            // immagine: usa il file stesso; gli altri restano a riquadro con iniziale
            if (p.rfind("http", 0) != 0 &&
                (p.size() > 4 && (fm_type(p, false) == FType::image)))
            {
                t = cc.texture_if_ready(p);
                if (!t)
                    t = cc.texture(p); // in coda, non blocca
            }
            if (t)
                list.image(t, r, gfx::kFullUv, kWhite, 12.0f);
            else
            {
                list.gradient_rect(r, 12, gfx::mix(Color::rgb(0x11162a), acc, 0.3f), Color::rgb(0x0b0f1a));
                const std::string &nm = i < static_cast<int>(names.size()) ? names[static_cast<std::size_t>(i)] : p;
                char ini[2] = {nm.empty() ? '?' : nm[0], 0};
                ui::text(list, fonts.display, ini, r.cx(), r.cy() + 14, 40, kWhite.with_alpha(0.4f), gfx::Align::center);
            }
        }
    }
    void draw_hero_extra(gfx::DrawList &list, const Tile &tile, const Color &acc) const
    {''')
# Recenti: aggiungi la fascia di copertine
s = rep(s, '''        case Page::recenti: {
            head(T("LAST USED", "ULTIMI UTILIZZATI"));''', '''        case Page::recenti: {
            head(T("LAST USED", "ULTIMI UTILIZZATI"));
            {
                std::vector<std::string> ps, ns;
                for (int i = 0; i < 6 && i < static_cast<int>(history_.size()); ++i)
                { ps.push_back(history_[static_cast<std::size_t>(i)].second); ns.push_back(history_[static_cast<std::size_t>(i)].first); }
                hero_recent_covers(list, ps, ns, acc);
            }''')
# Musica: fascia con le copertine (iniziali) dei brani recenti dalla cronologia audio
s = rep(s, '''        case Page::music: {
            head("QUICK PLAYER");''', '''        case Page::music: {
            head("QUICK PLAYER");
            {
                std::vector<std::string> ps, ns;
                for (const auto &h : history_)
                {
                    const std::string &p = h.second;
                    if (p.find(".mp3") != std::string::npos || p.find(".flac") != std::string::npos ||
                        p.find(".m4a") != std::string::npos || p.find(".ogg") != std::string::npos ||
                        p.find(".wav") != std::string::npos)
                    { ps.push_back(p); ns.push_back(h.first); if (ps.size() >= 6) break; }
                }
                if (!ps.empty())
                    hero_recent_covers(list, ps, ns, acc);
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v790_a_hero_media: ok')
