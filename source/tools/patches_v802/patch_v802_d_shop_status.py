# v8.02 (d): la scheda della Shop mostra lo stato reale del download
# Prima guardava solo la lista interna del downloader; i download degli host (e quelli del
# servizio in background) stanno nella coda del motore (pp_dl_list), quindi la scheda tornava a
# "X Download" mentre le notifiche mostravano il download in corso o l'errore (es. 401).
# Ora la scheda legge anche la coda del motore (cache aggiornata 2 volte al secondo) e mostra:
#   - barra con percentuale e velocita' mentre scarica / risolve
#   - "In attesa della verifica nel browser" durante la cattura captcha
#   - pillola rossa con l'errore reale (es. HTTP 401) se e' fallito; X riprova
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# cache della coda del motore
s = rep(s, '    struct StoreItem\n    {',
        '''    // v8.02: cache della coda del motore per la scheda Shop (2 volte al secondo)
    mutable std::vector<pp_dl_info> shop_dlq_;
    mutable double shop_dlq_t_ = -1.0;
    const pp_dl_info *shop_dl_find(const std::string &name) const
    {
        if (clock_ - shop_dlq_t_ >= 0.5 || shop_dlq_t_ < 0)
        {
            shop_dlq_t_ = clock_;
            static pp_dl_info tmp[PP_DL_MAX_ITEMS];
            const int n = pp_dl_list(tmp, PP_DL_MAX_ITEMS);
            shop_dlq_.assign(tmp, tmp + std::max(0, n));
        }
        const pp_dl_info *best = nullptr;
        for (const auto &d : shop_dlq_)
            if (name == d.label || (std::strlen(d.label) > 0 && name.find(d.label) == 0))
                if (!best || d.id > best->id) best = &d; // il piu' recente
        return best;
    }
    struct StoreItem
    {''')
# rilevamento: dopo il loop sul downloader, guarda la coda del motore
s = rep(s, '''                dl_tot_b = di.total_bytes;
                if (dl_tot_b > 0)
                    dl_frac = static_cast<float>(dl_done_b) / static_cast<float>(dl_tot_b);
                break;
            }
        }
        const Rect b{x, 812, 420, 64}; // v7.25: area azione sotto i mirror''',
        '''                dl_tot_b = di.total_bytes;
                if (dl_tot_b > 0)
                    dl_frac = static_cast<float>(dl_done_b) / static_cast<float>(dl_tot_b);
                break;
            }
        }
        // v8.02: coda del motore (host, servizio in background, cattura)
        std::string dl_err;
        bool dl_wait_check = dlcap_on_ && dlcap_label_ == item.name;
        if (!dl_active && !dl_done)
            if (const pp_dl_info *q = shop_dl_find(item.name))
            {
                if (q->state == PP_DL_QUEUED || q->state == 1 || q->state == PP_DL_PAUSED)
                {
                    dl_active = true;
                    dl_done_b = q->have > 0 ? static_cast<std::uint64_t>(q->have) : 0;
                    dl_tot_b = q->total > 0 ? static_cast<std::uint64_t>(q->total) : 0;
                    dl_frac = dl_tot_b ? static_cast<float>(dl_done_b) / static_cast<float>(dl_tot_b) : 0.0f;
                }
                else if (q->state == PP_DL_DONE)
                    dl_done = true;
                else if (q->state == PP_DL_ERROR)
                    dl_err = q->err[0] ? q->err : T("download failed", "download fallito");
            }
        const Rect b{x, 812, 420, 64}; // v7.25: area azione sotto i mirror
        if (!dl_active && !dl_done && dl_wait_check)
        {
            list.rounded_rect({x, 812, 700, 64}, 32, Color::rgb(0xf39c12, 0.18f));
            list.bordered_rect({x, 812, 700, 64}, 32, Color::rgb(0x000000, 0.0f), 2, Color::rgb(0xf39c12, 0.6f));
            ui::text(list, fonts.semibold, T("Complete the check in the browser...", "Completa la verifica nel browser..."),
                     x + 32, 812 + 41, 24, Color::rgb(0xf5b041));
        }
        else if (!dl_active && !dl_done && !dl_err.empty())
        {
            list.rounded_rect({x, 812, 700, 64}, 32, Color::rgb(0xe74c3c, 0.2f));
            list.bordered_rect({x, 812, 700, 64}, 32, Color::rgb(0x000000, 0.0f), 2, Color::rgb(0xe74c3c, 0.7f));
            ui::draw_button(list, fonts, ui::GlyphStyle::light(), ui::Button::cross, x + 34, 812 + 32, 26);
            const std::string et = std::string(T("Failed: ", "Fallito: ")) + dl_err + T("  \\xC2\\xB7  retry", "  \\xC2\\xB7  riprova");
            const std::string ef = fonts.semibold.font ? fonts.semibold.font->fit(et, 22, 600) : et;
            ui::text(list, fonts.semibold, ef.c_str(), x + 72, 812 + 40, 22, Color::rgb(0xff8a80));
        }
        else''')
# hint: "Tutti i titoli"/"Indietro" bilingui (ultima stringa italiana nella Shop)
s = rep(s, '''            add(B::circle, shop_filtered_ ? "Tutti i titoli" : "Indietro");''',
        '''            add(B::circle, shop_filtered_ ? T("All titles", "Tutti i titoli") : T("Back", "Indietro"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v802_d_shop_status: ok')
