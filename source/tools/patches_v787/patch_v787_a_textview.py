# v7.87 (a): file manager - lettore/editor di testo
# Nuova pagina 'textview': apre un file di testo dal file manager, lo mostra con scorrimento
# e numeri di riga, e permette di modificarlo riga per riga con la tastiera di sistema.
# Croce = modifica la riga scelta; Options = salva; Triangolo = nuova riga; Quadrato = cancella
# la riga; Cerchio = indietro (chiede conferma se ci sono modifiche non salvate).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# 1) nuova voce nell'enum Page (dopo emuplay)
s = rep(s, '''    emuplay,
};''', '''    emuplay,
    textview, // v7.87: lettore/editor di testo
};''')

# 2) i file di testo aprono il textview invece di finire in "formato non supportato".
#    L'ordine in fm_open: prima del blocco generico "formato non supportato".
s = rep(s, '''            else if (const FType ft = fm_type(e.name, false); ft != FType::audio && ft != FType::image)
            {
                // v7.70: formato non supportato: prima finiva nel lettore video (e nella
                // cronologia come video). Ora avviso e menu delle azioni.''', '''            else if (fm_type(e.name, false) == FType::text || fm_type(e.name, false) == FType::subtitle)
            {
                tv_open(files_cwd_ + "/" + e.name, feedback); // v7.87: lettore/editor di testo
            }
            else if (const FType ft = fm_type(e.name, false); ft != FType::audio && ft != FType::image)
            {
                // v7.70: formato non supportato: prima finiva nel lettore video (e nella
                // cronologia come video). Ora avviso e menu delle azioni.''')

