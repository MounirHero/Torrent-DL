# v7.26: Shop - layout dei dettagli di un gioco senza sovrapposizioni
# Prima (colonna destra, x=560): le righe dei mirror (y 800/832/864) cadevano esattamente sul
# pulsante Scarica e sulla barra di avanzamento (y 800-864); la descrizione (da 520, fino a 5
# righe) arrivava sopra "Sorgente" (690) e "Dimensione" (724).
# Ora, dall'alto: titolo (max 2 righe) -> una riga catalogo / sorgente / dimensione ->
# descrizione (max 6 righe) -> mirror come pulsanti affiancati -> area azione separata
# (pulsante o barra) -> aiuto e messaggi.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
a = s.index('        // info a destra\n        const float x = 560.0f;')
e = s.index('        // mirror: cataloghi omonimi nella stessa sezione', a)
s = s[:a] + r'''        // info a destra (v7.25: colonna senza sovrapposizioni)
        const float x = 560.0f;
        ui::paragraph(list, fonts.display, item.name.c_str(), x, 336, 42, 1220, 52, kWhite, 2);
        {
            std::string meta;
            if (!catalogs_.empty())
                meta = std::string(T("Catalog", "Catalogo")) + ": " +
                       catalogs_[static_cast<std::size_t>(
                                     std::clamp(shop_cat_, 0, static_cast<int>(catalogs_.size()) - 1))]
                           .name;
            std::string host = item.url;
            const std::size_t hp = host.find("://");
            if (hp != std::string::npos)
            {
                host = host.substr(hp + 3);
                host = host.substr(0, host.find('/'));
                meta += std::string(meta.empty() ? "" : "   \xC2\xB7   ") + T("Source: ", "Sorgente: ") + host;
            }
            const std::size_t sp = item.desc.find("Size: ");
            if (sp != std::string::npos)
            {
                const std::size_t nl = item.desc.find('\n', sp);
                meta += std::string(meta.empty() ? "" : "   \xC2\xB7   ") + T("Size: ", "Dimensione: ") +
                        item.desc.substr(sp + 6, (nl == std::string::npos ? item.desc.size() : nl) - sp - 6);
            }
            ui::text(list, fonts.semibold, meta.c_str(), x, 452, 20, page_accent_);
        }
        if (!item.desc.empty())
            ui::paragraph(list, fonts.regular, item.desc.c_str(), x, 500, 22, 1220, 32,
                          kWhite.with_alpha(0.8f), 6);
        // v6.0: mirror del pacchetto (Sx/Dx per scegliere) - v7.25: pulsanti affiancati
        if (!item.mirrors.empty())
        {
            ui::text(list, fonts.semibold, T("MIRRORS (Left/Right)", "MIRROR (Sx/Dx)"), x, 716, 16,
                     page_accent_, gfx::Align::left, 2.5f);
            for (int mi = 0; mi < static_cast<int>(item.mirrors.size()) && mi < 3; ++mi)
            {
                const bool msel = mi == shop_mirror_;
                const Rect chip{x + mi * 400.0f, 732, 384, 44};
                list.rounded_rect(chip, 22, msel ? page_accent_.with_alpha(0.25f) : kWhite.with_alpha(0.07f));
                if (msel)
                    list.bordered_rect(chip, 22, Color::rgb(0x000000, 0.0f), 2, page_accent_);
                ui::text(list, msel ? fonts.semibold : fonts.regular,
                         item.mirrors[static_cast<std::size_t>(mi)].first.substr(0, 30).c_str(), chip.x + 20,
                         chip.cy() + 7, 19, msel ? kWhite : kWhite.with_alpha(0.65f));
            }
        }
''' + s[e:]
s = rep(s, '''        const Rect b{x, 800, 420, 64};
        if (dl_active)
        {
            const Rect bar{x, 800, 700, 34};''', '''        const Rect b{x, 812, 420, 64}; // v7.25: area azione sotto i mirror
        if (dl_active)
        {
            const Rect bar{x, 812, 700, 34};''')
s = rep(s, '''            ui::text(list, fonts.semibold, st, bar.x, bar.y + 60, 22,
                     Color::rgb(0x58d68d));''', '''            ui::text(list, fonts.semibold, st, bar.x, bar.y + 62, 22,
                     Color::rgb(0x58d68d));''')
s = rep(s, '''                 x, 920, 21, kWhite.with_alpha(0.55f));
        if (!store_note_.empty())
            ui::text(list, fonts.regular, store_note_.c_str(), x, 950, 22,
                     Color::rgb(0x58d68d));
    }''', '''                 x, 934, 20, kWhite.with_alpha(0.55f));
        if (!store_note_.empty())
            ui::text(list, fonts.regular, store_note_.c_str(), x, 966, 21,
                     Color::rgb(0x58d68d));
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v726_i_shoplayout: ok')
