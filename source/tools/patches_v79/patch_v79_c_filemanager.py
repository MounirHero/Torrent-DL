# v7.9: file manager ricostruito sui componenti del kit ps5-homebrew-ui
#   ListView (lista file) + DetailList (proprieta') + Breadcrumb (percorso)
#   + Menu (Options: tutte le azioni) + Dialog (conferma eliminazione)
#   + InputPrompt (rinomina / nuova cartella)
# La logica di apertura (video, pkg, zip, payload, m3u, font) resta quella di prima,
# spostata in fm_open(). Nuove operazioni: taglia/sposta, rinomina, nuova cartella.
# Correzioni: Triangolo eliminava SUBITO e ricorsivamente senza conferma; le radici
# salvavano il percorso infilando un puntatore nel campo size di FsEntry; la lista
# non si aggiornava al termine di copia/eliminazione in background; incollare una
# cartella dentro se stessa ricorreva all'infinito.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')

def load(rel):
    return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s):
    io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

# ------------------------------------------------------------------ jobs.hpp: move
J = 'src/psplay/jobs.hpp'
s = load(J)
def jrep(old, new):
    global s
    assert s.count(old) == 1, (J, old[:60], s.count(old))
    s = s.replace(old, new)
jrep('''    enum Kind : std::uint8_t { copy, remove, extract_zip } kind = copy;''',
     '''    enum Kind : std::uint8_t { copy, remove, extract_zip, move } kind = copy;''')
jrep('''            else if (j.kind == Job::copy)
            {
                ok = copy_recursive(j.src, j.dst);
            }''', '''            else if (j.kind == Job::copy)
            {
                ok = copy_recursive(j.src, j.dst);
            }
            else if (j.kind == Job::move)
            {
                // v7.9: stesso filesystem -> rename istantaneo; altrimenti copia e poi
                // elimina l'originale SOLO se la copia e' riuscita per intero
                ok = ::rename(j.src.c_str(), j.dst.c_str()) == 0 ||
                     (copy_recursive(j.src, j.dst) && remove_recursive(j.src));
            }''')
save(J, s)

# ------------------------------------------------------------------ psplay.cpp
P = 'src/concepts/psplay.cpp'
s = load(P)
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)

rep('''#include "ui/motion.hpp"''', '''#include "ui/motion.hpp"
#include <cerrno>
// v7.9: componenti del kit usati dal file manager
#include "ui/components/breadcrumb.hpp"
#include "ui/components/detail_list.hpp"
#include "ui/components/dialog.hpp"
#include "ui/components/input_prompt.hpp"
#include "ui/components/list.hpp"
#include "ui/components/menu.hpp"''')

rep('''struct FsEntry
{
    std::string name;
    bool is_dir = false;
    std::uint64_t size = 0;
};''', '''struct FsEntry
{
    std::string name;
    bool is_dir = false;
    std::uint64_t size = 0;
    std::string path{}; // v7.9: percorso reale delle radici (prima: puntatore dentro size)
};''')

rep('''    void load_dir()
    {
        entries_.clear();''', '''    void load_dir()
    {
        entries_.clear();
        ++fm_gen_; // v7.9: la lista a componenti si ricostruisce al prossimo frame''')
rep('''                    e.size = reinterpret_cast<std::uint64_t>(root[1]); // path reale''',
    '''                    e.path = root[1];''')