# 3) stato e funzioni del textview (prima di "// ---------------- games ----------------")
s = rep(s, '''    // ---------------- games ----------------''', '''    // ---------------- v7.87: lettore/editor di testo ----------------
    std::vector<std::string> tv_lines_;
    std::string tv_path_, tv_name_;
    int tv_sel_ = 0, tv_top_ = 0;
    bool tv_dirty_ = false, tv_readonly_ = false, tv_ask_exit_ = false;
    static constexpr int kTvRows = 28; // righe visibili

    void tv_open(const std::string &path, app::Feedback &feedback)
    {
        tv_lines_.clear();
        tv_path_ = path;
        tv_name_ = path.substr(path.rfind('/') + 1);
        tv_sel_ = tv_top_ = 0;
        tv_dirty_ = false;
        tv_ask_exit_ = false;
        struct stat st {};
        tv_readonly_ = (::stat(path.c_str(), &st) == 0 && st.st_size > (2 << 20)); // >2 MB: sola lettura
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f)
        {
            fm_flash_ = T("Cannot open the file", "Impossibile aprire il file");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        std::string cur;
        int c;
        std::size_t total = 0;
        while ((c = std::fgetc(f)) != EOF)
        {
            if (++total > (4u << 20)) // tetto 4 MB: non caricare file enormi
            {
                tv_readonly_ = true;
                break;
            }
            if (c == '\\n')
            {
                if (!cur.empty() && cur.back() == '\\r')
                    cur.pop_back();
                tv_lines_.push_back(cur);
                cur.clear();
            }
            else
                cur.push_back(static_cast<char>(c));
        }
        if (!cur.empty())
            tv_lines_.push_back(cur);
        std::fclose(f);
        if (tv_lines_.empty())
            tv_lines_.push_back("");
        page_ = Page::textview;
        page_accent_ = accent_or(Color::rgb(0x4b8fe8));
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);
    }

    void tv_save(app::Feedback &feedback)
    {
        FILE *f = std::fopen(tv_path_.c_str(), "wb");
        if (!f)
        {
            fm_flash_ = T("Cannot save (read-only location?)", "Impossibile salvare (percorso in sola lettura?)");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        for (std::size_t i = 0; i < tv_lines_.size(); ++i)
        {
            std::fwrite(tv_lines_[i].data(), 1, tv_lines_[i].size(), f);
            if (i + 1 < tv_lines_.size())
                std::fputc('\\n', f);
        }
        std::fclose(f);
        tv_dirty_ = false;
        fm_flash_ = T("Saved", "Salvato");
        feedback.play(audio::Cue::open, 0.9f);
    }

    void update_textview(const InputFrame &input, app::Feedback &feedback)
    {
        if (tv_ask_exit_) // conferma uscita con modifiche non salvate
        {
            if (input.is_pressed(Action::confirm))
            {
                tv_ask_exit_ = false;
                page_ = Page::files;
                page_accent_ = accent_or(Color::rgb(0x1abc9c));
                apply_palette(false);
                feedback.play(audio::Cue::back, 0.8f);
            }
            else if (input.is_pressed(Action::back))
            {
                tv_ask_exit_ = false;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        const int n = static_cast<int>(tv_lines_.size());
        if (input.nav == Direction::down && tv_sel_ < n - 1)
            ++tv_sel_;
        if (input.nav == Direction::up && tv_sel_ > 0)
            --tv_sel_;
        if (input.is_pressed(Action::page_next))
            tv_sel_ = std::min(n - 1, tv_sel_ + kTvRows);
        if (input.is_pressed(Action::page_prev))
            tv_sel_ = std::max(0, tv_sel_ - kTvRows);
        if (input.nav == Direction::up || input.nav == Direction::down ||
            input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev))
            feedback.play(audio::Cue::focus, 0.8f);
        // finestra di scorrimento
        if (tv_sel_ < tv_top_)
            tv_top_ = tv_sel_;
        else if (tv_sel_ >= tv_top_ + kTvRows)
            tv_top_ = tv_sel_ - kTvRows + 1;
        if (!tv_readonly_)
        {
            if (input.is_pressed(Action::confirm) && tv_sel_ < n) // modifica la riga
                kbd_open(50, feedback, tv_lines_[static_cast<std::size_t>(tv_sel_)]);
            if (input.is_pressed(Action::north)) // nuova riga sotto
            {
                tv_lines_.insert(tv_lines_.begin() + tv_sel_ + 1, "");
                ++tv_sel_;
                tv_dirty_ = true;
                feedback.play(audio::Cue::open, 0.8f);
            }
            if (input.is_pressed(Action::west) && n > 1) // cancella la riga
            {
                tv_lines_.erase(tv_lines_.begin() + tv_sel_);
                tv_sel_ = std::min(tv_sel_, static_cast<int>(tv_lines_.size()) - 1);
                tv_dirty_ = true;
                feedback.play(audio::Cue::back, 0.8f);
            }
            if (input.is_pressed(Action::menu)) // salva
                tv_save(feedback);
        }
        if (input.is_pressed(Action::back))
        {
            if (tv_dirty_)
            {
                tv_ask_exit_ = true;
                feedback.play(audio::Cue::open, 0.8f);
            }
            else
            {
                page_ = Page::files;
                page_accent_ = accent_or(Color::rgb(0x1abc9c));
                apply_palette(false);
                page_ate_back_ = true;
                feedback.play(audio::Cue::back, 0.8f);
            }
        }
    }

    void draw_textview(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        draw_header_band(list);
        page_header(list, tv_readonly_ ? "Lettura" : "Editor", tv_name_.c_str());
        char info[96];
        std::snprintf(info, sizeof(info), "%d %s%s%s", static_cast<int>(tv_lines_.size()),
                      T("lines", "righe"), tv_dirty_ ? T("  \\xC2\\xB7  unsaved", "  \\xC2\\xB7  non salvato") : "",
                      tv_readonly_ ? T("  \\xC2\\xB7  read-only", "  \\xC2\\xB7  sola lettura") : "");
        ui::text(list, fonts.regular, info, kMargin, 258, 20, kWhite.with_alpha(0.55f));
        const float x = kMargin, top = 300.0f, rh = 25.0f;
        const int n = static_cast<int>(tv_lines_.size());
        for (int i = tv_top_; i < n && i < tv_top_ + kTvRows; ++i)
        {
            const float y = top + (i - tv_top_) * rh;
            const bool sel = i == tv_sel_;
            if (sel)
                list.rounded_rect({x - 8, y - 4, 1824 - kMargin, rh}, 6, page_accent_.with_alpha(0.22f));
            char ln[12];
            std::snprintf(ln, sizeof(ln), "%4d", i + 1);
            ui::text(list, fonts.mono, ln, x, y + 17, 16, kWhite.with_alpha(0.3f));
            const std::string &line = tv_lines_[static_cast<std::size_t>(i)];
            const std::string shown = fonts.mono.font ? fonts.mono.font->fit(line, 18, 1824 - kMargin - 80) : line;
            ui::text(list, fonts.mono, shown.c_str(), x + 64, y + 17, 18,
                     sel ? kWhite : kWhite.with_alpha(0.8f));
        }
        if (tv_ask_exit_)
        {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.7f));
            const Rect card{660, 400, 600, 240};
            list.rounded_rect(card, 24, Color::rgb(0x111318, 0.98f));
            ui::text(list, fonts.display, T("Discard changes?", "Uscire senza salvare?"),
                     card.cx(), card.y + 90, 34, kWhite, gfx::Align::center);
            ui::text(list, fonts.regular, T("Cross: discard  \\xC2\\xB7  Circle: stay",
                     "Croce: esci  \\xC2\\xB7  Cerchio: resta"),
                     card.cx(), card.y + 160, 20, kWhite.with_alpha(0.6f), gfx::Align::center);
        }
    }

    // ---------------- games ----------------''')

# 4) kbd_commit: target 50 = riga del textview
s = rep(s, '''        if (kbd_target_ == 40) // v7.63: indirizzo per Ladybird
        {
            lb_navigate(q, feedback);
            return;
        }''', '''        if (kbd_target_ == 40) // v7.63: indirizzo per Ladybird
        {
            lb_navigate(q, feedback);
            return;
        }
        if (kbd_target_ == 50) // v7.87: riga del textview
        {
            if (tv_sel_ >= 0 && tv_sel_ < static_cast<int>(tv_lines_.size()))
            {
                tv_lines_[static_cast<std::size_t>(tv_sel_)] = q;
                tv_dirty_ = true;
            }
            return;
        }''')

# 5) dispatch draw e update
s = rep(s, '''            case Page::emuplay:
                draw_emuplay(list);
                return;''', '''            case Page::emuplay:
                draw_emuplay(list);
                return;
            case Page::textview:
                draw_textview(list);
                break;''')
s = rep(s, '''        case Page::emuplay:
            update_emuplay(input, feedback);''', '''        case Page::textview:
            update_textview(input, feedback);
            break;
        case Page::emuplay:
            update_emuplay(input, feedback);''')
save('src/concepts/psplay.cpp', s)
print('patch_v787_a_textview: ok')
