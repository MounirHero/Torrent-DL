# v7.87 (b): file manager - archive viewer
# Prima Croce su uno .zip estraeva subito. Ora Croce APRE l'elenco dei contenuti dell'archivio
# (pagina 'archview'); dentro: Croce estrae il singolo file selezionato, Options estrae tutto,
# Cerchio torna. Vale per zip, rar, 7z, tar e simili (pp_arch li legge tutti).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# include pp_arch
s = rep(s, '#include "ppcore/pp_capture.h"\n',
        '#include "ppcore/pp_capture.h"\n#include "ppcore/pp_arch.h" // v7.87: elenco archivi\n')
# enum: nuova pagina archview
s = rep(s, '''    textview, // v7.87: lettore/editor di testo
};''', '''    textview, // v7.87: lettore/editor di testo
    archview, // v7.87: contenuto archivio
};''')
# fm_open: gli archivi aprono l'archview invece di estrarre subito
s = rep(s, '''            else if (files_mode_ == FilesMode::all && has_ext(e.name, {"zip"}))
            {
                std::string dest = files_cwd_ + "/" +
                                   e.name.substr(0, e.name.rfind('.')) + "_estratto";
                jobs_.add(psplay::Job::extract_zip, files_cwd_ + "/" + e.name, dest,
                          "Estrai " + e.name);
                fm_flash_ = "Estrazione in background in " + dest;
                feedback.play(audio::Cue::open, 0.9f);
            }''', '''            else if (fm_type(e.name, false) == FType::archive)
            {
                av_open(files_cwd_ + "/" + e.name, feedback); // v7.87: apri l'elenco
            }''')
# stato e funzioni archview (prima di "// ---------------- v7.87")
s = rep(s, '''    // ---------------- v7.87: lettore/editor di testo ----------------''', '''    // ---------------- v7.87: contenuto archivio ----------------
    struct AvEntry { std::string name; long size = 0; bool is_dir = false; };
    std::vector<AvEntry> av_entries_;
    std::string av_path_, av_name_;
    int av_sel_ = 0, av_top_ = 0;
    static constexpr int kAvRows = 26;

    void av_open(const std::string &path, app::Feedback &feedback)
    {
        av_entries_.clear();
        av_path_ = path;
        av_name_ = path.substr(path.rfind('/') + 1);
        av_sel_ = av_top_ = 0;
        static PpArchEntry raw[2048];
        const int n = pp_arch_list(path.c_str(), raw, 2048);
        if (n <= 0)
        {
            fm_flash_ = std::string(T("Cannot read the archive: ", "Impossibile leggere l'archivio: ")) +
                        (pp_arch_last_error() ? pp_arch_last_error() : "");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        for (int i = 0; i < n; ++i)
            av_entries_.push_back({raw[i].name, raw[i].size, raw[i].is_dir != 0});
        page_ = Page::archview;
        page_accent_ = accent_or(Color::rgb(0xe67e22));
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);
    }

    void update_archview(const InputFrame &input, app::Feedback &feedback)
    {
        const int n = static_cast<int>(av_entries_.size());
        if (input.nav == Direction::down && av_sel_ < n - 1) { ++av_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && av_sel_ > 0) { --av_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::page_next)) av_sel_ = std::min(n - 1, av_sel_ + kAvRows);
        if (input.is_pressed(Action::page_prev)) av_sel_ = std::max(0, av_sel_ - kAvRows);
        if (av_sel_ < av_top_) av_top_ = av_sel_;
        else if (av_sel_ >= av_top_ + kAvRows) av_top_ = av_sel_ - kAvRows + 1;
        const std::string dest = av_path_.substr(0, av_path_.rfind('.')) + "_estratto";
        if (input.is_pressed(Action::confirm) && av_sel_ < n && !av_entries_[av_sel_].is_dir)
        {
            // estrai il singolo file scelto
            ::mkdir(dest.c_str(), 0777);
            const int rc = pp_arch_extract_entry(av_path_.c_str(), av_entries_[av_sel_].name.c_str(), dest.c_str());
            fm_flash_ = rc == 0 ? std::string(T("Extracted: ", "Estratto: ")) + av_entries_[av_sel_].name
                                : std::string(T("Extraction failed", "Estrazione fallita"));
            feedback.play(rc == 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
        }
        if (input.is_pressed(Action::menu)) // Options: estrai tutto in background
        {
            jobs_.add(psplay::Job::extract_zip, av_path_, dest, "Estrai " + av_name_);
            fm_flash_ = std::string(T("Extracting all in the background to ", "Estrazione di tutto in background in ")) + dest;
            feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::back))
        {
            page_ = Page::files;
            page_accent_ = accent_or(Color::rgb(0x1abc9c));
            apply_palette(false);
            page_ate_back_ = true;
            feedback.play(audio::Cue::back, 0.8f);
        }
    }

    void draw_archview(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        draw_header_band(list);
        page_header(list, "Archivio", av_name_.c_str());
        char info[96];
        std::snprintf(info, sizeof(info), "%d %s  \\xC2\\xB7  X: %s  \\xC2\\xB7  Options: %s",
                      static_cast<int>(av_entries_.size()), T("entries", "voci"),
                      T("extract file", "estrai file"), T("extract all", "estrai tutto"));
        ui::text(list, fonts.regular, info, kMargin, 258, 20, kWhite.with_alpha(0.55f));
        const float x = kMargin, top = 300.0f, rh = 27.0f;
        const int n = static_cast<int>(av_entries_.size());
        for (int i = av_top_; i < n && i < av_top_ + kAvRows; ++i)
        {
            const float y = top + (i - av_top_) * rh;
            const bool sel = i == av_sel_;
            if (sel)
                list.rounded_rect({x - 8, y - 4, 1824 - kMargin, rh}, 6, page_accent_.with_alpha(0.22f));
            const AvEntry &e = av_entries_[static_cast<std::size_t>(i)];
            const std::string nm = (e.is_dir ? "[ ] " : "    ") + e.name;
            const std::string shown = fonts.regular.font ? fonts.regular.font->fit(nm, 19, 1824 - kMargin - 220) : nm;
            ui::text(list, fonts.regular, shown.c_str(), x + 8, y + 18, 19, sel ? kWhite : kWhite.with_alpha(0.8f));
            if (!e.is_dir)
            {
                char sz[24];
                const double kb = e.size / 1024.0;
                if (kb >= 1024) std::snprintf(sz, sizeof(sz), "%.1f MB", kb / 1024.0);
                else std::snprintf(sz, sizeof(sz), "%.0f KB", kb);
                ui::text(list, fonts.mono, sz, 1824 - kMargin, y + 18, 17, kWhite.with_alpha(0.5f), gfx::Align::right);
            }
        }
    }

    // ---------------- v7.87: lettore/editor di testo ----------------''')
# dispatch draw/update
s = rep(s, '''            case Page::textview:
                draw_textview(list);
                break;''', '''            case Page::textview:
                draw_textview(list);
                break;
            case Page::archview:
                draw_archview(list);
                break;''')
s = rep(s, '''        case Page::textview:
            update_textview(input, feedback);
            break;''', '''        case Page::textview:
            update_textview(input, feedback);
            break;
        case Page::archview:
            update_archview(input, feedback);
            break;''')
save('src/concepts/psplay.cpp', s)
print('patch_v787_b_archive: ok')
