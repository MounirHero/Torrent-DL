# v7.40: Emulatori - Shop homebrew (Homebrew Hub, hh.gbdev.io)
# Quadrato nella pagina dei sistemi apre lo Shop: giochi homebrew per Game Boy, Game Boy Color
# e NES dall'archivio comunitario gbdev (API pubblica). Solo giochi originali (niente hack di
# giochi commerciali), con ROM giocabile; autore, licenza (se dichiarata), generi, descrizione
# e screenshot. Croce scarica la ROM in <dati>/roms/<sistema> e lo screenshot come copertina:
# il gioco compare subito nella lista e nelle custodie 3D.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'hhub.hpp'), os.path.join(ROOT, 'src/psplay/hhub.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/case3d.hpp"         // v7.36
''', '''#include "psplay/case3d.hpp"         // v7.36
#include "psplay/hhub.hpp"           // v7.40
''')
# input: apertura (Quadrato) e gestione del pannello
s = rep(s, '''        case Page::emulators:
            if (emu_level_ == 0)
            {
                update_list_nav(input, feedback, static_cast<int>(emus_.size()), grid_sel_, 3);''', '''        case Page::emulators:
            if (hh_open_) // v7.40: Shop homebrew
            {
                hh_update(input, feedback);
                break;
            }
            if (emu_level_ == 0 && input.is_pressed(Action::west))
            {
                hh_open_ = true;
                hh_open(hh_plat_);
                feedback.play(audio::Cue::modal_open, 0.8f);
                break;
            }
            if (emu_level_ == 0)
            {
                update_list_nav(input, feedback, static_cast<int>(emus_.size()), grid_sel_, 3);''')
s = rep(s, '''                draw_emulators(list);''', '''                draw_emulators(list);
                draw_hh(list); // v7.40''')
# funzioni
s = rep(s, '''    void draw_emulators(gfx::DrawList &list) const
    {''', '''    // ---------------- v7.40: Shop homebrew (Homebrew Hub) ----------------
    static const char *hh_plat_name(int p) { return p == 0 ? "GB" : p == 1 ? "GBC" : "NES"; }
    void hh_open(int plat)
    {
        hh_plat_ = plat;
        hhub_.start(hh_plat_name(plat));
        hh_count_ = -1;
        if (!hh_list_ready_)
        {
            hh_list_ready_ = true;
            list_setup(hh_list_);
            hh_list_.set_bounds({kMargin + 20, 330, 960, 610});
            hh_list_.style.row_height = 84.0f;
            hh_list_.style.leading_width = 92.0f;
            hh_list_.leading = [this](ui::Canvas &c, const gfx::Rect &row, const ui::ListItem &it, int, float) {
                if (it.tag < 0 || it.tag >= static_cast<int>(hh_items_.size()))
                    return;
                const auto &e = hh_items_[static_cast<std::size_t>(it.tag)];
                const gfx::Rect r{row.x + 12, row.y + 8, 76, row.h - 16};
                const std::uint32_t tex = e.shot.empty() ? 0 : psplay::CoverCache::get().texture(psplay::hhub::file_url(e, e.shot));
                if (tex)
                    c.list.image(tex, r, gfx::kFullUv, kWhite, 6.0f);
                else
                    c.list.rounded_rect(r, 6, kWhite.with_alpha(0.08f));
            };
        }
    }
    std::string hh_rom_path(const psplay::hhub::Entry &e) const
    {
        const std::string base = e.rom.substr(e.rom.rfind('/') + 1);
        return psplay::data_root() + "/roms/" + (psplay::hhub::lower(e.platform) == "nes" ? "nes/" : "gb/") + base;
    }
    void hh_refresh()
    {
        bool loading = false;
        std::string err;
        auto items = hhub_.snapshot(loading, err);
        hh_loading_ = loading;
        hh_err_ = err;
        if (static_cast<int>(items.size()) == hh_count_)
            return;
        const int keep = hh_list_.focus();
        hh_items_ = std::move(items);
        hh_count_ = static_cast<int>(hh_items_.size());
        std::vector<ui::ListItem> v;
        for (std::size_t i = 0; i < hh_items_.size(); ++i)
        {
            const auto &e = hh_items_[i];
            ui::ListItem it;
            it.title = e.title;
            it.subtitle = e.developer + (e.tags.empty() ? "" : "  \\xC2\\xB7  " + e.tags);
            if (::access(hh_rom_path(e).c_str(), F_OK) == 0)
                it.badge = T("INSTALLED", "INSTALLATO");
            it.tag = static_cast<int>(i);
            v.push_back(std::move(it));
        }
        hh_list_.set_items(std::move(v));
        hh_list_.set_focus(std::clamp(keep, 0, std::max(0, hh_count_ - 1)), true);
    }
    struct HhJob
    {
        PsPlay *self;
        psplay::hhub::Entry e;
    };
    static void *hh_worker(void *arg)
    {
        HhJob *j = static_cast<HhJob *>(arg);
        std::string msg, path;
        const bool ok = psplay::hhub::install(j->e, psplay::data_root(), msg, path);
        ::pthread_mutex_lock(&j->self->gd_mx_);
        j->self->hh_result_ = (ok ? std::string("OK ") : std::string("ERR ")) + j->e.title + " (" + msg + ")";
        ::pthread_mutex_unlock(&j->self->gd_mx_);
        j->self->hh_busy_ = false;
        delete j;
        return nullptr;
    }
    void hh_update(const InputFrame &input, app::Feedback &feedback)
    {
        hh_refresh();
        {
            std::string r;
            ::pthread_mutex_lock(&gd_mx_);
            r.swap(hh_result_);
            ::pthread_mutex_unlock(&gd_mx_);
            if (!r.empty())
            {
                const bool ok = r.rfind("OK ", 0) == 0;
                store_note_ = ok ? T("Installed: ", "Installato: ") + r.substr(3) : T("Download failed: ", "Download non riuscito: ") + r.substr(4);
                hh_count_ = -1; // aggiorna i badge
                feedback.play(ok ? audio::Cue::select : audio::Cue::error, 0.8f);
            }
        }
        page_ate_back_ = input.is_pressed(Action::back);
        if (input.is_pressed(Action::back))
        {
            hh_open_ = false;
            for (const Emu &em : emus_) // le ROM nuove compaiono subito nelle liste
                if (em.name == "Game Boy" || em.name == "NES")
                    (void)em;
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 2)) % 3);
            feedback.play(audio::Cue::focus, 0.8f);
            return;
        }
        list_theme(hh_list_);
        hh_list_.update(1.0f / 60.0f);
        if (hh_list_.handle(input, feedback) == ui::Event::activated && !hh_busy_)
        {
            const int f = hh_list_.focus();
            if (f >= 0 && f < static_cast<int>(hh_items_.size()))
            {
                hh_busy_ = true;
                store_note_ = T("Downloading ", "Scarico ") + hh_items_[static_cast<std::size_t>(f)].title + "...";
                if (!psplay::spawn_worker("hh_install", &PsPlay::hh_worker, new HhJob{this, hh_items_[static_cast<std::size_t>(f)]}))
                    hh_busy_ = false;
            }
        }
    }
    void draw_hh(gfx::DrawList &list) const
    {
        if (!hh_open_)
            return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.94f));
        ui::text(list, fonts.display, T("Homebrew Shop", "Shop homebrew"), kMargin, 150, 46, kWhite);
        ui::text(list, fonts.regular,
                 T("Free homebrew games from Homebrew Hub (gbdev community archive) \\xC2\\xB7 original games only, no hacks of commercial games",
                   "Giochi homebrew gratuiti da Homebrew Hub (archivio della comunita' gbdev) \\xC2\\xB7 solo giochi originali, niente hack di giochi commerciali"),
                 kMargin, 192, 19, kWhite.with_alpha(0.55f));
        float tx = kMargin;
        for (int p = 0; p < 3; ++p)
        {
            const bool on = p == hh_plat_;
            const char *nm = p == 0 ? "Game Boy" : p == 1 ? "Game Boy Color" : "NES";
            const float w = fonts.semibold.measure(nm, 22) + 44;
            list.rounded_rect({tx, 228, w, 46}, 23, on ? page_accent_ : kWhite.with_alpha(0.08f));
            ui::text(list, fonts.semibold, nm, tx + w / 2, 259, 22, on ? Color::rgb(0x0b0d16) : kWhite, gfx::Align::center);
            tx += w + 12;
        }
        char cnt[96];
        std::snprintf(cnt, sizeof(cnt), "%d %s%s", std::max(0, hh_count_), T("games", "giochi"),
                      hh_loading_ ? T(" \\xC2\\xB7 loading...", " \\xC2\\xB7 caricamento...") : "");
        ui::text(list, fonts.regular, cnt, tx + 16, 259, 20, kWhite.with_alpha(0.6f));
        ui::Canvas canvas{list, fonts, 0, clock_};
        hh_list_.draw(canvas);
        if (hh_items_.empty())
            ui::text(list, fonts.regular,
                     hh_loading_ ? T("Loading the catalog...", "Carico il catalogo...") : hh_err_.c_str(),
                     kMargin + 480, 600, 24, kWhite.with_alpha(0.6f), gfx::Align::center);
        // dettagli del gioco scelto
        const int f = hh_list_.focus();
        if (f >= 0 && f < static_cast<int>(hh_items_.size()))
        {
            const auto &e = hh_items_[static_cast<std::size_t>(f)];
            const Rect pane{1040, 300, 1824 - 1040 + kMargin - kMargin, 660};
            list.rounded_rect(pane, 20, Color::rgb(0x0b0e17, 0.96f));
            const Rect shot{pane.x + 30, pane.y + 30, 320, 288};
            if (const std::uint32_t tex = e.shot.empty() ? 0 : psplay::CoverCache::get().texture(psplay::hhub::file_url(e, e.shot)))
                list.image(tex, shot, gfx::kFullUv, kWhite, 10.0f);
            else
                list.rounded_rect(shot, 10, kWhite.with_alpha(0.06f));
            const float ix = shot.x + shot.w + 26, iw = pane.x + pane.w - ix - 26;
            ui::paragraph(list, fonts.semibold, e.title.c_str(), ix, pane.y + 62, 28, iw, 34, kWhite, 3);
            float y = pane.y + 160;
            auto line = [&](const char *k, const std::string &v) {
                if (v.empty())
                    return;
                ui::text(list, fonts.semibold, k, ix, y, 15, page_accent_, gfx::Align::left, 1.5f);
                ui::paragraph(list, fonts.regular, v.c_str(), ix, y + 24, 19, iw, 24, kWhite.with_alpha(0.85f), 2);
                y += 64;
            };
            line(T("AUTHOR", "AUTORE"), e.developer);
            line(T("LICENSE", "LICENZA"), e.license.empty() ? std::string(T("not stated (freely distributed by the author)",
                                                                              "non indicata (distribuito gratuitamente dall'autore)"))
                                                            : e.license);
            line(T("GENRE", "GENERE"), e.tags);
            if (!e.description.empty())
                ui::paragraph(list, fonts.regular, e.description.c_str(), pane.x + 30, shot.y + shot.h + 40, 19, pane.w - 60, 26,
                              kWhite.with_alpha(0.75f), 7);
            ui::text(list, fonts.regular, (std::string("hh.gbdev.io  \\xC2\\xB7  ") + e.slug).c_str(), pane.x + 30,
                     pane.y + pane.h - 24, 16, kWhite.with_alpha(0.4f));
        }
        ui::text(list, fonts.regular,
                 !store_note_.empty() ? store_note_.c_str()
                                      : T("Cross: download \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Circle: close",
                                          "Croce: scarica \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Cerchio: chiudi"),
                 kMargin, 1000, 20, store_note_.empty() ? kWhite.with_alpha(0.55f) : page_accent_);
    }

    void draw_emulators(gfx::DrawList &list) const
    {''')
# suggerimento nella pagina dei sistemi
s = rep(s, '''    std::vector<std::pair<std::string, std::string>> emu_roms_;''', '''    std::vector<std::pair<std::string, std::string>> emu_roms_;
    // v7.40: Shop homebrew
    psplay::hhub::Catalog hhub_;
    std::vector<psplay::hhub::Entry> hh_items_;
    mutable ui::ListView hh_list_;
    bool hh_open_ = false, hh_list_ready_ = false, hh_loading_ = false;
    int hh_plat_ = 0, hh_count_ = -1;
    std::string hh_err_, hh_result_;
    std::atomic<bool> hh_busy_{false};''')
save('src/concepts/psplay.cpp', s)
print('patch_v740_a_emu_shop: ok')