rep('''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''',
    '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker
        fm_dt_ = dt;''')

rep('''        if (input.is_pressed(Action::back))
        {
            if (page_ == Page::files && !files_cwd_.empty())
            {
                // Cerchia: prima risali di cartella, poi esci dalla pagina
                const std::size_t slash = files_cwd_.rfind('/');''',
'''        // v7.9: Cerchio chiuso da menu/dialogo/tastiera del file manager non risale
        if (input.is_pressed(Action::back) && !(page_ == Page::files && fm_swallow_back_))
        {
            if (page_ == Page::files && !files_cwd_.empty())
            {
                // Cerchia: prima risali di cartella, poi esci dalla pagina
                const std::size_t slash = files_cwd_.rfind('/');
                fm_focus_name_ = files_cwd_.substr(slash + 1); // v7.9: fuoco sulla cartella lasciata''')

# --- update_files: testa nuova (componenti + azioni), coda = vecchio blocco "apri"
a = s.find('    void update_files(const InputFrame &input, app::Feedback &feedback)\n')
mark = '''        if (input.is_pressed(Action::confirm) && !entries_.empty())
        {
            FsEntry &e = entries_[static_cast<std::size_t>(files_sel_)];
            if (e.is_dir)
            {
                const char *root_target =
                    files_cwd_.empty() ? reinterpret_cast<const char *>(e.size) : "";'''
assert s.count('    void update_files(const InputFrame &input, app::Feedback &feedback)\n') == 1
assert s.count(mark) == 1
b = s.find(mark)
assert 0 < a < b
NEW_HEAD = r'''    // ================= v7.9: file manager sui componenti del kit =================

    enum FmAction : int
    {
        kFmOpen = 1,
        kFmCopy,
        kFmCut,
        kFmPaste,
        kFmMark,
        kFmUnmarkAll,
        kFmRename,
        kFmMkdir,
        kFmDelete,
    };

    static std::string fm_size(std::uint64_t b)
    {
        char out[32];
        if (b >= (1ull << 30))
            std::snprintf(out, sizeof(out), "%.2f GB", static_cast<double>(b) / (1ull << 30));
        else if (b >= (1ull << 20))
            std::snprintf(out, sizeof(out), "%.1f MB", static_cast<double>(b) / (1ull << 20));
        else if (b >= 1024)
            std::snprintf(out, sizeof(out), "%.0f KB", static_cast<double>(b) / 1024.0);
        else
            std::snprintf(out, sizeof(out), "%llu B", static_cast<unsigned long long>(b));
        return out;
    }

    static std::string fm_kind(const std::string &name)
    {
        if (has_ext(name, {"mp4", "mkv", "ts", "avi", "mov", "m4v", "mpg", "mpeg", "vob", "flv",
                           "wmv", "webm", "m2ts"}))
            return "Video";
        if (has_ext(name, {"mp3", "flac", "ogg", "wav", "m4a", "aac", "opus"}))
            return "Audio";
        if (has_ext(name, {"jpg", "jpeg", "png", "bmp", "gif", "webp"}))
            return "Immagine";
        if (has_ext(name, {"zip"}))
            return "Archivio ZIP (X: estrai)";
        if (has_ext(name, {"pkg"}))
            return "Pacchetto PKG (X: installa)";
        if (has_ext(name, {"elf", "bin"}))
            return "Payload (X: invia)";
        if (has_ext(name, {"m3u", "m3u8"}))
            return "Playlist (X: importa in IPTV)";
        if (has_ext(name, {"json", "txt", "log", "ini", "cfg", "xml"}))
            return "Testo";
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos || dot + 1 >= name.size())
            return "File";
        std::string ext = name.substr(dot + 1);
        for (char &c : ext)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return "File " + ext;
    }

    std::string fm_full(const FsEntry &e) const
    {
        return files_cwd_.empty() ? e.path : files_cwd_ + "/" + e.name;
    }

    // le sorgenti di incolla: i marcati (multiselezione) oppure l'elemento in appunti
    std::vector<std::string> fm_sources() const
    {
        std::vector<std::string> srcs(fm_marks_.begin(), fm_marks_.end());
        if (srcs.empty() && !fm_clip_.empty())
            srcs.push_back(fm_clip_);
        return srcs;
    }

    void fm_apply_theme()
    {
        ui::Theme t = ui::default_theme(); // acrylic: vetro scuro come il resto dell'app
        t.primary = page_accent_;
        t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.6f);
        fm_list_.style.theme = t;
        fm_info_.style.theme = t;
        fm_crumbs_.style.theme = t;
        fm_menu_.style.theme = t;
        fm_dialog_.style.theme = t;
        fm_prompt_.style.theme = t;
    }

    void fm_setup()
    {
        fm_list_.set_bounds({kMargin, 300, 1060, 690});
        fm_list_.style.row_height = 64.0f;
        fm_list_.style.title_size = 25.0f;
        fm_list_.style.subtitle_size = 18.0f;
        fm_list_.style.leading_width = 52.0f;
        fm_list_.style.highlight.kind = ui::HighlightKind::bar;
        fm_list_.leading = [this](ui::Canvas &canvas, const gfx::Rect &row, const ui::ListItem &it,
                                  int, float) {
            if (it.tag < 0 || it.tag >= static_cast<int>(entries_.size()))
                return;
            const FsEntry &e = entries_[static_cast<std::size_t>(it.tag)];
            if (!draw_file_icon(canvas.list, e, row.x + 26, row.y + row.h * 0.5f))
                ui::text(canvas.list, canvas.fonts.semibold, e.is_dir ? "/" : "*", row.x + 26,
                         row.y + row.h * 0.5f + 9, 24, page_accent_, gfx::Align::center);
        };
        fm_info_.set_bounds({1140, 300, 732, 560});
        fm_crumbs_.set_bounds({kMargin, 232, 1100, 44});
        fm_crumbs_.style.max_segments = 6;
        fm_menu_.set_bounds({0, 0, 1920, 1080});
        fm_menu_.style.width = 420.0f;
        fm_prompt_.style.max_length = 120;
        fm_prompt_.style.done_label = "Fatto";
        fm_prompt_.style.cancel_label = "Annulla";
        fm_prompt_.style.empty_error = "Scrivi un nome";
        fm_prompt_.style.auto_capital = false;
    }

    // chiamata ogni frame sulla pagina File: tema, ricarica dopo i lavori, animazioni
    void fm_tick()
    {
        if (!fm_init_)
        {
            fm_setup();
            fm_init_ = true;
        }
        fm_apply_theme();
        const int active = jobs_.active_count();
        if (fm_last_jobs_ > 0 && active == 0 && !files_cwd_.empty())
        {
            if (!entries_.empty() && files_sel_ < static_cast<int>(entries_.size()))
                fm_focus_name_ = entries_[static_cast<std::size_t>(files_sel_)].name;
            load_dir(); // copia/sposta/elimina finiti: la lista mostra il risultato
        }
        fm_last_jobs_ = active;
        if (fm_built_gen_ != fm_gen_)
            fm_rebuild();
        const int n = static_cast<int>(entries_.size());
        if (n > 0 && files_sel_ != fm_list_.focus())
        {
            files_sel_ = std::clamp(files_sel_, 0, n - 1);
            fm_list_.set_focus(files_sel_, false);
            fm_update_info();
        }
        const float dt = fm_dt_;
        fm_list_.update(dt);
        fm_info_.update(dt);
        fm_crumbs_.update(dt);
        fm_menu_.update(dt);
        fm_dialog_.update(dt);
        fm_prompt_.update(dt);
    }

    void fm_rebuild()
    {
        fm_built_gen_ = fm_gen_;
        std::vector<ui::ListItem> items;
        items.reserve(entries_.size());
        int focus = std::clamp(files_sel_, 0, std::max(0, static_cast<int>(entries_.size()) - 1));
        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            const FsEntry &e = entries_[i];
            ui::ListItem it;
            it.title = e.name;
            it.tag = static_cast<int>(i);
            if (files_cwd_.empty())
            {
                it.subtitle = e.path == "@ftp" ? "Avvia il server FTP" : e.path;
                it.chevron = e.is_dir;
                it.disabled = !e.is_dir; // "accesso negato" e simili: solo informativi
            }
            else if (e.is_dir)
            {
                it.subtitle = "Cartella";
                it.chevron = true;
            }
            else
            {
                it.subtitle = fm_kind(e.name);
                it.value = fm_size(e.size);
            }
            if (!files_cwd_.empty())
            {
                const std::string full = files_cwd_ + "/" + e.name;
                if (fm_marks_.count(full))
                    it.badge = fm_cut_ ? "TAGLIATO" : "MARCATO";
                else if (full == fm_clip_)
                    it.badge = fm_cut_ ? "TAGLIATO" : "COPIATO";
            }
            if (!fm_focus_name_.empty() && e.name == fm_focus_name_)
                focus = static_cast<int>(i);
            items.push_back(std::move(it));
        }
        fm_focus_name_.clear();
        fm_list_.set_items(std::move(items));
        files_sel_ = focus;
        fm_list_.set_focus(focus, true);
        std::vector<std::string> path{"Sorgenti"};
        if (files_cwd_ == "/")
            path.push_back("/");
        std::size_t at = 0;
        while (at < files_cwd_.size())
        {
            const std::size_t sl = files_cwd_.find('/', at);
            const std::string seg = files_cwd_.substr(at, sl == std::string::npos ? std::string::npos
                                                                                   : sl - at);
            if (!seg.empty())
                path.push_back(seg);
            if (sl == std::string::npos)
                break;
            at = sl + 1;
        }
        fm_crumbs_.set_path(path, true);
        fm_update_info();
    }

    void fm_update_info()
    {
        std::vector<ui::DetailItem> d;
        auto row = [&](std::string label, std::string value) {
            ui::DetailItem it;
            it.label = std::move(label);
            it.value = std::move(value);
            d.push_back(std::move(it));
        };
        auto header = [&](std::string label) {
            ui::DetailItem it;
            it.label = std::move(label);
            it.header = true;
            d.push_back(std::move(it));
        };
        if (!entries_.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size()))
        {
            const FsEntry &e = entries_[static_cast<std::size_t>(files_sel_)];
            header(e.name);
            if (files_cwd_.empty())
                row("Percorso", e.path.empty() ? "-" : (e.path == "@ftp" ? "FTP porta 2121" : e.path));
            else
            {
                const std::string full = files_cwd_ + "/" + e.name;
                row("Tipo", e.is_dir ? "Cartella" : fm_kind(e.name));
                if (e.is_dir)
                {
                    int n = 0;
                    if (DIR *dd = ::opendir(full.c_str()))
                    {
                        while (dirent *de = ::readdir(dd))
                            if (de->d_name[0] != '.' && ++n >= 5000)
                                break;
                        ::closedir(dd);
                    }
                    row("Contenuto", std::to_string(n) + (n >= 5000 ? "+" : "") + " elementi");
                }
                else
                    row("Dimensione", fm_size(e.size));
                struct stat st {};
                if (::stat(full.c_str(), &st) == 0)
                {
                    tm tmv {};
                    const time_t mt = st.st_mtime;
                    ::localtime_r(&mt, &tmv);
                    char tb[32];
                    std::strftime(tb, sizeof(tb), "%d/%m/%Y %H:%M", &tmv);
                    row("Modificato", tb);
                }
                row("Cartella", files_cwd_);
            }
        }
        else
            header(files_cwd_.empty() ? "Nessuna sorgente" : "Cartella vuota");
        if (!fm_marks_.empty() || !fm_clip_.empty())
            header("Appunti");
        if (!fm_marks_.empty())
            row(fm_cut_ ? "Da spostare" : "Da copiare",
                std::to_string(fm_marks_.size()) + " elementi marcati");
        else if (!fm_clip_.empty())
            row(fm_cut_ ? "Da spostare" : "Da copiare", fm_clip_);
        fm_info_.set_items(std::move(d));
    }

    void fm_open_menu(app::Feedback &feedback)
    {
        std::vector<ui::MenuItem> m;
        auto add = [&](std::string label, int tag, std::string sc = "", bool disabled = false,
                       bool danger = false) {
            ui::MenuItem it;
            it.label = std::move(label);
            it.shortcut = std::move(sc);
            it.tag = tag;
            it.disabled = disabled;
            it.danger = danger;
            m.push_back(std::move(it));
        };
        auto sep = [&]() {
            ui::MenuItem it;
            it.separator = true;
            m.push_back(std::move(it));
        };
        const bool has = !entries_.empty();
        const std::size_t nsrc = fm_sources().size();
        if (nsrc > 0)
        {
            add(std::string(fm_cut_ ? "Sposta qui" : "Incolla qui") +
                    (nsrc > 1 ? " (" + std::to_string(nsrc) + ")" : ""),
                kFmPaste);
            sep();
        }
        add("Apri", kFmOpen, "X", !has);
        add(fm_marks_.empty() ? "Copia" : "Copia i marcati", kFmCopy, "Quadrato", !has);
        add(fm_marks_.empty() ? "Taglia" : "Taglia i marcati", kFmCut, "", !has);
        bool marked = false;
        if (has)
            marked = fm_marks_.count(fm_full(entries_[static_cast<std::size_t>(files_sel_)])) != 0;
        add(marked ? "Smarca" : "Marca", kFmMark, "L1", !has);
        if (!fm_marks_.empty())
            add("Smarca tutto (" + std::to_string(fm_marks_.size()) + ")", kFmUnmarkAll);
        sep();
        add("Rinomina", kFmRename, "", !has || !fm_marks_.empty());
        add("Nuova cartella", kFmMkdir);
        sep();
        add(fm_marks_.empty() ? "Elimina" : "Elimina i marcati", kFmDelete, "Triangolo", !has, true);
        fm_menu_.set_items(std::move(m));
        const gfx::Rect anchor =
            has ? fm_list_.row_rect(fm_list_.focus()) : gfx::Rect{kMargin, 300, 1060, 64};
        fm_menu_.open(anchor, feedback);
    }

    void fm_action(int tag, app::Feedback &feedback)
    {
        const bool has = !entries_.empty() && files_sel_ < static_cast<int>(entries_.size());
        const FsEntry *e = has ? &entries_[static_cast<std::size_t>(files_sel_)] : nullptr;
        switch (tag)
        {
        case kFmOpen:
            fm_open(feedback);
            break;
        case kFmCopy:
        case kFmCut:
            if (!e)
                break;
            fm_cut_ = tag == kFmCut;
            if (fm_marks_.empty())
            {
                fm_clip_ = fm_full(*e);
                fm_clip_dir_ = e->is_dir;
                fm_flash_ = std::string(fm_cut_ ? "Tagliato: " : "Copiato: ") + e->name +
                            " (Options: incolla)";
            }
            else
                fm_flash_ = std::to_string(fm_marks_.size()) +
                            (fm_cut_ ? " marcati da spostare" : " marcati da copiare") +
                            " (Options: incolla)";
            fm_built_gen_ = -1;
            feedback.play(audio::Cue::focus, 1.0f, 0.0f, 1.3f);
            break;
        case kFmPaste:
            fm_paste(feedback);
            break;
        case kFmMark:
            if (!e)
                break;
            {
                const std::string p = fm_full(*e);
                if (!fm_marks_.erase(p))
                    fm_marks_.insert(p);
            }
            fm_built_gen_ = -1;
            feedback.play(audio::Cue::focus, 1.0f, 0.0f, 1.2f);
            break;
        case kFmUnmarkAll:
            fm_marks_.clear();
            fm_built_gen_ = -1;
            feedback.play(audio::Cue::back, 0.8f);
            break;
        case kFmRename:
            if (!e)
                break;
            fm_prompt_kind_ = FmPrompt::rename;
            fm_prompt_target_ = e->name;
            fm_prompt_.set_title("Rinomina \"" + e->name + "\"");
            fm_prompt_.open(feedback, e->name);
            break;
        case kFmMkdir:
            fm_prompt_kind_ = FmPrompt::mkdir;
            fm_prompt_.set_title("Nuova cartella");
            fm_prompt_.open(feedback, "Nuova cartella");
            break;
        case kFmDelete:
        {
            if (!e)
                break;
            fm_pending_delete_.assign(fm_marks_.begin(), fm_marks_.end());
            if (fm_pending_delete_.empty())
                fm_pending_delete_.push_back(fm_full(*e));
            ui::DialogContent c;
            c.icon = ui::StatusKind::danger;
            c.title = fm_pending_delete_.size() == 1
                          ? "Eliminare \"" + fm_pending_delete_[0].substr(
                                                 fm_pending_delete_[0].rfind('/') + 1) + "\"?"
                          : "Eliminare " + std::to_string(fm_pending_delete_.size()) + " elementi?";
            c.body = "Le cartelle vengono eliminate con tutto il contenuto.\n"
                     "L'operazione non si puo' annullare.";
            c.buttons = {{"Annulla"}, {"Elimina", ui::ButtonKind::primary, true}};
            c.default_button = 0;
            fm_dialog_.open(std::move(c), feedback);
            break;
        }
        default:
            break;
        }
        fm_update_info();
    }

    void fm_paste(app::Feedback &feedback)
    {
        const std::vector<std::string> srcs = fm_sources();
        if (srcs.empty() || files_cwd_.empty())
            return;
        int queued = 0, refused = 0;
        for (const std::string &src : srcs)
        {
            const std::size_t slash = src.rfind('/');
            const std::string name = slash == std::string::npos ? src : src.substr(slash + 1);
            // una cartella dentro se stessa: la copia ricorsiva non finirebbe mai
            if (files_cwd_ == src || files_cwd_.rfind(src + "/", 0) == 0)
            {
                ++refused;
                continue;
            }
            std::string dest = files_cwd_ + "/" + name;
            if (fm_cut_ && dest == src)
                continue; // spostare nella stessa cartella: niente da fare
            if (dest == src || ::access(dest.c_str(), F_OK) == 0)
            {
                const std::size_t dot = name.rfind('.');
                const std::string base =
                    dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
                const std::string ext = dot == std::string::npos || dot == 0 ? "" : name.substr(dot);
                for (int k = 1; k < 100 && ::access(dest.c_str(), F_OK) == 0; ++k)
                    dest = files_cwd_ + "/" + base + (k == 1 ? "_copia" : "_copia" + std::to_string(k)) +
                           ext;
            }
            jobs_.add(fm_cut_ ? psplay::Job::move : psplay::Job::copy, src, dest,
                      std::string(fm_cut_ ? "Sposta " : "Copia ") + name);
            ++queued;
        }
        PPL_I("fm", "%s: %d in coda, %d rifiutati -> %s", fm_cut_ ? "sposta" : "copia", queued,
              refused, files_cwd_.c_str());
        fm_flash_ = std::string(fm_cut_ ? "Spostamento" : "Copia") + " in background: " +
                    std::to_string(queued) + " elementi";
        if (refused > 0)
            fm_flash_ += " (" + std::to_string(refused) + " rifiutati: cartella dentro se stessa)";
        fm_marks_.clear();
        if (fm_cut_)
        {
            fm_clip_.clear();
            fm_cut_ = false;
        }
        fm_built_gen_ = -1;
        feedback.play(queued > 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
    }

    void fm_prompt_done(app::Feedback &feedback)
    {
        const std::string name = fm_prompt_.text();
        if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos)
        {
            fm_flash_ = "Nome non valido";
            feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
            return;
        }
        const std::string dst = files_cwd_ + "/" + name;
        if (::access(dst.c_str(), F_OK) == 0)
        {
            fm_flash_ = "Esiste gia': " + name;
            feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
            return;
        }
        bool ok = false;
        if (fm_prompt_kind_ == FmPrompt::rename)
        {
            const std::string src = files_cwd_ + "/" + fm_prompt_target_;
            ok = ::rename(src.c_str(), dst.c_str()) == 0;
            if (ok)
            {
                if (fm_marks_.erase(src))
                    fm_marks_.insert(dst);
                if (fm_clip_ == src)
                    fm_clip_ = dst;
            }
            fm_flash_ = ok ? "Rinominato in " + name : "Rinomina non riuscita (" +
                                                           std::string(std::strerror(errno)) + ")";
        }
        else if (fm_prompt_kind_ == FmPrompt::mkdir)
        {
            ok = ::mkdir(dst.c_str(), 0755) == 0;
            fm_flash_ = ok ? "Cartella creata: " + name : "Cartella non creata (" +
                                                              std::string(std::strerror(errno)) + ")";
        }
        PPL_I("fm", "%s %s -> %s", fm_prompt_kind_ == FmPrompt::rename ? "rinomina" : "mkdir",
              ok ? "ok" : "ERRORE", dst.c_str());
        fm_prompt_kind_ = FmPrompt::none;
        if (ok)
        {
            fm_focus_name_ = name;
            load_dir();
        }
        feedback.play(ok ? audio::Cue::open : audio::Cue::error, 0.9f);
    }

    void fm_delete_now(app::Feedback &feedback)
    {
        for (const std::string &p : fm_pending_delete_)
        {
            const std::size_t slash = p.rfind('/');
            jobs_.add(psplay::Job::remove, p, "",
                      "Elimina " + (slash == std::string::npos ? p : p.substr(slash + 1)));
            fm_marks_.erase(p);
            if (fm_clip_ == p)
                fm_clip_.clear();
        }
        PPL_I("fm", "elimina: %zu elementi in coda (confermato)", fm_pending_delete_.size());
        fm_flash_ = "Eliminazione in background: " + std::to_string(fm_pending_delete_.size()) +
                    " elementi";
        fm_pending_delete_.clear();
        fm_built_gen_ = -1;
        feedback.play(audio::Cue::modal_close, 0.9f);
    }

    void update_files(const InputFrame &input, app::Feedback &feedback)
    {
        fm_tick();
        fm_swallow_back_ = false;
        // finestre modali: prendono tutto l'input finche' sono aperte
        if (fm_prompt_.is_open())
        {
            if (fm_prompt_.handle(input, feedback) == ui::Event::activated)
                fm_prompt_done(feedback);
            fm_swallow_back_ = true;
            return;
        }
        if (fm_dialog_.is_open())
        {
            if (fm_dialog_.handle(input, feedback) == ui::Event::activated &&
                fm_dialog_.choice() == 1)
                fm_delete_now(feedback);
            fm_swallow_back_ = true;
            return;
        }
        if (fm_menu_.is_open())
        {
            if (fm_menu_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = fm_menu_.focus();
                if (f >= 0 && f < static_cast<int>(fm_menu_.items().size()))
                    fm_action(fm_menu_.items()[static_cast<std::size_t>(f)].tag, feedback);
            }
            fm_swallow_back_ = true;
            return;
        }
        // la lista: navigazione, ripetizione e scorrimento li gestisce il componente
        const ui::Event ev = input.is_pressed(Action::back) ? ui::Event::none
                                                            : fm_list_.handle(input, feedback);
        if (fm_list_.focus() != files_sel_)
        {
            files_sel_ = fm_list_.focus();
            fm_update_info();
        }
        const bool manager = files_mode_ == FilesMode::all && !files_cwd_.empty();
        if (manager && !entries_.empty())
        {
            if (input.is_pressed(Action::page_prev))
                fm_action(kFmMark, feedback);
            if (input.is_pressed(Action::west))
                fm_action(kFmCopy, feedback);
            if (input.is_pressed(Action::north))
                fm_action(kFmDelete, feedback); // ora chiede conferma
        }
        if (manager && input.is_pressed(Action::menu))
            fm_open_menu(feedback);
        if (ev == ui::Event::activated)
            fm_open(feedback);
    }

    // apertura dell'elemento a fuoco (logica v6.5-v7.8 invariata)
    void fm_open(app::Feedback &feedback)
    {
        if (entries_.empty() || files_sel_ >= static_cast<int>(entries_.size()))
            return;
        {
            FsEntry &e = entries_[static_cast<std::size_t>(files_sel_)];
            if (files_cwd_.empty() && !e.is_dir)
                return; // voce informativa delle radici
            if (e.is_dir)
            {
                const char *root_target = files_cwd_.empty() ? e.path.c_str() : "";'''
s = s[:a] + NEW_HEAD + s[b + len(mark):]

# --- disegno: tutta la pagina con i componenti; i modali sull'overlay con vetro
a = s.find('    void draw_files(gfx::DrawList &list) const\n')
b = s.find('    static std::string param_value(const std::string &tid, const char *key)\n')
assert s.count('    void draw_files(gfx::DrawList &list) const\n') == 1 and 0 < a < b
s = s[:a] + r'''    void draw_files(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        const char *title = files_mode_ == FilesMode::video   ? "Video"
                            : files_mode_ == FilesMode::audio ? "Musica"
                            : files_mode_ == FilesMode::photo ? "Foto"
                                                              : "File";
        page_header(list, "Media", title);
        fm_crumbs_.draw(canvas);

        char count[96];
        if (fm_marks_.empty())
            std::snprintf(count, sizeof(count), "%d elementi", static_cast<int>(entries_.size()));
        else
            std::snprintf(count, sizeof(count), "%d elementi  \xC2\xB7  %d marcati",
                          static_cast<int>(entries_.size()), static_cast<int>(fm_marks_.size()));
        ui::text(list, fonts.regular, count, 1872, 262, 20, kWhite.with_alpha(0.45f),
                 gfx::Align::right);
        const int active = jobs_.active_count();
        if (active > 0)
        {
            char jb[48];
            std::snprintf(jb, sizeof(jb), "%d lavori in background", active);
            ui::text(list, fonts.semibold, jb, 1872, 288, 19, Color::rgb(0xf5b041),
                     gfx::Align::right);
        }

        if (entries_.empty())
            ui::text(list, fonts.regular, "Cartella vuota", kMargin + 20, 360, 26,
                     kWhite.with_alpha(0.5f));
        else
            fm_list_.draw(canvas);

        if (files_cwd_.empty() && files_mode_ == FilesMode::all)
        {
            // radici: QR per caricare file dal telefono via Web Panel
            draw_qr_small(list, webpanel_.url(), 1506 - 110, 330, 220);
            ui::text(list, fonts.regular, "CARICA DAL TELEFONO", 1506, 590, 18, page_accent_,
                     gfx::Align::center, 1.5f);
            ui::text(list, fonts.regular, "Web Panel :2124", 1506, 620, 18,
                     Color::rgb(0x67748C), gfx::Align::center);
        }
        else
            fm_info_.draw(canvas);

        const bool manager = files_mode_ == FilesMode::all && !files_cwd_.empty();
        float hx = kMargin;
        auto hint = [&](ui::Button b, const char *label) {
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), b, hx + 14, 1030, 26);
            ui::text(list, fonts.regular, label, hx + 34, 1039, 20, kWhite.with_alpha(0.6f));
            hx += 46 + fonts.regular.measure(label, 20.0f);
        };
        hint(ui::Button::cross, "Apri");
        if (manager)
        {
            hint(ui::Button::square, "Copia");
            hint(ui::Button::triangle, "Elimina");
            hint(ui::Button::l1, "Marca");
            hint(ui::Button::options, "Azioni");
        }
        hint(ui::Button::circle, files_cwd_.empty() ? "Esci" : "Su");
        if (!fm_flash_.empty())
            ui::text(list, fonts.regular, fm_flash_.c_str(), 1872, 1039, 20,
                     Color::rgb(0x58d68d), gfx::Align::right);
    }

    // menu, conferma e tastiera sopra tutto, con il vetro sfocato del kit
    void draw_files_overlay(app::Frame &frame) const
    {
        if (!fm_menu_.is_open() && !fm_dialog_.visible() && !fm_prompt_.visible())
            return;
        if (fm_dialog_.visible() || fm_prompt_.visible())
            frame.glass = true;
        ui::Canvas overlay{frame.overlay, context_.fonts, frame.glass_texture, clock_};
        fm_menu_.draw(overlay);
        fm_dialog_.draw(overlay);
        fm_prompt_.draw(overlay);
    }

''' + s[b:]

rep('''            case Page::files:
                draw_files(list);''', '''            case Page::files:
                draw_files(list);
                draw_files_overlay(frame); // v7.9''')

# --- membri
rep('''    std::string fm_clip_;
    std::string fm_flash_;
    bool fm_clip_dir_ = false;''', '''    std::string fm_clip_;
    std::string fm_flash_;
    bool fm_clip_dir_ = false;
    // v7.9: file manager a componenti
    ui::ListView fm_list_;
    ui::DetailList fm_info_;
    ui::Breadcrumb fm_crumbs_;
    ui::Menu fm_menu_;
    ui::Dialog fm_dialog_;
    ui::InputPrompt fm_prompt_;
    enum class FmPrompt : std::uint8_t
    {
        none,
        rename,
        mkdir,
    } fm_prompt_kind_ = FmPrompt::none;
    std::string fm_prompt_target_;
    std::string fm_focus_name_;
    std::vector<std::string> fm_pending_delete_;
    bool fm_cut_ = false;
    bool fm_swallow_back_ = false;
    bool fm_init_ = false;
    int fm_last_jobs_ = 0;
    int fm_gen_ = 0, fm_built_gen_ = -1;
    float fm_dt_ = 1.0f / 60.0f;''')

save(P, s)
print('patch_v79_c_filemanager: ok')
