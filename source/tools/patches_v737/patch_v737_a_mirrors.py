# v7.37: Shop - tutti i mirror visibili (fino a 12)
# Il catalogo leggeva tutti i mirror e Sx/Dx li scorreva tutti, ma la pagina ne disegnava solo
# 3 (una riga da 400 px): dal quarto in poi erano selezionabili ma invisibili.
#  - griglia da 4 pulsanti per riga, fino a 3 righe (12 mirror), nome adattato alla larghezza
#  - la griglia cresce verso l'alto e la descrizione usa meno righe (6 / 4 / 3): l'area del
#    download resta dov'e', niente sovrapposizioni con la barra dei comandi
#  - Su/Giu' = riga di mirror precedente/successiva (con piu' di 4 mirror)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (!item.desc.empty())
            ui::paragraph(list, fonts.regular, item.desc.c_str(), x, 500, 22, 1220, 32,
                          kWhite.with_alpha(0.8f), 6);''', '''        // v7.37: mirror in griglia da 4 per riga (fino a 12): la griglia cresce verso l'alto
        const int mir_n = std::min(static_cast<int>(item.mirrors.size()), 12);
        const int mir_rows = std::max(1, (mir_n + 3) / 4);
        const float mir_shift = (mir_rows - 1) * 48.0f;
        if (!item.desc.empty())
            ui::paragraph(list, fonts.regular, item.desc.c_str(), x, 500, 22, 1220, 32,
                          kWhite.with_alpha(0.8f), mir_rows == 1 ? 6 : mir_rows == 2 ? 4 : 3);''')
s = rep(s, '''            ui::text(list, fonts.semibold, T("MIRRORS (Left/Right)", "MIRROR (Sx/Dx)"), x, 716, 16,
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
            }''', '''            char mh[64];
            std::snprintf(mh, sizeof(mh), "%s  \\xC2\\xB7  %d",
                          mir_n > 4 ? T("MIRRORS (D-pad)", "MIRROR (frecce)") : T("MIRRORS (Left/Right)", "MIRROR (Sx/Dx)"),
                          static_cast<int>(item.mirrors.size()));
            ui::text(list, fonts.semibold, mh, x, 716 - mir_shift, 16, page_accent_, gfx::Align::left, 2.5f);
            for (int mi = 0; mi < mir_n; ++mi)
            {
                const bool msel = mi == shop_mirror_;
                const Rect chip{x + (mi % 4) * 308.0f, 732 - mir_shift + (mi / 4) * 48.0f, 296, 40};
                list.rounded_rect(chip, 20, msel ? page_accent_.with_alpha(0.25f) : kWhite.with_alpha(0.07f));
                if (msel)
                    list.bordered_rect(chip, 20, Color::rgb(0x000000, 0.0f), 2, page_accent_);
                const ui::FontRef &mf = msel ? fonts.semibold : fonts.regular;
                const std::string &mname = item.mirrors[static_cast<std::size_t>(mi)].first;
                const std::string label = mf.font ? mf.font->fit(mname, 18, chip.w - 36) : mname;
                ui::text(list, mf, label.c_str(), chip.x + 18, chip.cy() + 6, 18, msel ? kWhite : kWhite.with_alpha(0.65f));
            }''')
s = rep(s, '''                const int nm = static_cast<int>(item.mirrors.size());
                if (nm > 1 &&
                    (input.nav == Direction::left || input.nav == Direction::right))
                {
                    shop_mirror_ = (shop_mirror_ + (input.nav == Direction::right ? 1 : nm - 1)) %
                                   nm;
                    feedback.play(audio::Cue::focus, 0.9f);
                }''', '''                const int nm = std::min(static_cast<int>(item.mirrors.size()), 12); // v7.37: fino a 12
                if (nm > 1 &&
                    (input.nav == Direction::left || input.nav == Direction::right))
                {
                    shop_mirror_ = (shop_mirror_ + (input.nav == Direction::right ? 1 : nm - 1)) %
                                   nm;
                    feedback.play(audio::Cue::focus, 0.9f);
                }
                if (nm > 4 && (input.nav == Direction::up || input.nav == Direction::down)) // v7.37: riga
                {
                    const int nmv = std::clamp(shop_mirror_ + (input.nav == Direction::down ? 4 : -4), 0, nm - 1);
                    if (nmv != shop_mirror_)
                    {
                        shop_mirror_ = nmv;
                        feedback.play(audio::Cue::focus, 0.9f);
                    }
                }
                shop_mirror_ = std::clamp(shop_mirror_, 0, std::max(0, nm - 1));''')
save('src/concepts/psplay.cpp', s)
print('patch_v737_a_mirrors: ok')
