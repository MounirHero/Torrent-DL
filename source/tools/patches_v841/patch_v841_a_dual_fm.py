# v8.41 (a): two-pane file manager (idea 86)
# In Files (all files), R2 switches to two panes side by side:
#  - the active pane is the usual file manager (open, delete, mark, Options menu all work as before);
#    the other pane keeps its own folder and selection;
#  - Left/Right make the other pane active (it is reloaded, so it shows files just copied);
#  - Square copies, R1 moves the marked items (or the selected one) into the other pane's folder,
#    in the background like paste (name clashes get "_copy", "_copy2", ...);
#  - R2 goes back to one pane.
# Also: Italian leftovers in paste and in the clipboard info ("_copia", "Spostamento", "elementi",
# "Da copiare", "Da spostare").
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
impl = r'''    // ================= v8.41: two-pane file manager =================
    bool fm_dual_ = false;
    int fm_side_ = 0;                 // which pane is active: 0 left, 1 right
    std::string fm2_cwd_, fm2_sel_name_;
    std::vector<FsEntry> fm2_entries_;
    int fm2_sel_ = 0;
    void fm_dual_toggle(app::Feedback &feedback)
    {
        fm_dual_ = !fm_dual_;
        if (fm_dual_)
        {
            fm2_cwd_ = files_cwd_;
            fm2_entries_ = entries_;
            fm2_sel_ = files_sel_;
            fm2_sel_name_ = files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size())
                                ? entries_[static_cast<std::size_t>(files_sel_)].name : "";
            fm_side_ = 0;
        }
        feedback.play(audio::Cue::toggle, 0.85f);
    }
    void fm_dual_swap(app::Feedback &feedback)
    {
        const std::string a_cwd = files_cwd_;
        const std::string a_name = files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size())
                                       ? entries_[static_cast<std::size_t>(files_sel_)].name : "";
        std::vector<FsEntry> a_entries = entries_;
        const int a_sel = files_sel_;
        files_cwd_ = fm2_cwd_;
        fm_focus_name_ = fm2_sel_name_;
        fm_marks_.clear();
        load_dir(); // fresh listing: shows what was just copied or moved here
        fm2_cwd_ = a_cwd;
        fm2_entries_.swap(a_entries);
        fm2_sel_ = a_sel;
        fm2_sel_name_ = a_name;
        fm_side_ ^= 1;
        feedback.play(audio::Cue::focus, 0.9f);
    }
    void fm_transfer(bool move, app::Feedback &feedback)
    {
        if (fm2_cwd_.empty() || files_cwd_.empty())
        {
            fm_flash_ = T("Open a folder in both panes first", "Apri prima una cartella in entrambi i pannelli");
            return;
        }
        std::vector<std::string> srcs(fm_marks_.begin(), fm_marks_.end());
        if (srcs.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size()))
            srcs.push_back(fm_full(entries_[static_cast<std::size_t>(files_sel_)]));
        int queued = 0, refused = 0;
        for (const std::string &src : srcs)
        {
            const std::size_t slash = src.rfind('/');
            const std::string name = slash == std::string::npos ? src : src.substr(slash + 1);
            if (fm2_cwd_ == src || fm2_cwd_.rfind(src + "/", 0) == 0) { ++refused; continue; } // folder into itself
            std::string dest = fm2_cwd_ + "/" + name;
            if (dest == src) continue;
            if (::access(dest.c_str(), F_OK) == 0)
            {
                const std::size_t dot = name.rfind('.');
                const std::string base = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
                const std::string ext = dot == std::string::npos || dot == 0 ? "" : name.substr(dot);
                for (int k = 1; k < 100 && ::access(dest.c_str(), F_OK) == 0; ++k)
                    dest = fm2_cwd_ + "/" + base + (k == 1 ? "_copy" : "_copy" + std::to_string(k)) + ext;
            }
            jobs_.add(move ? psplay::Job::move : psplay::Job::copy, src, dest, std::string(move ? "Move " : "Copy ") + name);
            ++queued;
        }
        fm_marks_.clear();
        fm_flash_ = std::string(move ? T("Moving to the other pane: ", "Sposto nell'altro pannello: ")
                                     : T("Copying to the other pane: ", "Copio nell'altro pannello: ")) +
                    std::to_string(queued) + T(" item(s)", " elementi");
        if (refused) fm_flash_ += T(" (a folder cannot go inside itself)", " (una cartella non puo' entrare in se stessa)");
        PPL_I("fm", "dual %s: %d queued, %d refused -> %s", move ? "move" : "copy", queued, refused, fm2_cwd_.c_str());
        feedback.play(audio::Cue::open, 0.85f);
    }
    void draw_fm_dual(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::text(list, fonts.display, T("Files", "File"), 72, 140, 40, kWhite);
        ui::text(list, fonts.regular, T("Two panes", "Due pannelli"), 200, 140, 22, kWhite.with_alpha(0.5f));
        for (int side = 0; side < 2; ++side)
        {
            const bool active = side == fm_side_;
            const std::vector<FsEntry> &ents = active ? entries_ : fm2_entries_;
            const int sel = active ? files_sel_ : fm2_sel_;
            const std::string &cwd = active ? files_cwd_ : fm2_cwd_;
            const Rect p{72.0f + side * 896.0f, 180, 880, 800};
            list.rounded_rect(p, 18, Color::rgb(0x0b0f1a, active ? 0.92f : 0.7f));
            list.bordered_rect(p, 18, Color::rgb(0x000000, 0.0f), active ? 3.0f : 1.0f,
                               active ? page_accent_ : kWhite.with_alpha(0.12f));
            const std::string where = cwd.empty() ? std::string(T("Sources", "Sorgenti")) : cwd;
            const std::string wf = fonts.semibold.font ? fonts.semibold.font->fit(where, 22, p.w - 48) : where;
            ui::text(list, fonts.semibold, wf.c_str(), p.x + 24, p.y + 42, 22, active ? kWhite : kWhite.with_alpha(0.6f));
            const float rh = 36;
            const int n = static_cast<int>(ents.size());
            const int vis = static_cast<int>((p.h - 80) / rh);
            const int first = std::clamp(sel - vis / 2, 0, std::max(0, n - vis));
            if (n == 0)
                ui::text(list, fonts.regular, T("Empty folder", "Cartella vuota"), p.x + 24, p.y + 100, 20, kWhite.with_alpha(0.45f));
            for (int i = first; i < n && i < first + vis; ++i)
            {
                const FsEntry &e = ents[static_cast<std::size_t>(i)];
                const float y = p.y + 64 + (i - first) * rh;
                if (i == sel)
                    list.rounded_rect({p.x + 10, y, p.w - 20, rh - 2}, 8,
                                      active ? page_accent_.with_alpha(0.35f) : kWhite.with_alpha(0.07f));
                const bool marked = active && fm_marks_.count(fm_full(e)) != 0;
                float tx = p.x + 24;
                if (marked) { ui::text(list, fonts.semibold, "\xE2\x9C\x93", tx, y + 25, 20, page_accent_); tx += 24; }
                if (e.is_dir) list.rounded_rect({tx, y + 11, 14, 12}, 3, page_accent_.with_alpha(0.85f));
                else list.rounded_rect({tx + 2, y + 9, 10, 15}, 2, kWhite.with_alpha(0.35f));
                tx += 26;
                const std::string nm = fonts.regular.font ? fonts.regular.font->fit(e.name, 20, p.w - (tx - p.x) - 140) : e.name;
                ui::text(list, fonts.regular, nm.c_str(), tx, y + 25, 20, active ? kWhite : kWhite.with_alpha(0.7f));
                if (!e.is_dir && !cwd.empty())
                    ui::text(list, fonts.regular, shop_human_bytes(e.size).c_str(), p.x + p.w - 24, y + 25, 17,
                             kWhite.with_alpha(0.5f), gfx::Align::right);
            }
        }
        if (!fm_flash_.empty())
            ui::text(list, fonts.regular, fm_flash_.c_str(), 960, 1012, 20, kWhite.with_alpha(0.75f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.39: scheduled save backups + fastest mirror =================', impl + '    // ================= v8.39: scheduled save backups + fastest mirror =================')
# input
s = rep(s, '''        if (mlib_open_) { mlib_update(input, feedback); return; } // v8.25: movie library''', '''        if (mlib_open_) { mlib_update(input, feedback); return; } // v8.25: movie library
        if (files_mode_ == FilesMode::all && !fm_menu_.is_open() && !fm_dialog_.is_open() && !fm_prompt_.is_open()) // v8.41
        {
            if (input.is_pressed(Action::jump_next)) { fm_dual_toggle(feedback); return; }
            if (fm_dual_)
            {
                if ((input.nav == Direction::left && fm_side_ == 1) || (input.nav == Direction::right && fm_side_ == 0))
                { fm_dual_swap(feedback); return; }
                if (input.is_pressed(Action::west)) { fm_transfer(false, feedback); return; }
                if (input.is_pressed(Action::page_next)) { fm_transfer(true, feedback); return; }
            }
        }''')
# draw
s = rep(s, '''    void draw_files(gfx::DrawList &list) const
    {
        PP_TRACE("PsPlay::draw_files"); // v8.30: flight recorder''', '''    void draw_files(gfx::DrawList &list) const
    {
        PP_TRACE("PsPlay::draw_files"); // v8.30: flight recorder
        if (fm_dual_ && files_mode_ == FilesMode::all && !fm_menu_.is_open() && !fm_dialog_.is_open() && !fm_prompt_.is_open())
        {
            draw_fm_dual(list); // v8.41: two panes
            return;
        }''')
# hints
s = rep(s, '''            add(B::dpad, T("Browse", "Sfoglia"));
            add(B::cross, T("Open", "Apri"));
            if (files_mode_ == FilesMode::all && !files_cwd_.empty())''', '''            if (fm_dual_ && files_mode_ == FilesMode::all) // v8.41
            {
                add(B::dpad, T("Browse / switch pane", "Sfoglia / cambia pannello"));
                add(B::cross, T("Open", "Apri"));
                add(B::square, T("Copy to other pane", "Copia nell'altro"));
                add(B::r1, T("Move to other pane", "Sposta nell'altro"));
                add(B::l1, T("Mark", "Marca"));
                add(B::r2, T("One pane", "Un pannello"));
                add(B::circle, files_cwd_.empty() ? T("Back", "Indietro") : T("Up", "Su"));
                return;
            }
            add(B::dpad, T("Browse", "Sfoglia"));
            add(B::cross, T("Open", "Apri"));
            if (files_mode_ == FilesMode::all)
                add(B::r2, T("Two panes", "Due pannelli")); // v8.41
            if (files_mode_ == FilesMode::all && !files_cwd_.empty())''')
# Italian leftovers
s = rep(s, '''                    dest = files_cwd_ + "/" + base + (k == 1 ? "_copia" : "_copia" + std::to_string(k)) +''',
        '''                    dest = files_cwd_ + "/" + base + (k == 1 ? "_copy" : "_copy" + std::to_string(k)) +''')
s = rep(s, '''                      std::string(fm_cut_ ? "Sposta " : "Copy ") + name);''', '''                      std::string(fm_cut_ ? "Move " : "Copy ") + name);''')
s = rep(s, '''        fm_flash_ = std::string(fm_cut_ ? "Spostamento" : "Copy") + " in background: " +
                    std::to_string(queued) + " elementi";''', '''        fm_flash_ = std::string(fm_cut_ ? T("Moving", "Spostamento") : T("Copying", "Copia")) + T(" in the background: ", " in sottofondo: ") +
                    std::to_string(queued) + T(" item(s)", " elementi");''')
s = rep(s, '''            row(fm_cut_ ? "Da spostare" : "Da copiare", fm_clip_);''', '''            row(fm_cut_ ? T("To move", "Da spostare") : T("To copy", "Da copiare"), fm_clip_);''')
save('src/concepts/psplay.cpp', s)
print('patch_v841_a_dual_fm: ok')
